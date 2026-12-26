#pragma once

#include "cmv3/location_sort.hpp"

#include <cstddef>
#include <cstdint>
#include <functional>
#include <string>
#include <vector>

namespace cmv3 {

// Verified GTA VI 1.0.2.1 RVAs (relative to ImageBase 0x140000000 / live larp-image-*.dll)
struct PersistenceRvas {
    static constexpr uint64_t kMinImageSize          = 0x0AA00000ull;
    static constexpr uint64_t kSwissGroupsRva        = 0x0A9EC900ull; // uint32_t groups
    static constexpr uint64_t kSwissCountRva         = 0x0A9EC904ull; // uint32_t count
    static constexpr uint64_t kSwissGroupsBufPtrRva  = 0x0A9EC908ull; // void* groupsBuf
    static constexpr uint64_t kArr1CountRva          = 0x076D47D8ull; // uint32_t count (cap at +4)
    static constexpr uint64_t kArr1PtrRva            = 0x076D47E0ull; // void* ptr
    static constexpr uint64_t kRemoveEntityFnRva     = 0x026561B0ull; // void(*)(uint64_t guid)

    static constexpr size_t   kSwissGroupStride      = 0x110u; // 16B ctrl + 16 * 16B slots
    static constexpr size_t   kSwissSlotsPerGroup    = 16u;
    static constexpr size_t   kSwissSlotStride       = 16u;
    static constexpr size_t   kArr1Stride            = 0x18u;  // u64 hash, f32 x,y,z, u32 meta
    static constexpr uint16_t kEmptyIndex            = 0xFFFFu;

    static constexpr uint32_t kMaxSaneGroups         = 65536u;
    static constexpr uint32_t kMaxSaneArr1Count      = 1000000u;
    static constexpr size_t   kMaxCollectPerPass     = 4096u;
};

#pragma pack(push, 1)
struct SwissSlot {
    uint64_t guid;
    uint16_t main_idx;
    uint16_t list1_head;
    uint16_t list2_head;
    uint16_t list3_head;
};
static_assert(sizeof(SwissSlot) == 16u, "SwissSlot must be 16 bytes");

struct Arr1Entry {
    uint64_t hash;
    float x;
    float y;
    float z;
    uint32_t meta;
};
static_assert(sizeof(Arr1Entry) == 0x18u, "Arr1Entry must be 0x18 bytes");
#pragma pack(pop)

class IPersistenceMemory {
public:
    virtual ~IPersistenceMemory() = default;
    virtual bool read_bytes(uint64_t addr, void* out, size_t len) const = 0;
};

struct PersistenceScanResult {
    bool ok = false;
    std::string error;
    uint32_t swiss_groups = 0;
    uint32_t swiss_count = 0;
    uint32_t arr1_count = 0;
    uint32_t slots_visited = 0;
    std::vector<uint64_t> guids;
};

// Pure read-only scan: validates headers/bounds and collects matching entity GUIDs
// strictly within 3D distance <= radius_m of center. Never mutates during iteration.
PersistenceScanResult collect_persisted_entities_in_radius(
    const IPersistenceMemory& mem,
    uint64_t game_base,
    uint64_t game_image_size,
    const Pos3& center,
    float radius_m);

struct PersistenceClearResult {
    bool ok = false;
    std::string error;
    uint32_t matched = 0;
    uint32_t removed = 0;
    uint32_t failed_calls = 0;
};

// Collect-then-mutate driver: calls collect_persisted_entities_in_radius FIRST,
// then invokes remove_fn(guid) for each collected GUID.
PersistenceClearResult clear_persisted_entities_in_radius(
    const IPersistenceMemory& mem,
    uint64_t game_base,
    uint64_t game_image_size,
    const Pos3& center,
    float radius_m,
    const std::function<bool(uint64_t)>& remove_fn);

} // namespace cmv3
