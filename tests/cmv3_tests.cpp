#include "cmv3/location_sort.hpp"
#include "cmv3/overlay_config.hpp"
#include "cmv3/persistence_loot.hpp"

#include <cassert>
#include <cmath>
#include <cstring>
#include <iostream>
#include <limits>
#include <map>
#include <vector>

namespace {

class MockMemory final : public cmv3::IPersistenceMemory {
public:
    void write_region(uint64_t addr, const void* data, size_t len) {
        const auto* bytes = static_cast<const uint8_t*>(data);
        regions_[addr] = std::vector<uint8_t>(bytes, bytes + len);
    }

    template <typename T>
    void write_pod(uint64_t addr, const T& val) {
        write_region(addr, &val, sizeof(T));
    }

    bool read_bytes(uint64_t addr, void* out, size_t len) const override {
        for (const auto& [base, buf] : regions_) {
            if (addr >= base && addr + len <= base + buf.size()) {
                std::memcpy(out, buf.data() + (addr - base), len);
                return true;
            }
        }
        return false;
    }

private:
    std::map<uint64_t, std::vector<uint8_t>> regions_;
};

void test_swiss_table_and_radius_filter() {
    MockMemory mem;
    constexpr uint64_t kBase = 0x140000000ull;
    constexpr uint64_t kImgSize = 0x0B000000ull;
    constexpr uint64_t kGroupsBuf = 0x200000000ull;
    constexpr uint64_t kArr1Buf = 0x210000000ull;

    // 2 Swiss groups, 5 occupied entries
    mem.write_pod<uint32_t>(kBase + cmv3::PersistenceRvas::kSwissGroupsRva, 2u);
    mem.write_pod<uint32_t>(kBase + cmv3::PersistenceRvas::kSwissCountRva, 5u);
    mem.write_pod<uint64_t>(kBase + cmv3::PersistenceRvas::kSwissGroupsBufPtrRva, kGroupsBuf);
    mem.write_pod<uint32_t>(kBase + cmv3::PersistenceRvas::kArr1CountRva, 5u);
    mem.write_pod<uint64_t>(kBase + cmv3::PersistenceRvas::kArr1PtrRva, kArr1Buf);

    // Build Arr1: center = (100, 200, 10), radius = 45m
    std::vector<cmv3::Arr1Entry> arr1(5);
    arr1[0] = { 0x1111ull, 110.0f, 205.0f, 10.0f, 0u }; // ~11.2m -> IN
    arr1[1] = { 0x2222ull, 145.0f, 200.0f, 10.0f, 0u }; // 45.0m exact -> IN
    arr1[2] = { 0x3333ull, 146.0f, 200.0f, 10.0f, 0u }; // 46.0m -> OUT
    arr1[3] = { 0x4444ull, std::numeric_limits<float>::quiet_NaN(), 200.0f, 10.0f, 0u }; // NaN -> OUT
    arr1[4] = { 0x5555ull, 100.0f, 200.0f, 30.0f, 0u }; // 20.0m -> IN
    mem.write_region(kArr1Buf, arr1.data(), arr1.size() * sizeof(cmv3::Arr1Entry));

    // Build 2 Swiss groups (stride 0x110)
    std::vector<uint8_t> groups(2u * cmv3::PersistenceRvas::kSwissGroupStride, 0x80u);
    auto set_slot = [&](size_t g, size_t s, uint8_t ctrl, uint64_t guid, uint16_t main_idx) {
        uint8_t* gp = groups.data() + g * cmv3::PersistenceRvas::kSwissGroupStride;
        gp[s] = ctrl;
        cmv3::SwissSlot slot{ guid, main_idx, 0xFFFFu, 0xFFFFu, 0xFFFFu };
        std::memcpy(gp + 16u + s * 16u, &slot, sizeof(slot));
    };

    set_slot(0, 0, 0x12u, 0xAAA1ull, 0u);     // IN
    set_slot(0, 3, 0x7Fu, 0xAAA2ull, 1u);     // IN (boundary 45.0m)
    set_slot(0, 4, 0xFEu, 0xDEADull, 0u);     // tombstone -> SKIP
    set_slot(0, 5, 0x05u, 0xAAA3ull, 2u);     // OUT (46m)
    set_slot(1, 1, 0x22u, 0xAAA4ull, 3u);     // NaN -> SKIP
    set_slot(1, 2, 0x33u, 0xAAA5ull, 4u);     // IN
    set_slot(1, 7, 0x44u, 0xBAD1ull, 99u);    // main_idx >= arr1_count -> SKIP
    set_slot(1, 8, 0x45u, 0xBAD2ull, 0xFFFFu);// empty main_idx -> SKIP
    set_slot(1, 9, 0x46u, 0xAAA1ull, 0u);     // duplicate GUID -> deduplicated!
    mem.write_region(kGroupsBuf, groups.data(), groups.size());

    // Verify collect-before-mutate: mutate memory inside remove_fn and confirm all 3 GUIDs still get called
    std::vector<uint64_t> removed;
    const auto res = cmv3::clear_persisted_entities_in_radius(
        mem, kBase, kImgSize, cmv3::Pos3{100.0f, 200.0f, 10.0f}, 45.0f,
        [&](uint64_t guid) -> bool {
            // Mutate Swiss table to 0 during removal to prove scan already finished before any removal!
            mem.write_pod<uint32_t>(kBase + cmv3::PersistenceRvas::kSwissGroupsRva, 0u);
            removed.push_back(guid);
            return true;
        });

    assert(res.ok);
    assert(res.matched == 3u);
    assert(res.removed == 3u);
    assert(res.failed_calls == 0u);
    assert(removed.size() == 3u);
    assert(removed[0] == 0xAAA1ull);
    assert(removed[1] == 0xAAA2ull);
    assert(removed[2] == 0xAAA5ull);
    std::cout << "[PASS] test_swiss_table_and_radius_filter" << std::endl;
}

void test_corrupt_bounds_rejection() {
    MockMemory mem;
    constexpr uint64_t kBase = 0x140000000ull;

    // 1. Mismatched image size
    {
        auto r = cmv3::collect_persisted_entities_in_radius(mem, kBase, 0x01000000ull, {0, 0, 0}, 45.0f);
        assert(!r.ok);
    }
    // 2. Bogus groups > 65536
    {
        mem.write_pod<uint32_t>(kBase + cmv3::PersistenceRvas::kSwissGroupsRva, 999999u);
        mem.write_pod<uint32_t>(kBase + cmv3::PersistenceRvas::kSwissCountRva, 10u);
        mem.write_pod<uint64_t>(kBase + cmv3::PersistenceRvas::kSwissGroupsBufPtrRva, 0x200000000ull);
        mem.write_pod<uint32_t>(kBase + cmv3::PersistenceRvas::kArr1CountRva, 100u);
        mem.write_pod<uint64_t>(kBase + cmv3::PersistenceRvas::kArr1PtrRva, 0x210000000ull);
        auto r = cmv3::collect_persisted_entities_in_radius(mem, kBase, 0x0B000000ull, {0, 0, 0}, 45.0f);
        assert(!r.ok);
    }
    // 3. count > groups * 16
    {
        mem.write_pod<uint32_t>(kBase + cmv3::PersistenceRvas::kSwissGroupsRva, 2u);
        mem.write_pod<uint32_t>(kBase + cmv3::PersistenceRvas::kSwissCountRva, 100u);
        auto r = cmv3::collect_persisted_entities_in_radius(mem, kBase, 0x0B000000ull, {0, 0, 0}, 45.0f);
        assert(!r.ok);
    }
    // 4. Null groupsBuf
    {
        mem.write_pod<uint32_t>(kBase + cmv3::PersistenceRvas::kSwissGroupsRva, 2u);
        mem.write_pod<uint32_t>(kBase + cmv3::PersistenceRvas::kSwissCountRva, 5u);
        mem.write_pod<uint64_t>(kBase + cmv3::PersistenceRvas::kSwissGroupsBufPtrRva, 0ull);
        auto r = cmv3::collect_persisted_entities_in_radius(mem, kBase, 0x0B000000ull, {0, 0, 0}, 45.0f);
        assert(!r.ok);
    }
    std::cout << "[PASS] test_corrupt_bounds_rejection" << std::endl;
}

void test_compound_distance_sorting() {
    std::vector<cmv3::CompoundEntry> list(4);
    list[0] = { 0x100u, 0x1u, {500.0f, 0.0f, 0.0f}, true, 0.0f, false, false, false, 0, 0, false };
    list[1] = { 0x200u, 0x2u, {0.0f, 0.0f, 0.0f}, false, 0.0f, false, true, false, 0, 0, true };
    list[2] = { 0x300u, 0x3u, {20.0f, 0.0f, 0.0f}, true, 0.0f, false, false, false, 0, 0, false };
    list[3] = { 0x400u, 0x4u, {100.0f, 0.0f, 0.0f}, true, 0.0f, false, false, false, 0, 0, false };

    cmv3::update_and_sort_compounds(list, cmv3::Pos3{0.0f, 0.0f, 0.0f}, true, 0x400u);
    assert(list[0].hash == 0x400u && list[0].is_nearest); // nearest priority
    assert(list[1].hash == 0x300u && std::fabs(list[1].dist_m - 20.0f) < 0.01f);
    assert(list[2].hash == 0x100u && std::fabs(list[2].dist_m - 500.0f) < 0.01f);
    assert(list[3].hash == 0x200u && !std::isfinite(list[3].dist_m));
    std::cout << "[PASS] test_compound_distance_sorting" << std::endl;
}


void test_overlay_ini_and_keybinds() {
    // Default is PGUP (0x21)
    {
        auto cfg = cmv3::parse_overlay_ini("");
        assert(cfg.toggle_vk == 0x21u);
        assert(cmv3::vk_to_name(cfg.toggle_vk) == "PGUP");
    }
    // Round-trip PGUP, PGDN, F7, hex 0x24 (HOME)
    {
        cmv3::OverlayConfig in{ 0x22u };
        auto text = cmv3::format_overlay_ini(in);
        auto out = cmv3::parse_overlay_ini(text);
        assert(out.toggle_vk == 0x22u);
        assert(cmv3::vk_to_name(out.toggle_vk) == "PGDN");
    }
    {
        auto cfg = cmv3::parse_overlay_ini("toggle_key = 0x24 ; HOME\n");
        assert(cfg.toggle_vk == 0x24u);
        assert(cmv3::vk_to_name(cfg.toggle_vk) == "HOME");
    }
    {
        auto cfg = cmv3::parse_overlay_ini("toggle_key=F7\n");
        assert(cfg.toggle_vk == 0x76u);
        assert(cmv3::vk_to_name(cfg.toggle_vk) == "F7");
    }
    // Reject reserved VODKA keys (F9=0x78, F10=0x79) and nav keys (Enter/Esc/Up)
    {
        assert(!cmv3::is_valid_rebind_vk(0x78u));
        assert(!cmv3::is_valid_rebind_vk(0x79u));
        assert(!cmv3::is_valid_rebind_vk(0x0Du));
        assert(!cmv3::is_valid_rebind_vk(0x1Bu));
        assert(!cmv3::is_valid_rebind_vk(0x26u));
        auto cfg = cmv3::parse_overlay_ini("toggle_key=F9\n");
        assert(cfg.toggle_vk == 0x21u); // falls back to PGUP
    }
    // Scroll window clamping
    {
        auto w0 = cmv3::compute_scroll_window(70u, 0u, 10u);
        assert(w0.start == 0u && w0.end == 10u);
        auto wMid = cmv3::compute_scroll_window(70u, 35u, 10u);
        assert(wMid.start == 30u && wMid.end == 40u);
        auto wEnd = cmv3::compute_scroll_window(70u, 69u, 10u);
        assert(wEnd.start == 60u && wEnd.end == 70u);
        auto wClamp = cmv3::compute_scroll_window(5u, 99u, 10u);
        assert(wClamp.start == 0u && wClamp.end == 5u);
    }
    {
        auto cfg = cmv3::parse_overlay_ini("toggle_key=PGDN\nui_scale=1.25\n");
        assert(cfg.toggle_vk == 0x22u);
        assert(std::fabs(cfg.ui_scale - 1.25f) < 0.001f);
        auto text = cmv3::format_overlay_ini(cfg);
        auto again = cmv3::parse_overlay_ini(text);
        assert(again.toggle_vk == 0x22u);
        assert(std::fabs(again.ui_scale - 1.25f) < 0.001f);
        auto low = cmv3::parse_overlay_ini("ui_scale=0.2\n");
        assert(std::fabs(low.ui_scale - 0.7f) < 0.001f);
        auto high = cmv3::parse_overlay_ini("ui_scale=9\n");
        assert(std::fabs(high.ui_scale - 2.0f) < 0.001f);
        auto missing = cmv3::parse_overlay_ini("toggle_key=PGUP\n");
        assert(std::fabs(missing.ui_scale - 1.0f) < 0.001f);
        assert(missing.toggle_vk == 0x21u);
    }
    std::cout << "[PASS] test_overlay_ini_and_keybinds" << std::endl;
}

} // namespace

int main() {
    test_swiss_table_and_radius_filter();
    test_corrupt_bounds_rejection();
    test_compound_distance_sorting();
    test_overlay_ini_and_keybinds();
    std::cout << "ALL CMV3 UNIT TESTS PASSED." << std::endl;
    return 0;
}
