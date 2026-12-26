#pragma once

#ifdef _WIN32

#include "cmv3/persistence_loot.hpp"
#include "scarlett_fitness.hpp"

#include <cstddef>
#include <cstdint>
#include <vector>

namespace cmv3 {

struct HeapRegion {
    uint64_t base = 0;
    size_t size = 0;
    bool via_fast_path = false;
};

struct GameImageInfo {
    uint64_t base = 0;
    uint64_t size = 0;
    bool is_larp_dll = false;
};

class WinMemory final : public ngc::IMemoryAccessor, public IPersistenceMemory {
public:
    bool read_bytes(uint64_t addr, void* out, size_t len) const override;
    bool write_bytes(uint64_t addr, const void* data, size_t len) override;

    static GameImageInfo find_game_image_info();
    static bool is_executable_address(uint64_t addr);
    static bool guarded_remove_persisted_entity(uint64_t fn_addr, uint64_t guid);
};

bool discover_scarlett_fitness(
    WinMemory& mem,
    HeapRegion& out_heap,
    std::vector<ngc::ControllerHandle>& out_controllers);

} // namespace cmv3

#endif // _WIN32
