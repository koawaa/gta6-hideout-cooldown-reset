#include "scarlett_fitness.hpp"

#include <algorithm>
#include <cctype>
#include <cstring>
#include <sstream>
#include <unordered_map>

namespace ngc {

namespace {

bool in_heap(uint64_t addr, size_t len, uint64_t heap_base, size_t heap_size) {
    if (addr < heap_base) return false;
    uint64_t off = addr - heap_base;
    if (off > heap_size) return false;
    return len <= (heap_size - off);
}

bool is_cooldown_timer_type(uint32_t type_id, const PluginConfig& cfg) {
    if (cfg.clear_muscle && (type_id == FitnessConstants::TIMER_MUSCLE_12H ||
                             type_id == FitnessConstants::TIMER_MUSCLE_16H)) {
        return true;
    }
    if (cfg.clear_cardio && type_id == FitnessConstants::TIMER_CARDIO_16H) {
        return true;
    }
    if ((cfg.clear_muscle || cfg.clear_cardio) && type_id == FitnessConstants::TIMER_REST_CAP) {
        return true;
    }
    return false;
}

uint32_t age_history_list(
    IMemoryAccessor& mem,
    uint64_t heap_base,
    size_t heap_size,
    uint64_t wrapper_addr,
    uint32_t current_clock)
{
    if (!in_heap(wrapper_addr, 0x18, heap_base, heap_size)) return 0;

    uint64_t buf_addr = 0;
    if (!mem.read(wrapper_addr + FitnessConstants::LIST_BUF_PTR_OFF, buf_addr)) return 0;
    if (!in_heap(buf_addr, FitnessConstants::BUF_ENTRIES_OFF, heap_base, heap_size)) return 0;

    uint32_t capacity = 0;
    if (!mem.read(buf_addr + FitnessConstants::BUF_CAPACITY_OFF, capacity)) return 0;
    if (capacity == 0 || capacity > FitnessConstants::MAX_SAFE_CAPACITY) return 0;

    const size_t entries_bytes = static_cast<size_t>(capacity) * sizeof(TimerEntry);
    const uint64_t entries_addr = buf_addr + FitnessConstants::BUF_ENTRIES_OFF;
    if (!in_heap(entries_addr, entries_bytes, heap_base, heap_size)) return 0;

    std::vector<TimerEntry> entries(capacity);
    if (!mem.read_bytes(entries_addr, entries.data(), entries_bytes)) return 0;

    const uint32_t min_recent = (current_clock > FitnessConstants::HISTORY_WINDOW_SEC)
        ? (current_clock - FitnessConstants::HISTORY_WINDOW_SEC)
        : 0u;
    const uint32_t aged_clock = (current_clock > FitnessConstants::HISTORY_AGE_TO_SEC)
        ? (current_clock - FitnessConstants::HISTORY_AGE_TO_SEC)
        : 1u;

    uint32_t aged = 0;
    for (uint32_t i = 0; i < capacity; ++i) {
        const uint32_t ts = entries[i].clock_sec;
        if (ts > min_recent && ts <= current_clock + 3600u) {
            entries[i].clock_sec = aged_clock;
            if (mem.write(entries_addr + static_cast<uint64_t>(i) * sizeof(TimerEntry), entries[i])) {
                ++aged;
            }
        }
    }
    return aged;
}

std::string trim(std::string_view sv) {
    size_t start = 0;
    while (start < sv.size() && std::isspace(static_cast<unsigned char>(sv[start]))) ++start;
    size_t end = sv.size();
    while (end > start && std::isspace(static_cast<unsigned char>(sv[end - 1]))) --end;
    return std::string(sv.substr(start, end - start));
}

std::string to_lower(std::string s) {
    for (char& c : s) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool parse_bool(std::string_view sv, bool fallback) {
    std::string v = to_lower(trim(sv));
    if (v == "1" || v == "true" || v == "yes" || v == "on") return true;
    if (v == "0" || v == "false" || v == "no" || v == "off") return false;
    return fallback;
}

bool parse_u32(std::string_view sv, uint32_t& out) {
    std::string v = trim(sv);
    if (v.empty()) return false;
    try {
        size_t pos = 0;
        unsigned long parsed = std::stoul(v, &pos, 0);
        if (pos != v.size()) return false;
        out = static_cast<uint32_t>(parsed);
        return true;
    } catch (...) {
        return false;
    }
}

} // namespace

bool validate_type_record(
    const IMemoryAccessor& mem,
    uint64_t tr_addr,
    uint32_t expected_prog_hash,
    uint64_t expected_type_hash)
{
    if (tr_addr < 0x10000ull || (tr_addr & 7ull) != 0) return false;

    uint64_t type_hash = 0;
    if (!mem.read(tr_addr + FitnessConstants::TR_TYPE_HASH_OFF, type_hash)) return false;
    if (type_hash != expected_type_hash) return false;

    uint64_t prog_addr = 0;
    if (!mem.read(tr_addr + FitnessConstants::TR_PROG_PTR_OFF, prog_addr)) return false;
    if (prog_addr < 0x10000ull || (prog_addr & 0xFFFull) != 0) return false;

    uint32_t prog_hash = 0;
    if (!mem.read(prog_addr + FitnessConstants::PROG_HASH_OFF, prog_hash)) return false;
    if (prog_hash != expected_prog_hash) return false;

    uint64_t types_arr = 0;
    if (!mem.read(prog_addr + FitnessConstants::PROG_TYPES_ARR_OFF, types_arr)) return false;
    if (types_arr < 0x10000ull || tr_addr < types_arr) return false;
    if (((tr_addr - types_arr) % FitnessConstants::TR_STRIDE) != 0) return false;

    return true;
}

std::vector<ControllerHandle> find_fitness_controllers(
    const IMemoryAccessor& mem,
    uint64_t heap_base,
    size_t heap_size)
{
    std::vector<ControllerHandle> result;
    if (heap_base == 0 || heap_size < 0xA0) return result;

    // Read the heap in 1 MB chunks to minimize virtual call overhead.
    constexpr size_t CHUNK_SIZE = 1024 * 1024;
    std::vector<uint8_t> buf(std::min(CHUNK_SIZE, heap_size));

    // Cache TypeRecord validation results: 0 = not a target, 1 = Jason, 2 = Lucia
    std::unordered_map<uint64_t, uint8_t> tr_cache;
    tr_cache.reserve(4096);

    for (size_t chunk_off = 0; chunk_off + 8 <= heap_size; chunk_off += buf.size()) {
        const size_t to_read = std::min(buf.size(), heap_size - chunk_off);
        if (!mem.read_bytes(heap_base + chunk_off, buf.data(), to_read)) {
            continue;
        }
        const size_t aligned_end = to_read & ~size_t(7);
        for (size_t off = 0; off + 8 <= aligned_end; off += 8) {
            uint64_t hdr = 0;
            std::memcpy(&hdr, buf.data() + off, sizeof(hdr));
            const uint64_t tr = hdr & FitnessConstants::PTR_MASK_56;
            if (tr < 0x10000ull || (tr & 7ull) != 0) continue;

            uint8_t kind = 0;
            auto it = tr_cache.find(tr);
            if (it != tr_cache.end()) {
                kind = it->second;
            } else {
                if (validate_type_record(mem, tr, FitnessConstants::STORY_PROG_HASH,
                                         FitnessConstants::JASON_CONTROLLER_TYPE_HASH)) {
                    kind = 1;
                } else if (validate_type_record(mem, tr, FitnessConstants::STORY_PROG_HASH,
                                                FitnessConstants::LUCIA_CONTROLLER_TYPE_HASH)) {
                    kind = 2;
                }
                tr_cache.emplace(tr, kind);
            }

            if (kind == 1 || kind == 2) {
                ControllerHandle h{};
                h.obj_addr = heap_base + chunk_off + off;
                h.tr_addr = tr;
                if (kind == 1) {
                    h.type_hash = FitnessConstants::JASON_CONTROLLER_TYPE_HASH;
                    h.expected_state_type_hash = FitnessConstants::JASON_STATE_TYPE_HASH;
                    h.name = "Jason";
                } else {
                    h.type_hash = FitnessConstants::LUCIA_CONTROLLER_TYPE_HASH;
                    h.expected_state_type_hash = FitnessConstants::LUCIA_STATE_TYPE_HASH;
                    h.name = "Lucia";
                }
                result.push_back(h);
            }
        }
    }

    return result;
}

ClearResult clear_controller_cooldowns(
    IMemoryAccessor& mem,
    uint64_t heap_base,
    size_t heap_size,
    const ControllerHandle& ctrl,
    const PluginConfig& cfg)
{
    ClearResult res{};
    if (!in_heap(ctrl.obj_addr, 0xA0, heap_base, heap_size)) return res;

    // 1. Re-verify controller header (guards against GC compaction or save reload)
    uint64_t hdr = 0;
    if (!mem.read(ctrl.obj_addr, hdr)) return res;
    if ((hdr & FitnessConstants::PTR_MASK_56) != ctrl.tr_addr) return res;

    // 2. Read & validate current in-game clock (seconds)
    uint32_t current_clock = 0;
    if (!mem.read(ctrl.obj_addr + FitnessConstants::CTRL_CLOCK_OFF, current_clock)) return res;
    if (current_clock < FitnessConstants::MIN_VALID_CLOCK) return res;

    // 3. Follow state pointer (+0x50) and validate its TypeRecord
    uint64_t state_addr = 0;
    if (!mem.read(ctrl.obj_addr + FitnessConstants::CTRL_STATE_PTR_OFF, state_addr)) return res;
    if (!in_heap(state_addr, 0x78, heap_base, heap_size)) return res;

    uint64_t state_hdr = 0;
    if (!mem.read(state_addr, state_hdr)) return res;
    const uint64_t state_tr = state_hdr & FitnessConstants::PTR_MASK_56;
    if (!validate_type_record(mem, state_tr, FitnessConstants::STORY_PROG_HASH,
                              ctrl.expected_state_type_hash)) {
        return res;
    }

    res.valid = true;

    // 4. Surgically remove cooldown timers (types 2, 3, 4, 6) from child5 (+0x70)
    //    Natural decay timers (0, 1) and sleep/daily checkpoints (8, 9) are preserved verbatim.
    uint64_t timers_wrapper = 0;
    if (mem.read(state_addr + FitnessConstants::STATE_TIMERS_OFF, timers_wrapper) &&
        in_heap(timers_wrapper, 0x18, heap_base, heap_size)) {

        uint64_t buf_addr = 0;
        uint32_t count = 0;
        uint32_t capacity = 0;
        if (mem.read(timers_wrapper + FitnessConstants::LIST_BUF_PTR_OFF, buf_addr) &&
            mem.read(timers_wrapper + FitnessConstants::LIST_COUNT_OFF, count) &&
            in_heap(buf_addr, FitnessConstants::BUF_ENTRIES_OFF, heap_base, heap_size) &&
            mem.read(buf_addr + FitnessConstants::BUF_CAPACITY_OFF, capacity) &&
            capacity > 0 && capacity <= FitnessConstants::MAX_SAFE_CAPACITY &&
            count <= capacity) {

            const uint64_t entries_addr = buf_addr + FitnessConstants::BUF_ENTRIES_OFF;
            const size_t entries_bytes = static_cast<size_t>(count) * sizeof(TimerEntry);
            if (count > 0 && in_heap(entries_addr, entries_bytes, heap_base, heap_size)) {
                std::vector<TimerEntry> entries(count);
                if (mem.read_bytes(entries_addr, entries.data(), entries_bytes)) {
                    std::vector<TimerEntry> kept;
                    kept.reserve(count);
                    for (uint32_t i = 0; i < count; ++i) {
                        if (is_cooldown_timer_type(entries[i].value_or_type, cfg)) {
                            ++res.timers_removed;
                        } else {
                            kept.push_back(entries[i]);
                        }
                    }
                    if (res.timers_removed > 0) {
                        // Pad freed tail slots with zeros, write compacted array, then update count.
                        std::vector<TimerEntry> updated(count, TimerEntry{0, 0});
                        for (size_t i = 0; i < kept.size(); ++i) updated[i] = kept[i];
                        if (mem.write_bytes(entries_addr, updated.data(), entries_bytes)) {
                            const uint32_t new_count = static_cast<uint32_t>(kept.size());
                            mem.write(timers_wrapper + FitnessConstants::LIST_COUNT_OFF, new_count);
                        } else {
                            res.timers_removed = 0;
                        }
                    }
                }
            }
        }
    }

    // 5. Age recent workout history entries in child2 (muscle) & child3 (cardio)
    if (cfg.clear_muscle) {
        uint64_t muscle_wrapper = 0;
        if (mem.read(state_addr + FitnessConstants::STATE_MUSCLE_HIST_OFF, muscle_wrapper)) {
            res.muscle_hist_aged = age_history_list(mem, heap_base, heap_size, muscle_wrapper, current_clock);
        }
    }
    if (cfg.clear_cardio) {
        uint64_t cardio_wrapper = 0;
        if (mem.read(state_addr + FitnessConstants::STATE_CARDIO_HIST_OFF, cardio_wrapper)) {
            res.cardio_hist_aged = age_history_list(mem, heap_base, heap_size, cardio_wrapper, current_clock);
        }
    }

    // 6. Restore availability booleans (+0x67 muscle, +0x68 cardio) ONLY on active controller (+0x66 == 1)
    uint8_t active_flag = 0;
    if (mem.read(ctrl.obj_addr + FitnessConstants::CTRL_ACTIVE_FLAG_OFF, active_flag) && active_flag == 1u) {
        if (cfg.clear_muscle) {
            uint8_t muscle_avail = 1;
            if (mem.read(ctrl.obj_addr + FitnessConstants::CTRL_MUSCLE_AVAIL_OFF, muscle_avail) && muscle_avail == 0u) {
                const uint8_t one = 1u;
                if (mem.write(ctrl.obj_addr + FitnessConstants::CTRL_MUSCLE_AVAIL_OFF, one)) {
                    res.muscle_flag_restored = true;
                }
            }
        }
        if (cfg.clear_cardio) {
            uint8_t cardio_avail = 1;
            if (mem.read(ctrl.obj_addr + FitnessConstants::CTRL_CARDIO_AVAIL_OFF, cardio_avail) && cardio_avail == 0u) {
                const uint8_t one = 1u;
                if (mem.write(ctrl.obj_addr + FitnessConstants::CTRL_CARDIO_AVAIL_OFF, one)) {
                    res.cardio_flag_restored = true;
                }
            }
        }
    }

    return res;
}

PluginConfig parse_ini_config(std::string_view text) {
    PluginConfig cfg{};
    std::istringstream iss{std::string(text)};
    std::string line;
    while (std::getline(iss, line)) {
        // Strip comments (# or ;)
        const size_t comment_pos = line.find_first_of(";#");
        if (comment_pos != std::string::npos) line.erase(comment_pos);
        line = trim(line);
        if (line.empty() || line.front() == '[') continue;

        const size_t eq = line.find('=');
        if (eq == std::string::npos) continue;

        const std::string key = to_lower(trim(std::string_view(line).substr(0, eq)));
        const std::string val = trim(std::string_view(line).substr(eq + 1));

        if (key == "enabled") {
            cfg.enabled = parse_bool(val, cfg.enabled);
        } else if (key == "auto_clear") {
            cfg.auto_clear = parse_bool(val, cfg.auto_clear);
        } else if (key == "clear_muscle") {
            cfg.clear_muscle = parse_bool(val, cfg.clear_muscle);
        } else if (key == "clear_cardio") {
            cfg.clear_cardio = parse_bool(val, cfg.clear_cardio);
        } else if (key == "poll_interval_ms") {
            uint32_t ms = 0;
            if (parse_u32(val, ms)) {
                cfg.poll_interval_ms = std::clamp(ms, 100u, 10000u);
            }
        } else if (key == "hotkey_vk") {
            uint32_t vk = 0;
            if (parse_u32(val, vk) && vk > 0 && vk <= 0xFEu) {
                // Reject reserved F9 (0x78) and F10 (0x79)
                if (vk != 0x78u && vk != 0x79u) {
                    cfg.hotkey_vk = vk;
                }
            }
        }
    }
    return cfg;
}

std::string default_ini_contents() {
    return
        "[NoGymCooldown]\n"
        "; Enable or disable the plugin\n"
        "enabled = true\n"
        "; Automatically clear gym & cardio cooldowns in the background\n"
        "auto_clear = true\n"
        "; Clear muscle/strength workout cooldowns (types 2, 3, 6)\n"
        "clear_muscle = true\n"
        "; Clear cardio/stamina workout cooldowns (types 4, 6)\n"
        "clear_cardio = true\n"
        "; Polling interval in milliseconds (100..10000)\n"
        "poll_interval_ms = 500\n"
        "; Manual trigger hotkey (Virtual-Key code; default 0x77 = F8; F9/F10 reserved)\n"
        "hotkey_vk = 0x77\n";
}

size_t aob_scan(const uint8_t* buf, size_t size, std::string_view pattern) {
    if (!buf || size == 0 || pattern.empty()) return SIZE_MAX;

    std::vector<int16_t> bytes;
    std::istringstream iss{std::string(pattern)};
    std::string tok;
    while (iss >> tok) {
        if (tok == "?" || tok == "??") {
            bytes.push_back(-1);
        } else {
            try {
                size_t pos = 0;
                unsigned long v = std::stoul(tok, &pos, 16);
                if (pos != tok.size() || v > 0xFFul) return SIZE_MAX;
                bytes.push_back(static_cast<int16_t>(v));
            } catch (...) {
                return SIZE_MAX;
            }
        }
    }
    if (bytes.empty() || bytes.size() > size) return SIZE_MAX;

    const size_t limit = size - bytes.size();
    for (size_t i = 0; i <= limit; ++i) {
        bool match = true;
        for (size_t j = 0; j < bytes.size(); ++j) {
            if (bytes[j] != -1 && buf[i + j] != static_cast<uint8_t>(bytes[j])) {
                match = false;
                break;
            }
        }
        if (match) return i;
    }
    return SIZE_MAX;
}

} // namespace ngc
