#pragma once

#include <cmath>
#include <cstdint>
#include <limits>
#include <string>
#include <vector>

namespace cmv3 {

struct Pos3 {
    float x = 0.0f;
    float y = 0.0f;
    float z = 0.0f;
};

[[nodiscard]] inline bool is_finite_pos(const Pos3& p) noexcept {
    return std::isfinite(p.x) && std::isfinite(p.y) && std::isfinite(p.z);
}

[[nodiscard]] inline bool is_plausible_world_coord(const Pos3& p) noexcept {
    if (!is_finite_pos(p)) return false;
    if (std::fabs(p.x) > 15000.0f || std::fabs(p.y) > 15000.0f) return false;
    if (p.z < -500.0f || p.z > 3000.0f) return false;
    const float xy2 = p.x * p.x + p.y * p.y;
    return xy2 > 1.0f;
}

[[nodiscard]] inline float distance_3d(const Pos3& a, const Pos3& b) noexcept {
    const float dx = a.x - b.x;
    const float dy = a.y - b.y;
    const float dz = a.z - b.z;
    return std::sqrt(dx * dx + dy * dy + dz * dz);
}

struct CompoundEntry {
    uint32_t hash = 0;
    uint32_t site_hash = 0;
    Pos3 pos{};
    bool has_pos = false;
    float dist_m = std::numeric_limits<float>::infinity();
    bool is_nearest = false;
    bool bit10 = false;
    bool looted = false;
    int32_t rec = 0;
    int32_t rst = 0;
    bool on_cooldown = false;
};

struct StoreSiteEntry {
    uint32_t loc_hash = 0;
    uint32_t site_hash = 0;
    std::string tag;
    Pos3 pos{};
    bool has_pos = false;
    float dist_m = std::numeric_limits<float>::infinity();
    bool is_nearest = false;
    int32_t site_state = -1;
    int32_t loc_flags = 0;
    bool has_loc_flags = false;
    bool unavailable = false;
};

void update_and_sort_compounds(std::vector<CompoundEntry>& list, const Pos3& player_pos, bool has_player_pos, uint32_t nearest_compound_hash);
void update_and_sort_stores(std::vector<StoreSiteEntry>& list, const Pos3& player_pos, bool has_player_pos, uint32_t nearest_loc_hash, uint32_t nearest_site_hash);

} // namespace cmv3
