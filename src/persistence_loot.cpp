#include "cmv3/persistence_loot.hpp"

#include <algorithm>
#include <array>
#include <cmath>
#include <cstring>
#include <unordered_set>

namespace cmv3 {

namespace {

template <typename T>
bool read_pod(const IPersistenceMemory& mem, uint64_t addr, T& out) {
    return mem.read_bytes(addr, &out, sizeof(T));
}

} // namespace

PersistenceScanResult collect_persisted_entities_in_radius(
    const IPersistenceMemory& mem,
    uint64_t game_base,
    uint64_t game_image_size,
    const Pos3& center,
    float radius_m)
{
    PersistenceScanResult res{};

    if (game_base < 0x10000ull || game_image_size < PersistenceRvas::kMinImageSize) {
        res.error = "game image base/size invalid or mismatched build";
        return res;
    }
    if (!is_finite_pos(center) || !std::isfinite(radius_m) || radius_m <= 0.0f || radius_m > 500.0f) {
        res.error = "invalid center or radius";
        return res;
    }

    uint32_t groups = 0;
    uint32_t count = 0;
    uint64_t groups_buf = 0;
    uint32_t arr1_count = 0;
    uint64_t arr1_ptr = 0;

    if (!read_pod(mem, game_base + PersistenceRvas::kSwissGroupsRva, groups) ||
        !read_pod(mem, game_base + PersistenceRvas::kSwissCountRva, count) ||
        !read_pod(mem, game_base + PersistenceRvas::kSwissGroupsBufPtrRva, groups_buf) ||
        !read_pod(mem, game_base + PersistenceRvas::kArr1CountRva, arr1_count) ||
        !read_pod(mem, game_base + PersistenceRvas::kArr1PtrRva, arr1_ptr)) {
        res.error = "failed to read CEntityPersistence header globals";
        return res;
    }

    res.swiss_groups = groups;
    res.swiss_count = count;
    res.arr1_count = arr1_count;

    if (groups == 0u || groups > PersistenceRvas::kMaxSaneGroups) {
        res.error = "Swiss table groups count out of sane bounds";
        return res;
    }
    if (static_cast<uint64_t>(count) > static_cast<uint64_t>(groups) * PersistenceRvas::kSwissSlotsPerGroup) {
        res.error = "Swiss table count exceeds groups * 16";
        return res;
    }
    if (groups_buf < 0x10000ull || arr1_ptr < 0x10000ull) {
        res.error = "null or invalid persistence buffer pointer";
        return res;
    }
    if (arr1_count == 0u || arr1_count > PersistenceRvas::kMaxSaneArr1Count) {
        res.error = "Arr1 count out of sane bounds";
        return res;
    }

    if (count == 0u) {
        res.ok = true;
        return res;
    }

    const float radius_sq = radius_m * radius_m;
    std::array<uint8_t, PersistenceRvas::kSwissGroupStride> group_raw{};
    std::unordered_set<uint64_t> seen;
    seen.reserve(64);

    for (uint32_t g = 0; g < groups; ++g) {
        const uint64_t group_addr = groups_buf + static_cast<uint64_t>(g) * PersistenceRvas::kSwissGroupStride;
        if (!mem.read_bytes(group_addr, group_raw.data(), group_raw.size())) {
            res.error = "failed to read Swiss group buffer";
            return res;
        }

        for (size_t s = 0; s < PersistenceRvas::kSwissSlotsPerGroup; ++s) {
            const uint8_t ctrl = group_raw[s];
            if (ctrl >= 0x80u) {
                continue; // empty (0x80) or tombstone (0xFE/0xFF)
            }

            SwissSlot slot{};
            std::memcpy(&slot, group_raw.data() + 16u + s * PersistenceRvas::kSwissSlotStride, sizeof(SwissSlot));
            ++res.slots_visited;

            if (slot.guid == 0ull || slot.main_idx == PersistenceRvas::kEmptyIndex) {
                continue;
            }
            if (static_cast<uint32_t>(slot.main_idx) >= arr1_count) {
                continue;
            }

            Arr1Entry entry{};
            const uint64_t entry_addr = arr1_ptr + static_cast<uint64_t>(slot.main_idx) * PersistenceRvas::kArr1Stride;
            if (!mem.read_bytes(entry_addr, &entry, sizeof(Arr1Entry))) {
                continue;
            }

            const Pos3 p{entry.x, entry.y, entry.z};
            if (!is_finite_pos(p)) {
                continue;
            }

            const float dx = p.x - center.x;
            const float dy = p.y - center.y;
            const float dz = p.z - center.z;
            const float dist_sq = dx * dx + dy * dy + dz * dz;
            if (dist_sq <= radius_sq) {
                if (seen.insert(slot.guid).second) {
                    res.guids.push_back(slot.guid);
                    if (res.guids.size() >= PersistenceRvas::kMaxCollectPerPass) {
                        res.ok = true;
                        return res;
                    }
                }
            }
        }
    }

    res.ok = true;
    return res;
}

PersistenceClearResult clear_persisted_entities_in_radius(
    const IPersistenceMemory& mem,
    uint64_t game_base,
    uint64_t game_image_size,
    const Pos3& center,
    float radius_m,
    const std::function<bool(uint64_t)>& remove_fn)
{
    PersistenceClearResult out{};
    if (!remove_fn) {
        out.error = "remove_fn unavailable";
        return out;
    }

    const PersistenceScanResult scan = collect_persisted_entities_in_radius(
        mem, game_base, game_image_size, center, radius_m);
    if (!scan.ok) {
        out.error = scan.error;
        return out;
    }

    out.matched = static_cast<uint32_t>(scan.guids.size());
    for (uint64_t guid : scan.guids) {
        if (remove_fn(guid)) {
            ++out.removed;
        } else {
            ++out.failed_calls;
        }
    }
    out.ok = true;
    return out;
}

} // namespace cmv3
