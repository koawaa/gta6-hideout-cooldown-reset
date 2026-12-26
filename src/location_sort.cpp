#include "cmv3/location_sort.hpp"

#include <algorithm>

namespace cmv3 {

void update_and_sort_compounds(
    std::vector<CompoundEntry>& list,
    const Pos3& player_pos,
    bool has_player_pos,
    uint32_t nearest_compound_hash)
{
    for (auto& c : list) {
        c.is_nearest = (nearest_compound_hash != 0 && c.hash == nearest_compound_hash);
        if (has_player_pos && c.has_pos && is_finite_pos(c.pos)) {
            c.dist_m = distance_3d(player_pos, c.pos);
        } else {
            c.dist_m = std::numeric_limits<float>::infinity();
        }
    }

    std::sort(list.begin(), list.end(), [](const CompoundEntry& a, const CompoundEntry& b) {
        if (a.is_nearest != b.is_nearest) return a.is_nearest;
        const bool a_fin = std::isfinite(a.dist_m);
        const bool b_fin = std::isfinite(b.dist_m);
        if (a_fin != b_fin) return a_fin;
        if (a_fin && a.dist_m != b.dist_m) return a.dist_m < b.dist_m;
        if (a.on_cooldown != b.on_cooldown) return a.on_cooldown;
        return a.hash < b.hash;
    });
}

void update_and_sort_stores(
    std::vector<StoreSiteEntry>& list,
    const Pos3& player_pos,
    bool has_player_pos,
    uint32_t nearest_loc_hash,
    uint32_t nearest_site_hash)
{
    for (auto& s : list) {
        const bool match_loc = (nearest_loc_hash != 0 && s.loc_hash == nearest_loc_hash);
        const bool match_site = (nearest_site_hash != 0 && s.site_hash == nearest_site_hash);
        s.is_nearest = match_loc || match_site;
        if (has_player_pos && s.has_pos && is_finite_pos(s.pos)) {
            s.dist_m = distance_3d(player_pos, s.pos);
        } else {
            s.dist_m = std::numeric_limits<float>::infinity();
        }
    }

    std::sort(list.begin(), list.end(), [](const StoreSiteEntry& a, const StoreSiteEntry& b) {
        if (a.is_nearest != b.is_nearest) return a.is_nearest;
        const bool a_fin = std::isfinite(a.dist_m);
        const bool b_fin = std::isfinite(b.dist_m);
        if (a_fin != b_fin) return a_fin;
        if (a_fin && a.dist_m != b.dist_m) return a.dist_m < b.dist_m;
        const uint32_t ak = a.site_hash != 0 ? a.site_hash : a.loc_hash;
        const uint32_t bk = b.site_hash != 0 ? b.site_hash : b.loc_hash;
        return ak < bk;
    });
}

} // namespace cmv3
