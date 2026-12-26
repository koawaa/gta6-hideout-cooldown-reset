#pragma once

#include <cstddef>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace ngc {

// Verified GTA VI Scarlett VM constants (program: story = 0x17CA1D94)
struct FitnessConstants {
    static constexpr uint32_t STORY_PROG_HASH            = 0x17CA1D94u;
    static constexpr uint64_t JASON_CONTROLLER_TYPE_HASH = 0xB7B283EC17D6708Bull; // story:4469
    static constexpr uint64_t LUCIA_CONTROLLER_TYPE_HASH = 0x7A68885AE5FD191Aull; // story:2973
    static constexpr uint64_t JASON_STATE_TYPE_HASH      = 0xA18D039024CD9591ull; // story:3921
    static constexpr uint64_t LUCIA_STATE_TYPE_HASH      = 0x212ADFF2C2AE31BEull; // story:782

    // Scarlett TypeRecord & scrProgram layout
    static constexpr size_t TR_TYPE_HASH_OFF     = 0x10;
    static constexpr size_t TR_PROG_PTR_OFF      = 0x50;
    static constexpr size_t TR_STRIDE            = 0x88;
    static constexpr size_t PROG_HASH_OFF        = 0x10;
    static constexpr size_t PROG_TYPES_ARR_OFF   = 0x30;
    static constexpr uint64_t PTR_MASK_56        = 0x00FFFFFFFFFFFFFFull;

    // Fitness Controller struct offsets (story:4469 / story:2973, size 0xA0)
    static constexpr size_t CTRL_STATE_PTR_OFF    = 0x50;
    static constexpr size_t CTRL_CLOCK_OFF        = 0x60; // In-game clock in seconds
    static constexpr size_t CTRL_ACTIVE_FLAG_OFF  = 0x66; // 1 when active/initialized
    static constexpr size_t CTRL_MUSCLE_AVAIL_OFF = 0x67; // 1 = available, 0 = locked
    static constexpr size_t CTRL_CARDIO_AVAIL_OFF = 0x68; // 1 = available, 0 = locked

    // Fitness State struct offsets (story:3921 / story:782)
    static constexpr size_t STATE_MUSCLE_HIST_OFF = 0x58; // child2: muscle set history
    static constexpr size_t STATE_CARDIO_HIST_OFF = 0x60; // child3: cardio set history
    static constexpr size_t STATE_TIMERS_OFF      = 0x70; // child5: fitness timer queue

    // List wrapper & backing buffer offsets
    static constexpr size_t LIST_BUF_PTR_OFF  = 0x08;
    static constexpr size_t LIST_COUNT_OFF    = 0x10;
    static constexpr size_t BUF_CAPACITY_OFF  = 0x08;
    static constexpr size_t BUF_ENTRIES_OFF   = 0x28;
    static constexpr uint32_t MAX_SAFE_CAPACITY = 64u;

    // Timer type IDs in child5 (8-byte entries: { uint32_t expireClockSec, uint32_t typeId })
    // Natural decay timers (0, 1) and sleep/daily checkpoints (8, 9) are NEVER touched.
    static constexpr uint32_t TIMER_MUSCLE_12H = 2u; // set1 + 43200s (12 in-game hours)
    static constexpr uint32_t TIMER_MUSCLE_16H = 3u; // set3 + 57600s (16 in-game hours)
    static constexpr uint32_t TIMER_CARDIO_16H = 4u; // cardio + 57600s (16 in-game hours)
    static constexpr uint32_t TIMER_REST_CAP   = 6u; // rest/session-cap sentinel (0, 6)

    // History aging window (in-game seconds)
    static constexpr uint32_t HISTORY_WINDOW_SEC = 86400u; // 24 in-game hours
    static constexpr uint32_t HISTORY_AGE_TO_SEC = 90000u; // 25 in-game hours ago
    static constexpr uint32_t MIN_VALID_CLOCK    = 100000u;
};

struct TimerEntry {
    uint32_t clock_sec = 0;
    uint32_t value_or_type = 0;
};

struct PluginConfig {
    bool enabled = true;
    bool auto_clear = true;
    bool clear_muscle = true;
    bool clear_cardio = true;
    uint32_t poll_interval_ms = 500u;
    uint32_t hotkey_vk = 0x77u; // VK_F8 (F9=0x78 and F10=0x79 are reserved)
};

struct ControllerHandle {
    uint64_t obj_addr = 0;
    uint64_t tr_addr = 0;
    uint64_t type_hash = 0;
    uint64_t expected_state_type_hash = 0;
    const char* name = "unknown";
};

struct ClearResult {
    bool valid = false;
    uint32_t timers_removed = 0;
    uint32_t muscle_hist_aged = 0;
    uint32_t cardio_hist_aged = 0;
    bool muscle_flag_restored = false;
    bool cardio_flag_restored = false;

    bool any_change() const {
        return timers_removed > 0 || muscle_hist_aged > 0 || cardio_hist_aged > 0 ||
               muscle_flag_restored || cardio_flag_restored;
    }
};

// Abstract memory accessor so core logic is 100% unit-testable on any OS.
class IMemoryAccessor {
public:
    virtual ~IMemoryAccessor() = default;
    virtual bool read_bytes(uint64_t addr, void* out, size_t len) const = 0;
    virtual bool write_bytes(uint64_t addr, const void* data, size_t len) = 0;

    template <typename T>
    bool read(uint64_t addr, T& out) const {
        return read_bytes(addr, &out, sizeof(T));
    }

    template <typename T>
    bool write(uint64_t addr, const T& val) {
        return write_bytes(addr, &val, sizeof(T));
    }
};

// Validates that tr_addr is a genuine Scarlett TypeRecord belonging to expected_prog_hash
// and matching expected_type_hash.
bool validate_type_record(
    const IMemoryAccessor& mem,
    uint64_t tr_addr,
    uint32_t expected_prog_hash,
    uint64_t expected_type_hash);

// Scans a Scarlett heap region [heap_base, heap_base + heap_size) for Jason & Lucia
// Fitness Controller objects.
std::vector<ControllerHandle> find_fitness_controllers(
    const IMemoryAccessor& mem,
    uint64_t heap_base,
    size_t heap_size);

// Surgically clears workout cooldown timers (types 2, 3, 4, 6), ages recent workout
// history entries, and restores availability flags (+0x67, +0x68) without touching
// natural decay timers (types 0, 1) or sleep/daily checkpoints (types 8, 9).
ClearResult clear_controller_cooldowns(
    IMemoryAccessor& mem,
    uint64_t heap_base,
    size_t heap_size,
    const ControllerHandle& ctrl,
    const PluginConfig& cfg);

// Parses INI configuration text. Rejects reserved F9 (0x78) and F10 (0x79) hotkeys.
PluginConfig parse_ini_config(std::string_view text);

// Returns default INI file contents.
std::string default_ini_contents();

// Wildcard AOB scanner (pattern tokens like "48 8B 05 ? ? ? ? 48 85 C0").
// Returns offset within [buf, buf + size), or SIZE_MAX if not found.
size_t aob_scan(const uint8_t* buf, size_t size, std::string_view pattern);

} // namespace ngc
