#ifdef _WIN32

#include "cmv3/location_sort.hpp"
#include "cmv3/menu_ext.hpp"
#include "cmv3/overlay_config.hpp"
#include "cmv3/persistence_loot.hpp"
#include "scarlett_fitness.hpp"
#include "win_memory.hpp"

#include <vise.hpp>
#include <vise_natives.hpp>

#ifndef WIN32_LEAN_AND_MEAN
#define WIN32_LEAN_AND_MEAN
#endif
#include <windows.h>

#include <algorithm>
#include <array>
#include <atomic>
#include <cmath>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <mutex>
#include <string>
#include <unordered_map>
#include <unordered_set>
#include <vector>

namespace {

constexpr const char* kPluginName    = "Cooldown Manager v3.0";
constexpr const char* kPluginVersion = "3.0.0";
constexpr const char* kPluginAuthor  = "koawaa";

constexpr uint32_t kDisbandFlagBit   = 10u;
constexpr uint32_t kResetReasonHash  = 0x77E1632Du;
constexpr size_t   kArrayDataOff     = 0x28u;
constexpr size_t   kMetaSiteHashOff  = 0x28u;
constexpr uint32_t kMaxCompounds     = 256u;
constexpr size_t   kHideoutMenuSlots = 69u;
constexpr size_t   kStoreMenuSlots   = 24u;
constexpr float    kNearestRadiusM   = 150.0f;
constexpr float    kHideoutRadiusM   = 500.0f;

constexpr int32_t kLockBits[] = { 1, 7, 9, 10, 11, 17, 19 };

struct StoreTypeProbe {
    const char* name;
    uint32_t hash;
};

constexpr StoreTypeProbe kStoreTypes[] = {
    { "any",        0x00000000u },
    { "doc_E347",   0xE347EC05u },
    { "doc_A696",   0xA69609A4u },
    { "store",      0x3DDBBB72u },
    { "shop",       0xDBE4BF79u },
    { "conv_store", 0x6DE5B7DAu },
    { "247",        0x8682D33Fu },
    { "gas",        0x0F37F58Fu },
    { "bank",       0x3A15DB98u },
};

constexpr float kLootRadiusChoices[] = { 25.0f, 45.0f, 75.0f };
constexpr const char* kLootRadiusLabels[] = { "25m", "45m (default)", "75m" };
constexpr uint32_t kLootRadiusChoiceCount = 3u;

// Aligned script struct buffer: +0x08 is 16-byte aligned (matches VISE Luau sbuf ABI).
struct alignas(16) ScriptStructBuf {
    uint8_t pad[8];
    uint8_t data[256];
};
static_assert(offsetof(ScriptStructBuf, data) == 8u, "sbuf must sit 8 bytes past 16B boundary");

struct alignas(16) NativeBuf256 {
    uint8_t data[256];
};

enum class MenuView { Main, Hideouts, Stores, Loot, Gym };

enum class ActionKind {
    ResetNearest,
    ResetAllHideouts,
    RefreshLists,
    ClearLootHere,
    ResetHideoutSlot,
    ResetStoreSlot,
    ShowMain,
    ShowHideouts,
    ShowStores,
    ShowLoot,
    ShowGym,
    StartRebind,
};

struct PendingAction {
    ActionKind kind = ActionKind::RefreshLists;
    size_t slot_index = 0;
};

// Global plugin state (owned on script tick thread unless noted)
vise::Host g_host(nullptr);
vise_handle_t g_tick_handle{};
vise_handle_t g_hud_handle{};
vise_handle_t g_key_handle{};
bool g_has_hud = false;
bool g_has_key = false;

std::filesystem::path g_ini_path{};
std::atomic<uint32_t> g_toggle_vk{cmv3::kDefaultToggleVk};
std::atomic<float> g_ui_scale{cmv3::kDefaultUiScale};
std::atomic<bool> g_overlay_open{false};
std::atomic<bool> g_waiting_rebind{false};

enum class KeyEvtKind { Toggle, Up, Down, Left, Right, Enter, Back, StartRebind, CompleteRebind, CancelRebind };
struct KeyEvt { KeyEvtKind kind = KeyEvtKind::Toggle; uint32_t vk = 0; };
std::mutex g_key_mutex{};
std::vector<KeyEvt> g_key_events{};

struct OverlayRow {
    std::string left;
    std::string right;
    bool accent_right = false;
    bool primary_action = false;
    bool is_info = false;
};

struct OverlaySnapshot {
    bool open = false;
    bool waiting_rebind = false;
    MenuView view = MenuView::Main;
    size_t selected = 0;
    std::string header_right = "v3.0";
    std::string title = "COOLDOWN MANAGER";
    std::string toggle_key_name = "PGUP";
    std::string status_text = "Ready";
    std::vector<OverlayRow> rows{};
};

std::mutex g_overlay_mutex{};
OverlaySnapshot g_overlay_snap{};
MenuView g_ov_view = MenuView::Main;
size_t g_ov_selected = 0;
std::string g_last_status = "Ready";
double g_ov_refresh_ms = 0.0;
cmv3::WinMemory g_mem{};
cmv3::GameImageInfo g_image{};
bool g_persistence_ready = false;

// Options
std::atomic<bool> g_opt_respawn_loot{true};
std::atomic<bool> g_opt_no_gym_cooldown{false};
std::atomic<int32_t> g_opt_loot_radius_idx{1}; // 45m

// Pillar 4 (No Gym Cooldown)
cmv3::HeapRegion g_gym_heap{};
ngc::PluginConfig g_gym_cfg{};
std::vector<ngc::ControllerHandle> g_gym_controllers{};
double g_gym_accum_ms = 0.0;
double g_gym_rediscover_cooldown_ms = 0.0;

// Cached world lists
std::vector<cmv3::CompoundEntry> g_compounds{};
std::unordered_map<uint32_t, uint32_t> g_site_to_compound{};
bool g_compounds_meta_loaded = false;
std::vector<cmv3::StoreSiteEntry> g_stores{};

// Pending menu actions (thread-safe queue drained in on_tick)
std::mutex g_action_mutex{};
std::vector<PendingAction> g_pending_actions{};

// Menu extension state
const cmv3::vise_menu_ext_v1* g_menu_ext = nullptr;
bool g_menu_attached = false;
bool g_menu_was_open = false;
double g_menu_retry_ms = 0.0;
double g_menu_refresh_ms = 0.0;

std::vector<cmv3::vise_menu_ext_handle_t> g_submenu_handles{};
std::vector<cmv3::vise_menu_ext_handle_t> g_item_handles{};

cmv3::vise_menu_ext_handle_t g_h_status_main = 0;
cmv3::vise_menu_ext_handle_t g_h_rebind = 0;
cmv3::vise_menu_ext_handle_t g_h_status_hideouts = 0;
cmv3::vise_menu_ext_handle_t g_h_status_stores = 0;
cmv3::vise_menu_ext_handle_t g_h_toggle_loot_main = 0;
cmv3::vise_menu_ext_handle_t g_h_toggle_loot_opt = 0;
cmv3::vise_menu_ext_handle_t g_h_toggle_gym_main = 0;
cmv3::vise_menu_ext_handle_t g_h_toggle_gym_opt = 0;
cmv3::vise_menu_ext_handle_t g_h_list_radius_main = 0;
cmv3::vise_menu_ext_handle_t g_h_list_radius_opt = 0;
cmv3::vise_menu_ext_handle_t g_h_info_image = 0;
cmv3::vise_menu_ext_handle_t g_h_info_p3 = 0;
cmv3::vise_menu_ext_handle_t g_h_info_p4 = 0;

MenuView g_menu_view = MenuView::Main;
cmv3::vise_menu_ext_handle_t g_h_nav_hideouts = 0;
cmv3::vise_menu_ext_handle_t g_h_nav_stores = 0;
cmv3::vise_menu_ext_handle_t g_h_nav_loot = 0;
cmv3::vise_menu_ext_handle_t g_h_nav_gym = 0;
cmv3::vise_menu_ext_handle_t g_h_reset_cooldowns = 0;
cmv3::vise_menu_ext_handle_t g_h_back = 0;
cmv3::vise_menu_ext_handle_t g_h_reset_all = 0;
cmv3::vise_menu_ext_handle_t g_h_clear_loot_now = 0;

std::array<cmv3::vise_menu_ext_handle_t, kHideoutMenuSlots> g_hideout_row_handles{};
std::array<cmv3::vise_menu_ext_handle_t, kStoreMenuSlots> g_store_row_handles{};
std::array<size_t, kHideoutMenuSlots> g_hideout_slot_ids{};
std::array<size_t, kStoreMenuSlots> g_store_slot_ids{};

// ----------------------------------------------------------------------------
// Logging & Formatting
// ----------------------------------------------------------------------------

void log_msg(vise_log_level_t level, const std::string& msg) {
    if (g_host) {
        g_host.log(level, "[CooldownMgrV3] " + msg);
    }
}

const char* known_place_name(uint32_t h) {
    switch (h) {
    case 0x21069D86u: return "247 - Emerald Springs";
    case 0xC04F4C4Eu: return "247 - Emerald Springs";
    case 0xAAC2BAFBu: return "Gas Station Meth Front";
    default: return nullptr;
    }
}

std::string place_label(uint32_t primary, uint32_t secondary, const char* kind, size_t index) {
    if (const char* n = known_place_name(primary)) return n;
    if (const char* n = known_place_name(secondary)) return n;
    const uint32_t id = primary != 0u ? primary : secondary;
    if (index > 0u) {
        std::string out = std::string(kind) + " #" + std::to_string(index) + " (0x";
        char hx[16]{};
        std::snprintf(hx, sizeof(hx), "%08X", id);
        out += hx;
        out += ")";
        return out;
    }
    std::string out = std::string(kind) + " (0x";
    char hx[16]{};
    std::snprintf(hx, sizeof(hx), "%08X", id);
    out += hx;
    out += ")";
    return out;
}

std::string hex32(uint32_t v) {
    char buf[16]{};
    std::snprintf(buf, sizeof(buf), "0x%08X", v);
    return std::string(buf);
}

std::string hex64(uint64_t v) {
    char buf[24]{};
    std::snprintf(buf, sizeof(buf), "0x%016llX", static_cast<unsigned long long>(v));
    return std::string(buf);
}

std::string fmt_dist(float d) {
    if (!std::isfinite(d)) return "?m";
    char buf[24]{};
    if (d < 1000.0f) {
        std::snprintf(buf, sizeof(buf), "%.0fm", d);
    } else {
        std::snprintf(buf, sizeof(buf), "%.2fkm", d / 1000.0f);
    }
    return std::string(buf);
}

void set_info_safe(cmv3::vise_menu_ext_handle_t h, const std::string& text) {
    if (h != 0 && cmv3::menu_ext_has_abi_1_2(g_menu_ext)) {
        std::string clipped = text.size() > 115u ? text.substr(0, 112u) + "..." : text;
        g_menu_ext->set_info_text(h, clipped.c_str());
    }
}

void rebuild_overlay_snapshot();

std::filesystem::path get_self_directory() {
    HMODULE self = nullptr;
    if (GetModuleHandleExA(
            GET_MODULE_HANDLE_EX_FLAG_FROM_ADDRESS | GET_MODULE_HANDLE_EX_FLAG_UNCHANGED_REFCOUNT,
            reinterpret_cast<LPCSTR>(&get_self_directory),
            &self) && self != nullptr) {
        char buf[MAX_PATH]{};
        if (GetModuleFileNameA(self, buf, sizeof(buf)) > 0) {
            return std::filesystem::path(buf).parent_path();
        }
    }
    return std::filesystem::current_path();
}

void save_overlay_ini() {
    if (g_ini_path.empty()) return;
    std::ofstream ofs(g_ini_path, std::ios::trunc);
    if (ofs) {
        cmv3::OverlayConfig cfg{ g_toggle_vk.load(std::memory_order_relaxed), g_ui_scale.load(std::memory_order_relaxed) };
        ofs << cmv3::format_overlay_ini(cfg);
    }
}

void load_or_create_overlay_ini() {
    g_ini_path = get_self_directory() / "cooldown_manager_v3.ini";
    std::ifstream ifs(g_ini_path);
    if (ifs) {
        std::string text((std::istreambuf_iterator<char>(ifs)), std::istreambuf_iterator<char>());
        const auto cfg = cmv3::parse_overlay_ini(text);
        g_toggle_vk.store(cfg.toggle_vk, std::memory_order_relaxed);
        g_ui_scale.store(cfg.ui_scale, std::memory_order_relaxed);
    } else {
        g_toggle_vk.store(cmv3::kDefaultToggleVk, std::memory_order_relaxed);
        save_overlay_ini();
    }
    log_msg(VISE_LOG_INFO, "Overlay hotkey=" + cmv3::vk_to_name(g_toggle_vk.load(std::memory_order_relaxed)) +
        " (ini: " + g_ini_path.string() + ")");
}

void set_status(const std::string& text) {
    g_last_status = text;
    set_info_safe(g_h_status_main, text);
    set_info_safe(g_h_status_hideouts, text);
    set_info_safe(g_h_status_stores, text);
    log_msg(VISE_LOG_INFO, text);
    rebuild_overlay_snapshot();
}

float current_loot_radius() noexcept {
    int32_t idx = g_opt_loot_radius_idx.load(std::memory_order_relaxed);
    if (idx < 0 || idx >= static_cast<int32_t>(kLootRadiusChoiceCount)) idx = 1;
    return kLootRadiusChoices[idx];
}

// ----------------------------------------------------------------------------
// Native wrappers
// ----------------------------------------------------------------------------

bool get_player_ped(vise::NativeHandle& out_ped) {
    if (!g_host || !g_host.has_natives()) return false;
    vise::NativeCall call;
    if (g_host.invoke_native(vise::natives::PLAYER::PLAYER_PED_ID, call) != VISE_OK) return false;
    out_ped = call.return_handle();
    return out_ped.valid();
}

bool get_player_pos(cmv3::Pos3& out_pos) {
    vise::NativeHandle ped{};
    if (!get_player_ped(ped)) return false;
    vise::NativeCall call;
    call.push_handle(ped);
    call.push_bool(true);
    if (g_host.invoke_native(vise::natives::ENTITY::GET_ENTITY_COORDS, call) != VISE_OK) return false;
    const vise::Vec3 v = call.return_vec3();
    out_pos = cmv3::Pos3{v.x, v.y, v.z};
    return cmv3::is_finite_pos(out_pos);
}

bool get_player_interior(int32_t& out_interior) {
    vise::NativeHandle ped{};
    if (!get_player_ped(ped)) return false;
    vise::NativeCall call;
    call.push_handle(ped);
    if (g_host.invoke_native(vise::natives::INTERIOR::GET_INTERIOR_FROM_ENTITY, call) != VISE_OK) return false;
    out_interior = call.return_i32();
    return true;
}

bool get_game_timer(int32_t& out_gt) {
    vise::NativeCall call;
    if (g_host.invoke_native(vise::natives::MISC::GET_GAME_TIMER, call) != VISE_OK) return false;
    out_gt = call.return_i32();
    return true;
}

bool get_base_year_sec(int32_t& out_sec) {
    vise::NativeCall call;
    if (g_host.invoke_native(vise::natives::CLOCK::_GET_SECONDS_SINCE_BASE_YEAR, call) != VISE_OK) return false;
    out_sec = call.return_i32();
    return true;
}

uint32_t find_nearest_robbery_site(const cmv3::Pos3& pos, float radius) {
    vise::NativeCall call;
    call.push_vec3(vise::Vec3{pos.x, pos.y, pos.z});
    call.push_f32(radius);
    call.push_bool(false);
    call.push_bool(false);
    if (g_host.invoke_native(vise::natives::SCRIPT::_GET_NEAREST_ROBBERY_SITE, call) != VISE_OK) return 0u;
    return call.return_u32();
}

uint32_t find_closest_location_of_type(const cmv3::Pos3& pos, float radius, uint32_t type_hash) {
    vise::NativeCall call;
    call.push_vec3(vise::Vec3{pos.x, pos.y, pos.z});
    call.push_f32(radius);
    call.push_u32(type_hash);
    if (g_host.invoke_native(vise::natives::MISC::_FIND_CLOSEST_LOCATION_OF_TYPE, call) != VISE_OK) return 0u;
    return call.return_u32();
}

bool get_named_robbery_site_info(uint32_t site_hash, cmv3::Pos3& out_pos, bool& out_has_pos, int32_t& out_state) {
    out_has_pos = false;
    out_state = -1;
    if (site_hash == 0u) return false;
    ScriptStructBuf sbuf{};
    vise::NativeCall call;
    call.push_u32(site_hash);
    call.push_u64(static_cast<uint64_t>(reinterpret_cast<uintptr_t>(sbuf.data)));
    if (g_host.invoke_native(vise::natives::SCRIPT::_GET_NAMED_ROBBERY_SITE_INFO, call) != VISE_OK) return false;
    if (!call.return_bool()) return false;

    std::memcpy(&out_state, sbuf.data + 0x1Cu, sizeof(int32_t));
    cmv3::Pos3 candidate{};
    std::memcpy(&candidate.x, sbuf.data + 0x08u, sizeof(float));
    std::memcpy(&candidate.y, sbuf.data + 0x0Cu, sizeof(float));
    std::memcpy(&candidate.z, sbuf.data + 0x10u, sizeof(float));
    if (cmv3::is_plausible_world_coord(candidate)) {
        out_pos = candidate;
        out_has_pos = true;
    }
    return true;
}

bool extract_plausible_pos_from_buf(const uint8_t* data, size_t len, cmv3::Pos3& out_pos) {
    constexpr size_t kOffsets[] = { 0x00u, 0x08u, 0x10u, 0x18u, 0x20u, 0x30u, 0x38u, 0x40u };
    for (size_t off : kOffsets) {
        if (off + 12u > len) continue;
        cmv3::Pos3 p{};
        std::memcpy(&p.x, data + off, sizeof(float));
        std::memcpy(&p.y, data + off + 4u, sizeof(float));
        std::memcpy(&p.z, data + off + 8u, sizeof(float));
        if (cmv3::is_plausible_world_coord(p)) {
            out_pos = p;
            return true;
        }
    }
    return false;
}

// ----------------------------------------------------------------------------
// Pillar 3 — Surgical Tabletop Container Loot Respawn
// ----------------------------------------------------------------------------

void init_persistence_pillar() {
    g_image = cmv3::WinMemory::find_game_image_info();
    const uint64_t remove_addr = g_image.base + cmv3::PersistenceRvas::kRemoveEntityFnRva;
    const bool size_ok = g_image.base >= 0x10000ull && g_image.size >= cmv3::PersistenceRvas::kMinImageSize;
    const bool exec_ok = size_ok && cmv3::WinMemory::is_executable_address(remove_addr);
    g_persistence_ready = size_ok && exec_ok;

    log_msg(VISE_LOG_INFO,
        "Image base=" + hex64(g_image.base) +
        " size=" + hex64(g_image.size) +
        (g_image.is_larp_dll ? " (larp-image)" : " (main-exe)") +
        " Pillar3=" + (g_persistence_ready ? "READY" : "DISABLED"));
}

cmv3::PersistenceClearResult run_tabletop_loot_clear(const cmv3::Pos3& center) {
    cmv3::PersistenceClearResult out{};
    if (!g_opt_respawn_loot.load(std::memory_order_relaxed)) {
        out.ok = true;
        return out;
    }
    if (!g_persistence_ready) {
        init_persistence_pillar();
    }
    if (!g_persistence_ready) {
        out.error = "Pillar 3 disabled (game image mismatch)";
        return out;
    }

    const uint64_t remove_fn_addr = g_image.base + cmv3::PersistenceRvas::kRemoveEntityFnRva;
    const float radius = current_loot_radius();
    out = cmv3::clear_persisted_entities_in_radius(
        g_mem,
        g_image.base,
        g_image.size,
        center,
        radius,
        [remove_fn_addr](uint64_t guid) -> bool {
            return cmv3::WinMemory::guarded_remove_persisted_entity(remove_fn_addr, guid);
        });

    if (out.ok) {
        log_msg(VISE_LOG_INFO,
            "Pillar3 loot clear r=" + fmt_dist(radius) +
            " matched=" + std::to_string(out.matched) +
            " removed=" + std::to_string(out.removed) +
            " failed=" + std::to_string(out.failed_calls));
    } else {
        log_msg(VISE_LOG_WARN, "Pillar3 skipped: " + out.error);
    }
    return out;
}

// ----------------------------------------------------------------------------
// Pillar 1 — Hideouts / Compounds (69 compounds)
// ----------------------------------------------------------------------------

std::vector<uint32_t> list_compound_hashes() {
    std::vector<uint32_t> out;
    if (!g_host || !g_host.has_natives()) return out;

    vise::NativeCall call;
    if (g_host.invoke_native(vise::natives::MISC::_GET_ALL_TERRITORY_DATA, call) != VISE_OK) return out;
    const uint64_t ptr = call.return_u64();
    if (ptr < 0x10000ull) return out;

    uint8_t hdr[kArrayDataOff]{};
    if (!g_mem.read_bytes(ptr, hdr, sizeof(hdr))) return out;

    uint32_t count = 0;
    uint32_t esz = 0;
    std::memcpy(&count, hdr + 0x08u, sizeof(uint32_t));
    std::memcpy(&esz, hdr + 0x10u, sizeof(uint32_t));
    if (esz == 0u) esz = 4u;
    if (esz < 4u || esz > 4096u || (esz % 4u) != 0u) return out;

    const uint32_t n = std::min(count, kMaxCompounds);
    if (n == 0u) return out;

    std::vector<uint8_t> raw(static_cast<size_t>(n) * esz);
    if (!g_mem.read_bytes(ptr + kArrayDataOff, raw.data(), raw.size())) return out;

    out.reserve(n);
    for (uint32_t i = 0; i < n; ++i) {
        uint32_t h = 0;
        std::memcpy(&h, raw.data() + static_cast<size_t>(i) * esz, sizeof(uint32_t));
        if (h != 0u) out.push_back(h);
    }
    return out;
}

void read_compound_state(cmv3::CompoundEntry& e, int32_t gt, int32_t base_sec) {
    e.bit10 = false;
    e.looted = false;
    e.rec = 0;
    e.rst = 0;
    e.on_cooldown = false;

    {
        vise::NativeCall call;
        call.push_u32(e.hash);
        call.push_i32(static_cast<int32_t>(kDisbandFlagBit));
        if (g_host.invoke_native(vise::natives::MISC::_IS_STATE_FLAG_OF_COMPOUND_SET, call) == VISE_OK) {
            e.bit10 = call.return_bool();
        }
    }
    {
        vise::NativeCall call;
        call.push_u32(e.hash);
        if (g_host.invoke_native(vise::natives::MISC::_GET_LOOTED_FLAGS_OF_COMPOUND, call) == VISE_OK) {
            e.looted = call.return_bool();
        }
    }
    {
        vise::NativeCall call;
        call.push_u32(e.hash);
        if (g_host.invoke_native(vise::natives::MISC::_GET_RECOVERY_TIME_OF_COMPOUND, call) == VISE_OK) {
            e.rec = call.return_i32();
        }
    }
    {
        vise::NativeCall call;
        call.push_u32(e.hash);
        if (g_host.invoke_native(vise::natives::MISC::_GET_RESET_TIME_OF_COMPOUND, call) == VISE_OK) {
            e.rst = call.return_i32();
        }
    }

    int32_t cd_rem = 0;
    {
        alignas(16) int32_t cd_buf[4]{};
        vise::NativeCall call;
        call.push_u32(e.hash);
        call.push_u64(static_cast<uint64_t>(reinterpret_cast<uintptr_t>(cd_buf)));
        if (g_host.invoke_native(vise::natives::MISC::_TRY_GET_COOLDOWN_EXPIRY_TIME, call) == VISE_OK &&
            call.return_bool()) {
            if (cd_buf[0] > gt) cd_rem = (cd_buf[0] - gt) / 1000;
        }
    }

    const bool rec_active = (e.rec > 0 && base_sec > 0 && e.rec > base_sec);
    const bool rst_active = (e.rst > 0 && base_sec > 0 && e.rst > base_sec);
    e.on_cooldown = e.bit10 || e.looted || cd_rem > 0 || rec_active || rst_active;
}

void ensure_compounds_loaded() {
    if (g_compounds_meta_loaded && !g_compounds.empty()) return;
    const auto hashes = list_compound_hashes();
    if (hashes.empty()) return;

    g_compounds.clear();
    g_site_to_compound.clear();
    g_compounds.reserve(hashes.size());

    NativeBuf256 meta_buf{};
    for (uint32_t ch : hashes) {
        cmv3::CompoundEntry entry{};
        entry.hash = ch;

        std::memset(meta_buf.data, 0, sizeof(meta_buf.data));
        vise::NativeCall call;
        call.push_u32(ch);
        call.push_u64(static_cast<uint64_t>(reinterpret_cast<uintptr_t>(meta_buf.data)));
        if (g_host.invoke_native(vise::natives::MISC::_GET_METADATA_OF_COMPOUND, call) == VISE_OK &&
            call.return_bool()) {
            uint32_t sh = 0;
            std::memcpy(&sh, meta_buf.data + kMetaSiteHashOff, sizeof(uint32_t));
            entry.site_hash = sh;
            if (sh != 0u) {
                g_site_to_compound[sh] = ch;
                int32_t st = -1;
                if (get_named_robbery_site_info(sh, entry.pos, entry.has_pos, st) && entry.has_pos) {
                    // Got exact site coordinates
                }
            }
            if (!entry.has_pos) {
                entry.has_pos = extract_plausible_pos_from_buf(meta_buf.data, sizeof(meta_buf.data), entry.pos);
            }
        }
        g_compounds.push_back(entry);
    }

    g_compounds_meta_loaded = true;
    log_msg(VISE_LOG_INFO, "Loaded " + std::to_string(g_compounds.size()) +
        " compounds (" + std::to_string(g_site_to_compound.size()) + " linked to robbery sites).");
}

// Exact 5-step Rockstar compound reset sequence (from Hideout Cooldown Reset v2.0.0)
bool reset_one_compound(uint32_t hash) {
    if (hash == 0u || !g_host || !g_host.has_natives()) return false;

    int32_t gt = 0;
    (void)get_game_timer(gt);

    // 1. Expire RT cooldown if active
    {
        alignas(16) int32_t cd_buf[4]{};
        vise::NativeCall q;
        q.push_u32(hash);
        q.push_u64(static_cast<uint64_t>(reinterpret_cast<uintptr_t>(cd_buf)));
        if (g_host.invoke_native(vise::natives::MISC::_TRY_GET_COOLDOWN_EXPIRY_TIME, q) == VISE_OK &&
            q.return_bool() && cd_buf[0] > gt) {
            vise::NativeCall s;
            s.push_u32(hash);
            s.push_i32(gt);
            (void)g_host.invoke_native(vise::natives::MISC::_SET_COOLDOWN_EXPIRY_TIME, s);
        }
    }

    // 2. Clear in-game recovery time
    {
        vise::NativeCall call;
        call.push_u32(hash);
        call.push_i32(0);
        (void)g_host.invoke_native(vise::natives::MISC::_SET_RECOVERY_TIME_OF_COMPOUND, call);
    }

    // 3. Clear scheduled reset time
    {
        vise::NativeCall call;
        call.push_u32(hash);
        call.push_i32(0);
        (void)g_host.invoke_native(vise::natives::MISC::_SET_SCHEDULED_RESET_TIME_OF_COMPOUND, call);
    }

    // 4. Clear looted flags
    {
        vise::NativeCall call;
        call.push_u32(hash);
        call.push_u32(0u);
        (void)g_host.invoke_native(vise::natives::MISC::_SET_LOOTED_FLAGS_OF_COMPOUND, call);
    }

    // 5. Clear disbanded state flag bit 10 with Rockstar reason hash 0x77E1632D
    {
        vise::NativeCall call;
        call.push_u32(hash);
        call.push_i32(static_cast<int32_t>(kDisbandFlagBit));
        call.push_bool(false);
        call.push_u32(kResetReasonHash);
        (void)g_host.invoke_native(vise::natives::MISC::_SET_STATE_FLAG_OF_COMPOUND, call);
    }

    return true;
}

// ----------------------------------------------------------------------------
// Pillar 2 — Stores / Banks / Jewelry (Content Locations + Robbery Sites)
// ----------------------------------------------------------------------------

void clear_content_location_flags(uint32_t loc) {
    if (loc == 0u) return;

    int32_t flags = 0;
    {
        vise::NativeCall call;
        call.push_u32(loc);
        if (g_host.invoke_native(vise::natives::MISC::_GET_STATE_FLAGS_OF_CONTENT_LOCATION, call) == VISE_OK) {
            flags = call.return_i32();
        }
    }

    if (flags != 0) {
        for (int32_t bit : kLockBits) {
            if ((flags & (1 << bit)) != 0) {
                vise::NativeCall call;
                call.push_u32(loc);
                call.push_i32(bit);
                (void)g_host.invoke_native(vise::natives::MISC::_CLEAR_STATE_FLAG_OF_CONTENT_LOCATION, call);
            }
        }
    }

    {
        vise::NativeCall call;
        call.push_u32(loc);
        call.push_bool(false);
        (void)g_host.invoke_native(vise::natives::MISC::_SET_UNAVAILABLE_CONTENT_LOCATION, call);
    }
    {
        vise::NativeCall call;
        call.push_u32(loc);
        (void)g_host.invoke_native(vise::natives::MISC::_REQUEST_UPDATE_CONTENT_LOCATION, call);
    }
}

struct StoreResetOutcome {
    bool refused_interior = false;
    bool did_anything = false;
};

// Proven in-game working 4-step sequence (verified twice at 247 - Emerald Springs)
StoreResetOutcome reset_store_and_site(uint32_t loc_hash, uint32_t site_hash) {
    StoreResetOutcome res{};
    if (loc_hash == 0u && site_hash == 0u) return res;

    // Mandatory interior safety guard
    int32_t interior = -1;
    if (!get_player_interior(interior) || interior != 0) {
        res.refused_interior = true;
        return res;
    }

    // Step 1: Clear Content Location lockdown bits + unavailable + request update
    if (loc_hash != 0u) {
        clear_content_location_flags(loc_hash);
    }
    if (site_hash != 0u && site_hash != loc_hash) {
        clear_content_location_flags(site_hash);
    }

    // Step 2: Clear forced events on both hashes
    if (loc_hash != 0u) {
        vise::NativeCall call;
        call.push_u32(loc_hash);
        (void)g_host.invoke_native(vise::natives::MISC::_CLEAR_FORCED_EVENT, call);
    }
    if (site_hash != 0u && site_hash != loc_hash) {
        vise::NativeCall call;
        call.push_u32(site_hash);
        (void)g_host.invoke_native(vise::natives::MISC::_CLEAR_FORCED_EVENT, call);
    }

    // Step 3 & 4: Robbery site state = 0 + _FORCE_RESET_ROBBERY_SITE(site, true, false, true)
    // NEVER pass 0 to _FORCE_RESET_ROBBERY_SITE!
    if (site_hash != 0u) {
        {
            vise::NativeCall call;
            call.push_u32(site_hash);
            call.push_i32(0);
            (void)g_host.invoke_native(vise::natives::SCRIPT::_SET_ROBBERY_SITE_STATE, call);
        }
        {
            vise::NativeCall call;
            call.push_u32(site_hash);
            call.push_bool(true);
            call.push_bool(false);
            call.push_bool(true);
            (void)g_host.invoke_native(vise::natives::SCRIPT::_FORCE_RESET_ROBBERY_SITE, call);
        }
    }

    res.did_anything = true;
    return res;
}

uint32_t detect_closest_content_location(const cmv3::Pos3& pos, float radius) {
    for (const auto& probe : kStoreTypes) {
        const uint32_t h = find_closest_location_of_type(pos, radius, probe.hash);
        if (h != 0u) return h;
    }
    return 0u;
}

// ----------------------------------------------------------------------------
// Dynamic Refresh & Sorting (Hideouts + Stores/Banks/Jewelry)
// ----------------------------------------------------------------------------

void set_row_visible(cmv3::vise_menu_ext_handle_t h, bool visible) {
    if (h != 0 && cmv3::menu_ext_has_abi_1_2(g_menu_ext)) {
        g_menu_ext->set_visible(h, visible ? 1 : 0);
    }
}

void apply_menu_view() {
    if (!cmv3::menu_ext_has_abi_1_2(g_menu_ext)) return;
    const bool main = g_menu_view == MenuView::Main;
    set_row_visible(g_h_nav_hideouts, main);
    set_row_visible(g_h_nav_stores, main);
    set_row_visible(g_h_nav_loot, main);
    set_row_visible(g_h_nav_gym, main);
    set_row_visible(g_h_reset_cooldowns, main);
    set_row_visible(g_h_rebind, main);
    set_row_visible(g_h_back, !main);
    set_row_visible(g_h_reset_all, g_menu_view == MenuView::Hideouts);
    for (size_t i = 0; i < kHideoutMenuSlots; ++i) {
        set_row_visible(g_hideout_row_handles[i], g_menu_view == MenuView::Hideouts && i < g_compounds.size());
    }
    for (size_t i = 0; i < kStoreMenuSlots; ++i) {
        set_row_visible(g_store_row_handles[i], g_menu_view == MenuView::Stores && i < g_stores.size());
    }
    set_row_visible(g_h_toggle_loot_opt, g_menu_view == MenuView::Loot);
    set_row_visible(g_h_list_radius_opt, g_menu_view == MenuView::Loot);
    set_row_visible(g_h_clear_loot_now, g_menu_view == MenuView::Loot);
    set_row_visible(g_h_info_p3, g_menu_view == MenuView::Loot);
    set_row_visible(g_h_toggle_gym_opt, g_menu_view == MenuView::Gym);
    set_row_visible(g_h_info_p4, g_menu_view == MenuView::Gym);
    set_row_visible(g_h_status_main, true);
}

void refresh_all_lists() {
    if (!g_host || !g_host.has_natives()) return;
    ensure_compounds_loaded();

    cmv3::Pos3 player_pos{};
    const bool has_pos = get_player_pos(player_pos);
    int32_t gt = 0;
    int32_t base_sec = 0;
    (void)get_game_timer(gt);
    (void)get_base_year_sec(base_sec);

    uint32_t nearest_site = 0u;
    uint32_t nearest_compound = 0u;
    uint32_t nearest_loc = 0u;

    if (has_pos) {
        nearest_site = find_nearest_robbery_site(player_pos, kHideoutRadiusM);
        if (nearest_site != 0u) {
            auto it = g_site_to_compound.find(nearest_site);
            if (it != g_site_to_compound.end()) {
                nearest_compound = it->second;
            }
        }
        nearest_loc = detect_closest_content_location(player_pos, kNearestRadiusM);
    }

    // Refresh compound states & sort by distance
    for (auto& c : g_compounds) {
        read_compound_state(c, gt, base_sec);
    }
    cmv3::update_and_sort_compounds(g_compounds, player_pos, has_pos, nearest_compound);

    // Build Stores / Banks / Jewelry list from:
    // (a) nearby Content Locations across verified type probes
    // (b) currently loaded Robbery Sites (_GET_LOADED_ROBBERY_SITE_COUNT / _INFO)
    // (c) compound-linked Robbery Sites with known coordinates
    g_stores.clear();
    std::unordered_set<uint32_t> seen_sites;
    std::unordered_set<uint32_t> seen_locs;

    if (has_pos) {
        const uint32_t close_site = find_nearest_robbery_site(player_pos, kNearestRadiusM);
        for (const auto& probe : kStoreTypes) {
            const uint32_t loc = find_closest_location_of_type(player_pos, kNearestRadiusM, probe.hash);
            if (loc != 0u && seen_locs.insert(loc).second) {
                cmv3::StoreSiteEntry e{};
                e.loc_hash = loc;
                e.site_hash = (loc == nearest_loc) ? close_site : 0u;
                e.tag = std::string("Loc:") + probe.name;
                e.pos = player_pos;
                e.has_pos = true;
                if (e.site_hash != 0u) {
                    cmv3::Pos3 sp{};
                    bool has_sp = false;
                    (void)get_named_robbery_site_info(e.site_hash, sp, has_sp, e.site_state);
                    if (has_sp) e.pos = sp;
                    seen_sites.insert(e.site_hash);
                }
                {
                    vise::NativeCall fc;
                    fc.push_u32(loc);
                    if (g_host.invoke_native(vise::natives::MISC::_GET_STATE_FLAGS_OF_CONTENT_LOCATION, fc) == VISE_OK) {
                        e.loc_flags = fc.return_i32();
                        e.has_loc_flags = true;
                    }
                    vise::NativeCall uc;
                    uc.push_u32(loc);
                    if (g_host.invoke_native(vise::natives::MISC::_IS_UNAVAILABLE_CONTENT_LOCATION, uc) == VISE_OK) {
                        e.unavailable = uc.return_bool();
                    }
                }
                g_stores.push_back(std::move(e));
            }
        }
    }

    // Loaded robbery sites
    {
        vise::NativeCall cnt_call;
        if (g_host.invoke_native(vise::natives::SCRIPT::_GET_LOADED_ROBBERY_SITE_COUNT, cnt_call) == VISE_OK) {
            const int32_t cnt = std::min(cnt_call.return_i32(), 64);
            for (int32_t i = 0; i < cnt; ++i) {
                ScriptStructBuf sbuf{};
                vise::NativeCall ic;
                ic.push_i32(i);
                ic.push_u64(static_cast<uint64_t>(reinterpret_cast<uintptr_t>(sbuf.data)));
                if (g_host.invoke_native(vise::natives::SCRIPT::_GET_LOADED_ROBBERY_SITE_INFO, ic) == VISE_OK &&
                    ic.return_bool()) {
                    uint32_t sh = 0;
                    int32_t st = -1;
                    std::memcpy(&sh, sbuf.data + 0x18u, sizeof(uint32_t));
                    std::memcpy(&st, sbuf.data + 0x1Cu, sizeof(int32_t));
                    if (sh != 0u && seen_sites.insert(sh).second) {
                        cmv3::StoreSiteEntry e{};
                        e.site_hash = sh;
                        e.site_state = st;
                        e.tag = g_site_to_compound.count(sh) ? "LoadedSite+Hideout" : "LoadedSite";
                        cmv3::Pos3 sp{};
                        std::memcpy(&sp.x, sbuf.data + 0x08u, sizeof(float));
                        std::memcpy(&sp.y, sbuf.data + 0x0Cu, sizeof(float));
                        std::memcpy(&sp.z, sbuf.data + 0x10u, sizeof(float));
                        if (cmv3::is_plausible_world_coord(sp)) {
                            e.pos = sp;
                            e.has_pos = true;
                        }
                        g_stores.push_back(std::move(e));
                    }
                }
            }
        }
    }

    // Compound-linked robbery sites (so the Stores/Sites list is always populated and distance-sorted)
    for (const auto& c : g_compounds) {
        if (c.site_hash != 0u && seen_sites.insert(c.site_hash).second) {
            cmv3::StoreSiteEntry e{};
            e.site_hash = c.site_hash;
            e.tag = "Site(Hideout)";
            e.pos = c.pos;
            e.has_pos = c.has_pos;
            g_stores.push_back(std::move(e));
        }
    }

    cmv3::update_and_sort_stores(g_stores, player_pos, has_pos, nearest_loc, nearest_site);

    // Update menu rows if ABI 1.2 available
    if (cmv3::menu_ext_has_abi_1_2(g_menu_ext)) {
        for (size_t i = 0; i < kHideoutMenuSlots; ++i) {
            if (g_hideout_row_handles[i] == 0) continue;
            if (i < g_compounds.size()) {
                const auto& c = g_compounds[i];
                std::string label = place_label(c.hash, c.site_hash, "Hideout", i + 1) +
                    " (" + fmt_dist(c.dist_m) + ")";
                if (c.is_nearest) label += " [NEAR]";
                if (c.bit10) label += " [DISBANDED]";
                else if (c.on_cooldown) label += " [CD]";

                std::string desc = "Compound " + hex32(c.hash);
                if (c.site_hash != 0u) desc += " | Site " + hex32(c.site_hash);
                desc += " | bit10=" + std::string(c.bit10 ? "1" : "0") +
                        " looted=" + std::string(c.looted ? "1" : "0") +
                        ". Press to reset + loot.";

                g_menu_ext->set_label(g_hideout_row_handles[i], label.c_str());
                g_menu_ext->set_description(g_hideout_row_handles[i], desc.c_str());
            }
        }

        for (size_t i = 0; i < kStoreMenuSlots; ++i) {
            if (g_store_row_handles[i] == 0) continue;
            if (i < g_stores.size()) {
                const auto& s = g_stores[i];
                std::string label = place_label(s.loc_hash, s.site_hash, "Store", i + 1) +
                    " (" + fmt_dist(s.dist_m) + ")";
                if (s.is_nearest) label += " *";

                std::string desc = "Loc=" + (s.loc_hash ? hex32(s.loc_hash) : "none") +
                    " Site=" + (s.site_hash ? hex32(s.site_hash) : "none") +
                    " state=" + std::to_string(s.site_state) +
                    " unavail=" + std::string(s.unavailable ? "1" : "0") +
                    ". Step outside interior before pressing.";

                g_menu_ext->set_label(g_store_row_handles[i], label.c_str());
                g_menu_ext->set_description(g_store_row_handles[i], desc.c_str());
            }
        }

        // Update diagnostics info rows
        set_info_safe(g_h_info_image, hex64(g_image.base) + (g_image.is_larp_dll ? " (larp)" : " (exe)"));
        set_info_safe(g_h_info_p3, g_persistence_ready ? "READY (1.0.2.1)" : "DISABLED");
        const bool gym_on = g_opt_no_gym_cooldown.load(std::memory_order_relaxed);
        set_info_safe(g_h_info_p4, gym_on ? "READY (ON)" : "OFF");
        apply_menu_view();
    }
    rebuild_overlay_snapshot();
}

// ----------------------------------------------------------------------------
// Action Executors (always called on main script thread inside on_tick)
// ----------------------------------------------------------------------------

void exec_reset_nearest() {
    refresh_all_lists();
    cmv3::Pos3 pos{};
    const bool has_pos = get_player_pos(pos);
    if (!has_pos) {
        set_status("Player position unavailable.");
        return;
    }

    int32_t interior = -1;
    const bool inside_interior = (!get_player_interior(interior) || interior != 0);

    const uint32_t near_site = find_nearest_robbery_site(pos, kNearestRadiusM);
    const uint32_t near_loc = detect_closest_content_location(pos, kNearestRadiusM);
    uint32_t near_comp = 0u;
    if (near_site != 0u) {
        auto it = g_site_to_compound.find(near_site);
        if (it != g_site_to_compound.end()) near_comp = it->second;
    }
    if (near_comp == 0u && !g_compounds.empty() &&
        std::isfinite(g_compounds[0].dist_m) && g_compounds[0].dist_m <= kHideoutRadiusM) {
        near_comp = g_compounds[0].hash;
    }

    std::string summary;
    if (near_comp != 0u) {
        reset_one_compound(near_comp);
        summary += place_label(near_comp, 0u, "Hideout", 0);
    }

    if (near_loc != 0u || near_site != 0u) {
        if (inside_interior) {
            if (!summary.empty()) summary += " | ";
            summary += "Store skipped (step outside interior!)";
        } else {
            const auto sr = reset_store_and_site(near_loc, near_site);
            if (sr.did_anything) {
                if (!summary.empty()) summary += " + ";
                summary += place_label(near_loc, near_site, "Store", 0);
            }
        }
    }

    const auto lr = run_tabletop_loot_clear(pos);
    if (g_opt_respawn_loot.load(std::memory_order_relaxed)) {
        if (!summary.empty()) summary += " | ";
        if (lr.ok) {
            summary += std::to_string(lr.removed) + " loot";
        } else {
            summary += "loot: " + lr.error;
        }
    }

    if (summary.empty()) {
        set_status("Nothing within " + fmt_dist(kNearestRadiusM) + " to reset.");
    } else {
        set_status("Reset OK: " + summary);
    }
    refresh_all_lists();
}

void exec_reset_all_hideouts() {
    ensure_compounds_loaded();
    if (g_compounds.empty()) {
        set_status("No hideouts loaded.");
        return;
    }
    uint32_t count = 0;
    for (const auto& c : g_compounds) {
        if (reset_one_compound(c.hash)) ++count;
    }
    set_status("Reset All Hideouts OK (" + std::to_string(count) + " compounds).");
    refresh_all_lists();
}

void exec_reset_hideout_slot(size_t slot) {
    if (slot >= g_compounds.size()) return;
    const auto c = g_compounds[slot];

    reset_one_compound(c.hash);
    std::string summary = place_label(c.hash, c.site_hash, "Hideout", 0) + " (" + fmt_dist(c.dist_m) + ")";

    if (c.site_hash != 0u) {
        const auto sr = reset_store_and_site(0u, c.site_hash);
        if (sr.refused_interior) {
            summary += " | site skipped (outside interior only)";
        } else if (sr.did_anything) {
            summary += " + " + place_label(c.site_hash, 0u, "Store", 0);
        }
    }

    cmv3::Pos3 loot_center{};
    bool have_center = false;
    if (c.has_pos) {
        loot_center = c.pos;
        have_center = true;
    } else {
        have_center = get_player_pos(loot_center);
    }

    if (have_center && g_opt_respawn_loot.load(std::memory_order_relaxed)) {
        const auto lr = run_tabletop_loot_clear(loot_center);
        if (lr.ok) {
            summary += " (" + std::to_string(lr.removed) + " loot)";
        }
    }

    set_status("Reset OK: " + summary);
    refresh_all_lists();
}

void exec_reset_store_slot(size_t slot) {
    if (slot >= g_stores.size()) return;
    const auto s = g_stores[slot];

    const auto sr = reset_store_and_site(s.loc_hash, s.site_hash);
    if (sr.refused_interior) {
        set_status("Step outside interior first!");
        return;
    }

    std::string summary = place_label(s.loc_hash, s.site_hash, "Store", 0) +
        " (" + fmt_dist(s.dist_m) + ")";

    cmv3::Pos3 loot_center{};
    bool have_center = false;
    if (s.has_pos) {
        loot_center = s.pos;
        have_center = true;
    } else {
        have_center = get_player_pos(loot_center);
    }

    if (have_center && g_opt_respawn_loot.load(std::memory_order_relaxed)) {
        const auto lr = run_tabletop_loot_clear(loot_center);
        if (lr.ok) {
            summary += " (" + std::to_string(lr.removed) + " loot)";
        }
    }

    set_status("Reset OK: " + summary);
    refresh_all_lists();
}

void exec_clear_loot_here() {
    int32_t interior = -1;
    if (!get_player_interior(interior) || interior != 0) {
        set_status("Step outside interior first!");
        return;
    }
    cmv3::Pos3 pos{};
    if (!get_player_pos(pos)) {
        set_status("Player position unavailable.");
        return;
    }
    if (!g_opt_respawn_loot.load(std::memory_order_relaxed)) {
        set_status("Enable 'Respawn Tabletop Loot' first.");
        return;
    }
    const auto lr = run_tabletop_loot_clear(pos);
    if (lr.ok) {
        set_status("Loot clear OK (" + std::to_string(lr.removed) + " loot props cleared in " +
            fmt_dist(current_loot_radius()) + ")");
    } else {
        set_status("Loot clear skipped: " + lr.error);
    }
}

void enqueue_action(ActionKind kind, size_t slot = 0) {
    std::lock_guard<std::mutex> lock(g_action_mutex);
    g_pending_actions.push_back(PendingAction{kind, slot});
}

// ----------------------------------------------------------------------------
// Pillar 4 — Gym / Stamina Cooldown (Scarlett VM)
// ----------------------------------------------------------------------------

void run_gym_pass() {
    if (!g_opt_no_gym_cooldown.load(std::memory_order_relaxed)) return;

    if (g_gym_controllers.empty()) {
        if (g_gym_rediscover_cooldown_ms > 0.0) return;
        if (!cmv3::discover_scarlett_fitness(g_mem, g_gym_heap, g_gym_controllers)) {
            g_gym_rediscover_cooldown_ms = 5000.0;
            return;
        }
        log_msg(VISE_LOG_INFO,
            "Pillar4 Gym hook active: " + std::to_string(g_gym_controllers.size()) +
            " FitnessActivityController(s) (" +
            (g_gym_heap.via_fast_path ? "fast-path" : "scan") + ").");
    }

    bool any_invalid = false;
    for (const auto& ctrl : g_gym_controllers) {
        const auto res = ngc::clear_controller_cooldowns(g_mem, g_gym_heap.base, g_gym_heap.size, ctrl, g_gym_cfg);
        if (!res.valid) {
            any_invalid = true;
        } else if (res.any_change()) {
            log_msg(VISE_LOG_INFO, "Pillar4 cleared gym cooldowns (timers=" + std::to_string(res.timers_removed) +
                ", muscleHist=" + std::to_string(res.muscle_hist_aged) +
                ", cardioHist=" + std::to_string(res.cardio_hist_aged) + ").");
        }
    }

    if (any_invalid) {
        g_gym_controllers.clear();
        g_gym_heap = cmv3::HeapRegion{};
        g_gym_rediscover_cooldown_ms = 2000.0;
    }
}

// ----------------------------------------------------------------------------
// VISE 1.0.0 Menu Extension Callbacks & Registration
// ----------------------------------------------------------------------------

void VISE_CALL cb_reset_nearest(void*) { enqueue_action(ActionKind::ResetNearest); }
void VISE_CALL cb_reset_all_hideouts(void*) { enqueue_action(ActionKind::ResetAllHideouts); }
void VISE_CALL cb_clear_loot_here(void*) { enqueue_action(ActionKind::ClearLootHere); }
void VISE_CALL cb_show_main(void*) { enqueue_action(ActionKind::ShowMain); }
void VISE_CALL cb_show_hideouts(void*) { enqueue_action(ActionKind::ShowHideouts); }
void VISE_CALL cb_show_stores(void*) { enqueue_action(ActionKind::ShowStores); }
void VISE_CALL cb_show_loot(void*) { enqueue_action(ActionKind::ShowLoot); }
void VISE_CALL cb_show_gym(void*) { enqueue_action(ActionKind::ShowGym); }
void VISE_CALL cb_start_rebind(void*) { enqueue_action(ActionKind::StartRebind); }

void VISE_CALL cb_reset_hideout_slot(void* user) {
    if (!user) return;
    enqueue_action(ActionKind::ResetHideoutSlot, *static_cast<const size_t*>(user));
}

void VISE_CALL cb_reset_store_slot(void* user) {
    if (!user) return;
    enqueue_action(ActionKind::ResetStoreSlot, *static_cast<const size_t*>(user));
}

void VISE_CALL cb_toggle_loot(void*, int32_t enabled) {
    const bool val = (enabled != 0);
    g_opt_respawn_loot.store(val, std::memory_order_relaxed);
    if (g_menu_ext && g_menu_ext->set_toggle_state) {
        if (g_h_toggle_loot_main != 0) g_menu_ext->set_toggle_state(g_h_toggle_loot_main, val ? 1 : 0);
        if (g_h_toggle_loot_opt != 0) g_menu_ext->set_toggle_state(g_h_toggle_loot_opt, val ? 1 : 0);
    }
    log_msg(VISE_LOG_INFO, std::string("Option Respawn Tabletop Loot = ") + (val ? "ON" : "OFF"));
}

void VISE_CALL cb_toggle_gym(void*, int32_t enabled) {
    const bool val = (enabled != 0);
    g_opt_no_gym_cooldown.store(val, std::memory_order_relaxed);
    if (g_menu_ext && g_menu_ext->set_toggle_state) {
        if (g_h_toggle_gym_main != 0) g_menu_ext->set_toggle_state(g_h_toggle_gym_main, val ? 1 : 0);
        if (g_h_toggle_gym_opt != 0) g_menu_ext->set_toggle_state(g_h_toggle_gym_opt, val ? 1 : 0);
    }
    log_msg(VISE_LOG_INFO, std::string("Option No Gym Cooldown = ") + (val ? "ON" : "OFF"));
    set_info_safe(g_h_info_p4, val ? "READY (ON)" : "OFF");
}

void VISE_CALL cb_loot_radius_list(void*, int32_t index) {
    if (index < 0 || index >= static_cast<int32_t>(kLootRadiusChoiceCount)) index = 1;
    g_opt_loot_radius_idx.store(index, std::memory_order_relaxed);
    if (cmv3::menu_ext_has_abi_1_2(g_menu_ext)) {
        if (g_h_list_radius_main != 0) g_menu_ext->set_list_index(g_h_list_radius_main, index);
        if (g_h_list_radius_opt != 0) g_menu_ext->set_list_index(g_h_list_radius_opt, index);
    }
    log_msg(VISE_LOG_INFO, std::string("Option Loot Clear Radius = ") + kLootRadiusLabels[index]);
}

void try_attach_menu() {
    if (g_menu_attached) return;

    HMODULE menu_mod = GetModuleHandleW(L"vise-menu.asi");
    if (!menu_mod) return;

    const FARPROC raw_proc = GetProcAddress(menu_mod, "vise_menu_get_ext_v1");
    if (!raw_proc) return;
    cmv3::vise_menu_get_ext_v1_fn getter = nullptr;
    std::memcpy(&getter, &raw_proc, sizeof(getter));
    if (!getter) return;

    const cmv3::vise_menu_ext_v1* ext = getter();
    if (!cmv3::menu_ext_compatible(ext)) return;

    g_menu_ext = ext;
    const bool has_1_2 = cmv3::menu_ext_has_abi_1_2(ext);

    auto reg_sub = [&](const char* id, const char* title, const char* desc) -> bool {
        cmv3::vise_menu_ext_handle_t h = 0;
        if (ext->register_submenu(id, title, desc, &h) != VISE_OK) return false;
        g_submenu_handles.push_back(h);
        return true;
    };
    auto reg_act = [&](const char* page, const char* label, const char* desc,
                       cmv3::vise_menu_action_fn fn, void* user = nullptr) -> cmv3::vise_menu_ext_handle_t {
        cmv3::vise_menu_ext_handle_t h = 0;
        if (ext->register_action(page, label, desc, fn, user, &h) == VISE_OK) {
            g_item_handles.push_back(h);
            return h;
        }
        return 0;
    };
    auto reg_tog = [&](const char* page, const char* label, const char* desc,
                       bool init, cmv3::vise_menu_toggle_fn fn) -> cmv3::vise_menu_ext_handle_t {
        cmv3::vise_menu_ext_handle_t h = 0;
        if (ext->register_toggle(page, label, desc, init ? 1 : 0, fn, nullptr, &h) == VISE_OK) {
            g_item_handles.push_back(h);
            return h;
        }
        return 0;
    };
    auto reg_info = [&](const char* page, const char* label, const char* val) -> cmv3::vise_menu_ext_handle_t {
        if (!has_1_2) return 0;
        cmv3::vise_menu_ext_handle_t h = 0;
        if (ext->register_info(page, label, val, &h) == VISE_OK) {
            g_item_handles.push_back(h);
            return h;
        }
        return 0;
    };
    auto reg_list = [&](const char* page, const char* label, const char* desc,
                        const char* const* opts, uint32_t cnt, int32_t init,
                        cmv3::vise_menu_int_fn fn) -> cmv3::vise_menu_ext_handle_t {
        if (!has_1_2) return 0;
        cmv3::vise_menu_ext_handle_t h = 0;
        if (ext->register_list(page, label, desc, opts, cnt, init, fn, nullptr, &h) == VISE_OK) {
            g_item_handles.push_back(h);
            return h;
        }
        return 0;
    };

    // One page: VISE extension submenus are siblings under Extensions, not nestable.
    // Hideouts / Stores / Loot / Gym switch the visible rows of this single page.
    if (!reg_sub("cmv3_main", "Cooldown Manager v3.0",
                 "Hideouts, Stores, Loot, Gym, Reset Cooldowns.")) {
        return;
    }
    g_menu_view = MenuView::Main;
    g_h_nav_hideouts = reg_act("cmv3_main", "Hideouts",
            "Open the hideout list, sorted by distance in meters.",
            cb_show_hideouts);
    g_h_nav_stores = reg_act("cmv3_main", "Stores",
            "Open nearby stores, banks and jewelry, sorted by distance in meters.",
            cb_show_stores);
    g_h_nav_loot = reg_act("cmv3_main", "Loot",
            "Tabletop loot respawn options.",
            cb_show_loot);
    g_h_nav_gym = reg_act("cmv3_main", "Gym",
            "No Gym Cooldown option.",
            cb_show_gym);
    g_h_reset_cooldowns = reg_act("cmv3_main", "Reset Cooldowns",
            "One-press: nearest hideout + nearest store/site (outside interior) + tabletop loot.",
            cb_reset_nearest);

    g_h_back = reg_act("cmv3_main", "< Back",
            "Return to Cooldown Manager v3.0.",
            cb_show_main);
    g_h_reset_all = reg_act("cmv3_main", "Reset All Hideouts",
            "Resets all 69 gang hideouts / compounds immediately.",
            cb_reset_all_hideouts);

    for (size_t n = 0; n < kHideoutMenuSlots; ++n) {
        g_hideout_slot_ids[n] = n;
        std::string lbl = "Hideout #" + std::to_string(n + 1);
        g_hideout_row_handles[n] = reg_act("cmv3_main", lbl.c_str(),
                                           "Reset this hideout + linked site + tabletop loot.",
                                           cb_reset_hideout_slot, &g_hideout_slot_ids[n]);
    }
    for (size_t n = 0; n < kStoreMenuSlots; ++n) {
        g_store_slot_ids[n] = n;
        std::string lbl = "Store #" + std::to_string(n + 1);
        g_store_row_handles[n] = reg_act("cmv3_main", lbl.c_str(),
                                         "Unlock store/site + clear tabletop loot (outside interior only).",
                                         cb_reset_store_slot, &g_store_slot_ids[n]);
    }

    g_h_toggle_loot_opt = reg_tog("cmv3_main", "Respawn Tabletop Loot",
                                  "Surgical CEntityPersistence clear around reset target.",
                                  true, cb_toggle_loot);
    g_h_list_radius_opt = reg_list("cmv3_main", "Loot Clear Radius",
                                   "3D radius around hideout/store center for tabletop loot respawn.",
                                   kLootRadiusLabels, kLootRadiusChoiceCount, 1, cb_loot_radius_list);
    g_h_clear_loot_now = reg_act("cmv3_main", "Clear Tabletop Loot Now",
            "Runs surgical loot clear around your current position (outside interior only).",
            cb_clear_loot_here);
    g_h_info_p3 = reg_info("cmv3_main", "Status", g_persistence_ready ? "READY (1.0.2.1)" : "DISABLED");

    g_h_toggle_gym_opt = reg_tog("cmv3_main", "No Gym Cooldown",
                                 "Automatically clears gym / stamina cooldowns in Scarlett VM.",
                                 false, cb_toggle_gym);
    g_h_info_p4 = reg_info("cmv3_main", "Status", "OFF");

    g_h_rebind = reg_act("cmv3_main", "Rebind Overlay Key",
            "Opens the overlay and waits for the new toggle key. Esc cancels. Also editable in plugins\\cooldown_manager_v3.ini.",
            cb_start_rebind);
    g_h_status_main = reg_info("cmv3_main", "Status", "Ready");
    apply_menu_view();

    g_menu_attached = true;
    log_msg(VISE_LOG_INFO, "Attached to vise-menu.asi (ABI " +
        std::to_string(ext->abi_major) + "." + std::to_string(ext->abi_minor) + ").");
}

void detach_menu() {
    if (!g_menu_attached || !g_menu_ext) return;
    for (auto h : g_item_handles) {
        if (h != 0) (void)g_menu_ext->unregister_item(h);
    }
    for (auto h : g_submenu_handles) {
        if (h != 0) (void)g_menu_ext->unregister_submenu(h);
    }
    g_item_handles.clear();
    g_submenu_handles.clear();
    g_menu_attached = false;
    g_menu_ext = nullptr;
}


// ----------------------------------------------------------------------------
// Standalone Vice City DX12 Overlay (VISE 1.0.1 register_hud + register_key)
// ----------------------------------------------------------------------------

void rebuild_overlay_snapshot() {
    OverlaySnapshot snap{};
    snap.open = g_overlay_open.load(std::memory_order_relaxed);
    snap.waiting_rebind = g_waiting_rebind.load(std::memory_order_relaxed);
    snap.view = g_ov_view;
    snap.toggle_key_name = cmv3::vk_to_name(g_toggle_vk.load(std::memory_order_relaxed));
    snap.status_text = g_last_status;

    const bool loot_on = g_opt_respawn_loot.load(std::memory_order_relaxed);
    const bool gym_on = g_opt_no_gym_cooldown.load(std::memory_order_relaxed);
    int32_t ridx = g_opt_loot_radius_idx.load(std::memory_order_relaxed);
    if (ridx < 0 || ridx >= static_cast<int32_t>(kLootRadiusChoiceCount)) ridx = 1;

    switch (g_ov_view) {
    case MenuView::Main:
        snap.title = "COOLDOWN MANAGER";
        snap.header_right = "v3.0";
        snap.rows.push_back({ "HIDEOUTS", "READY >", true, false, false });
        snap.rows.push_back({ "STORES",   "READY >", true, false, false });
        snap.rows.push_back({ "LOOT", (loot_on && g_persistence_ready) ? "READY >" : "OFF >",
                              loot_on && g_persistence_ready, false, false });
        snap.rows.push_back({ "GYM",  gym_on ? "READY >" : "OFF >", gym_on, false, false });
        snap.rows.push_back({ "RESET COOLDOWNS", "", false, true, false });
        break;

    case MenuView::Hideouts:
        snap.title = "< HIDEOUTS";
        snap.rows.push_back({ "RESET ALL HIDEOUTS", std::to_string(g_compounds.size()), true, true, false });
        for (size_t i = 0; i < g_compounds.size() && i < kHideoutMenuSlots; ++i) {
            const auto& c = g_compounds[i];
            std::string left = place_label(c.hash, c.site_hash, "Hideout", i + 1);
            if (c.bit10) left += " [DISB]";
            else if (c.on_cooldown) left += " [CD]";
            snap.rows.push_back({ std::move(left), fmt_dist(c.dist_m), c.is_nearest, false, false });
        }
        snap.header_right = std::to_string(g_ov_selected + 1u) + " / " + std::to_string(snap.rows.size());
        break;

    case MenuView::Stores:
        snap.title = "< STORES";
        if (g_stores.empty()) {
            snap.rows.push_back({ "No nearby stores/sites", "-", false, false, true });
        } else {
            for (size_t i = 0; i < g_stores.size() && i < kStoreMenuSlots; ++i) {
                const auto& st = g_stores[i];
                std::string left = place_label(st.loc_hash, st.site_hash, "Store", i + 1);
                snap.rows.push_back({ std::move(left), fmt_dist(st.dist_m), st.is_nearest, false, false });
            }
        }
        snap.header_right = std::to_string(g_ov_selected + 1u) + " / " + std::to_string(snap.rows.size());
        break;

    case MenuView::Loot:
        snap.title = "< LOOT";
        snap.header_right = "PILLAR 3";
        snap.rows.push_back({ "Respawn Tabletop Loot", loot_on ? "ON" : "OFF", loot_on, false, false });
        snap.rows.push_back({ "Loot Clear Radius", std::string("< ") + kLootRadiusLabels[ridx] + " >", true, false, false });
        snap.rows.push_back({ "Clear Tabletop Loot Now", "RUN", true, true, false });
        snap.rows.push_back({ "Status", g_persistence_ready ? "READY (1.0.2.1)" : "DISABLED", g_persistence_ready, false, true });
        break;

    case MenuView::Gym:
        snap.title = "< GYM";
        snap.header_right = "PILLAR 4";
        snap.rows.push_back({ "No Gym Cooldown", gym_on ? "ON" : "OFF", gym_on, false, false });
        snap.rows.push_back({ "Status", gym_on ? "READY (ON)" : "OFF", gym_on, false, true });
        break;
    }

    if (snap.rows.empty()) {
        g_ov_selected = 0;
    } else if (g_ov_selected >= snap.rows.size()) {
        g_ov_selected = snap.rows.size() - 1u;
    }
    snap.selected = g_ov_selected;
    if (g_ov_view == MenuView::Hideouts || g_ov_view == MenuView::Stores) {
        snap.header_right = std::to_string(snap.selected + 1u) + " / " + std::to_string(snap.rows.size());
    }

    std::lock_guard<std::mutex> lock(g_overlay_mutex);
    g_overlay_snap = std::move(snap);
}

void draw_text_smart(const vise_draw_api_v1* draw, float x, float y, const std::string& text,
                     float size_px, int32_t weight, float r, float g, float b, float a, int32_t align) {
    const vise_str_view_t sv{ text.data(), text.size() };
    const bool has_px = draw->size >= offsetof(vise_draw_api_v1, measure_text_px) + sizeof(void*) &&
                        draw->draw_text_px != nullptr;
    if (has_px) {
        draw->draw_text_px(draw->ctx, x, y, sv, size_px, weight, r, g, b, a, align);
    } else if (draw->draw_text != nullptr) {
        draw->draw_text(draw->ctx, x, y, sv, size_px / 15.0f, r, g, b, a, align);
    }
}

void draw_grad_smart(const vise_draw_api_v1* draw, float x, float y, float w, float h,
                     float r0, float g0, float b0, float a0,
                     float r1, float g1, float b1, float a1, int32_t dir, float fallback_round = 0.0f) {
    const bool has_grad = draw->size >= offsetof(vise_draw_api_v1, draw_rect_gradient) + sizeof(void*) &&
                          draw->draw_rect_gradient != nullptr;
    if (has_grad) {
        draw->draw_rect_gradient(draw->ctx, x, y, w, h, r0, g0, b0, a0, r1, g1, b1, a1, dir);
    } else if (draw->draw_rect != nullptr) {
        draw->draw_rect(draw->ctx, x, y, w, h, r0, g0, b0, a0, fallback_round);
    }
}

// Overlay render callback — NEVER call game natives here!
void VISE_CALL on_hud(void*, const vise_draw_api_v1* draw) {
    if (!draw || !draw->draw_rect || !draw->draw_rect_outline || !draw->draw_line) return;

    OverlaySnapshot snap;
    {
        std::lock_guard<std::mutex> lock(g_overlay_mutex);
        if (!g_overlay_snap.open) return;
        snap = g_overlay_snap;
    }

    const float vp_w = (draw->viewport_width > 300.0f) ? draw->viewport_width : 1920.0f;
    const float vp_h = (draw->viewport_height > 200.0f) ? draw->viewport_height : 1080.0f;

    const float res_scale = std::clamp(vp_h / 1080.0f, 0.85f, 2.5f);
    const float ui_scale = cmv3::clamp_ui_scale(g_ui_scale.load(std::memory_order_relaxed));
    const float s = res_scale * ui_scale;

    const float panel_w = std::min(460.0f * s, vp_w * 0.42f);
    const float pad_x = 22.0f * s;
    const float header_h = 52.0f * s;
    const float row_h = 44.0f * s;
    const float cta_h = 48.0f * s;
    const float row_gap = 5.0f * s;
    const float status_h = 52.0f * s;
    const float footer_h = 36.0f * s;
    const float border = 2.0f * s;
    const float title_px = 20.0f * s;
    const float version_px = 16.0f * s;
    const float label_px = 17.0f * s;
    const float badge_px = 15.0f * s;
    const float small_px = 13.5f * s;

    auto row_height_of = [&](const OverlayRow& row) -> float {
        return row.primary_action ? cta_h : row_h;
    };
    auto panel_height_for = [&](size_t visible) -> float {
        const size_t n = visible == 0u ? 1u : visible;
        float rows = 8.0f * s;
        const auto probe = cmv3::compute_scroll_window(snap.rows.size(), snap.selected, n);
        if (probe.end <= probe.start) {
            rows += row_h;
        } else {
            for (size_t i = probe.start; i < probe.end; ++i) {
                rows += row_height_of(snap.rows[i]) + row_gap;
            }
        }
        return header_h + rows + status_h + footer_h + 10.0f * s;
    };

    size_t max_visible = 10u;
    const float max_panel_h = vp_h * 0.85f;
    while (max_visible > 5u && panel_height_for(max_visible) > max_panel_h) {
        --max_visible;
    }
    const auto win = cmv3::compute_scroll_window(snap.rows.size(), snap.selected, max_visible);
    float rows_h = 8.0f * s;
    if (win.end <= win.start) {
        rows_h += row_h;
    } else {
        for (size_t i = win.start; i < win.end; ++i) {
            rows_h += row_height_of(snap.rows[i]) + row_gap;
        }
    }
    const float panel_h = header_h + rows_h + status_h + footer_h + 10.0f * s;

    const float margin = 36.0f * s;
    const float px = std::max(12.0f, vp_w - panel_w - margin);
    const float py = std::clamp((vp_h - panel_h) * 0.48f, 24.0f, std::max(24.0f, vp_h - panel_h - 24.0f));

    // Card background (deep Vice City midnight navy)
    draw->draw_rect(draw->ctx, px, py, panel_w, panel_h, 0.043f, 0.059f, 0.114f, 0.91f, 8.0f * s);
    // Subtle cyan outer glow border
    draw->draw_rect_outline(draw->ctx, px, py, panel_w, panel_h, 0.24f, 0.82f, 1.00f, 0.36f, 8.0f * s, border);
    // Top Vice City magenta -> cyan neon accent strip
    draw_grad_smart(draw, px + 4.0f * s, py + 1.0f * s, panel_w - 8.0f * s, border,
                    0.96f, 0.22f, 0.68f, 0.95f,
                    0.16f, 0.86f, 1.00f, 0.95f, VISE_GRADIENT_HORIZONTAL, 2.0f);

    // Header
    draw_text_smart(draw, px + pad_x, py + 16.0f * s, snap.title, title_px, VISE_TEXT_WEIGHT_BOLD,
                    0.95f, 0.97f, 1.00f, 0.98f, VISE_TEXT_ALIGN_LEFT);
    draw_text_smart(draw, px + panel_w - pad_x, py + 18.0f * s, snap.header_right, version_px, VISE_TEXT_WEIGHT_SEMIBOLD,
                    0.40f, 0.88f, 1.00f, 0.90f, VISE_TEXT_ALIGN_RIGHT);
    draw->draw_line(draw->ctx, px + 12.0f * s, py + header_h, px + panel_w - 12.0f * s, py + header_h,
                    0.35f, 0.72f, 0.95f, 0.24f, border);

    // Rows
    float ry = py + header_h + 6.0f * s;
    for (size_t idx = win.start; idx < win.end; ++idx) {
        const auto& row = snap.rows[idx];
        const bool is_sel = (idx == snap.selected);
        const float this_h = row_height_of(row);
        const float rx = px + 12.0f * s;
        const float rw = panel_w - 24.0f * s;

        if (row.primary_action && is_sel) {
            // Highlighted primary action button (matches thumbnail's RESET COOLDOWNS)
            draw_grad_smart(draw, rx, ry, rw, this_h,
                            0.08f, 0.34f, 0.56f, 0.88f,
                            0.14f, 0.56f, 0.78f, 0.88f, VISE_GRADIENT_HORIZONTAL, 5.0f);
            draw->draw_rect_outline(draw->ctx, rx, ry, rw, this_h, 0.22f, 0.88f, 1.00f, 0.95f, 5.0f, 1.5f);
        } else if (is_sel) {
            draw_grad_smart(draw, rx, ry, rw, this_h,
                            0.12f, 0.24f, 0.42f, 0.72f,
                            0.08f, 0.16f, 0.30f, 0.55f, VISE_GRADIENT_HORIZONTAL, 4.0f);
            draw->draw_rect(draw->ctx, rx, ry + 5.0f * s, 3.0f * s, this_h - 10.0f * s, 0.22f, 0.88f, 1.00f, 0.95f, 1.5f);
        } else if (row.primary_action) {
            draw->draw_rect(draw->ctx, rx, ry, rw, this_h, 0.08f, 0.20f, 0.34f, 0.42f, 5.0f);
            draw->draw_rect_outline(draw->ctx, rx, ry, rw, this_h, 0.22f, 0.78f, 0.96f, 0.38f, 5.0f, 1.0f);
        }

        // Subtle row separator on unselected standard rows
        if (!is_sel && !row.primary_action && idx + 1u < win.end) {
            draw->draw_line(draw->ctx, rx + 6.0f * s, ry + this_h + 2.0f * s, rx + rw - 6.0f * s, ry + this_h + 2.0f * s,
                            0.40f, 0.55f, 0.75f, 0.12f, 1.0f);
        }

        const float lr = row.primary_action ? (is_sel ? 0.55f : 0.35f) : (is_sel ? 1.00f : 0.86f);
        const float lg = row.primary_action ? (is_sel ? 0.96f : 0.88f) : (is_sel ? 1.00f : 0.90f);
        const float lb = 1.00f;
        const int32_t lw = (row.primary_action || is_sel) ? VISE_TEXT_WEIGHT_BOLD : VISE_TEXT_WEIGHT_SEMIBOLD;

        std::string left_txt = row.left.size() > 34u ? row.left.substr(0, 31u) + "..." : row.left;
        const float text_y = ry + (this_h - label_px) * 0.42f;
        draw_text_smart(draw, rx + 14.0f * s, text_y, left_txt, label_px, lw,
                        lr, lg, lb, row.is_info ? 0.72f : 0.96f, VISE_TEXT_ALIGN_LEFT);

        if (!row.right.empty()) {
            const float rr = row.accent_right ? 0.24f : 0.56f;
            const float rg = row.accent_right ? 0.88f : 0.62f;
            const float rb = row.accent_right ? 1.00f : 0.72f;
            draw_text_smart(draw, rx + rw - 12.0f * s, text_y + 1.0f * s, row.right, badge_px, VISE_TEXT_WEIGHT_SEMIBOLD,
                            rr, rg, rb, 0.95f, VISE_TEXT_ALIGN_RIGHT);
        }

        ry += this_h + row_gap;
    }

    // Status toast bar
    const float sy = py + header_h + rows_h;
    std::string st_txt = snap.waiting_rebind
        ? "PRESS ANY KEY TO REBIND (ESC = cancel)..."
        : snap.status_text;
    const float sr = snap.waiting_rebind ? 1.00f : 0.68f;
    const float sg = snap.waiting_rebind ? 0.42f : 0.86f;
    const float sb = snap.waiting_rebind ? 0.82f : 0.96f;
    const float text_w = panel_w - pad_x * 2.0f;
    const size_t max_chars = std::max<size_t>(18u, static_cast<size_t>(text_w / std::max(6.0f, small_px * 0.52f)));
    std::string line1 = st_txt;
    std::string line2;
    if (st_txt.size() > max_chars) {
        size_t cut = st_txt.rfind(' ', max_chars);
        if (cut == std::string::npos || cut < 8u) cut = max_chars;
        line1 = st_txt.substr(0, cut);
        line2 = st_txt.substr(cut);
        while (!line2.empty() && line2.front() == ' ') line2.erase(line2.begin());
        if (line2.size() > max_chars) {
            size_t cut2 = line2.rfind(' ', max_chars);
            if (cut2 == std::string::npos || cut2 < 4u) cut2 = max_chars;
            line2 = line2.substr(0, cut2);
        }
    }
    const float line_h = small_px + 4.0f * s;
    const float y1 = line2.empty() ? sy + 6.0f * s : sy + 4.0f * s;
    draw_text_smart(draw, px + pad_x, y1, line1, small_px, VISE_TEXT_WEIGHT_REGULAR,
                    sr, sg, sb, 0.90f, VISE_TEXT_ALIGN_LEFT);
    if (!line2.empty()) {
        draw_text_smart(draw, px + pad_x, y1 + line_h, line2, small_px, VISE_TEXT_WEIGHT_REGULAR,
                        sr, sg, sb, 0.90f, VISE_TEXT_ALIGN_LEFT);
    }

    // Footer divider & text
    const float fy = sy + status_h + 2.0f;
    draw->draw_line(draw->ctx, px + 12.0f * s, fy, px + panel_w - 12.0f * s, fy,
                    0.35f, 0.72f, 0.95f, 0.22f, border);
    draw_text_smart(draw, px + pad_x, fy + 10.0f * s, "LEONIDA // VICE CITY", small_px, VISE_TEXT_WEIGHT_SEMIBOLD,
                    0.50f, 0.64f, 0.78f, 0.85f, VISE_TEXT_ALIGN_LEFT);
    const std::string hint = snap.toggle_key_name + ": Toggle  |  VISE: Rebind";
    draw_text_smart(draw, px + panel_w - pad_x, fy + 10.0f * s, hint, small_px, VISE_TEXT_WEIGHT_REGULAR,
                    0.36f, 0.82f, 0.96f, 0.85f, VISE_TEXT_ALIGN_RIGHT);
}

// Keyboard callback — NEVER call game natives here!
void VISE_CALL on_key(void*, uint32_t vk_code, int32_t down, uint32_t modifiers) {
    if (down == 0) return;
    const bool is_repeat = (modifiers & VISE_KEY_MOD_REPEAT) != 0u;

    if (g_waiting_rebind.load(std::memory_order_relaxed)) {
        if (is_repeat) return;
        std::lock_guard<std::mutex> lock(g_key_mutex);
        if (vk_code == VK_ESCAPE) {
            g_key_events.push_back({ KeyEvtKind::CancelRebind, 0u });
        } else if (cmv3::is_valid_rebind_vk(vk_code)) {
            g_key_events.push_back({ KeyEvtKind::CompleteRebind, vk_code });
        }
        return;
    }

    if (!is_repeat && vk_code == g_toggle_vk.load(std::memory_order_relaxed)) {
        std::lock_guard<std::mutex> lock(g_key_mutex);
        g_key_events.push_back({ KeyEvtKind::Toggle, vk_code });
        return;
    }

    if (!g_overlay_open.load(std::memory_order_relaxed)) return;

    std::lock_guard<std::mutex> lock(g_key_mutex);
    if (vk_code == VK_UP) {
        g_key_events.push_back({ KeyEvtKind::Up, vk_code });
    } else if (vk_code == VK_DOWN) {
        g_key_events.push_back({ KeyEvtKind::Down, vk_code });
    } else if (!is_repeat && vk_code == VK_LEFT) {
        g_key_events.push_back({ KeyEvtKind::Left, vk_code });
    } else if (!is_repeat && vk_code == VK_RIGHT) {
        g_key_events.push_back({ KeyEvtKind::Right, vk_code });
    } else if (!is_repeat && vk_code == VK_RETURN) {
        g_key_events.push_back({ KeyEvtKind::Enter, vk_code });
    } else if (!is_repeat && (vk_code == VK_BACK || vk_code == VK_ESCAPE)) {
        g_key_events.push_back({ KeyEvtKind::Back, vk_code });
    }
    // Tab is intentionally ignored: rebind is started only from the VISE menu
    // ("Rebind Overlay Key") or by editing cooldown_manager_v3.ini.
}

size_t current_overlay_row_count() {
    switch (g_ov_view) {
    case MenuView::Main:     return 5u;
    case MenuView::Hideouts: return 1u + std::min(g_compounds.size(), kHideoutMenuSlots);
    case MenuView::Stores:   return std::max<size_t>(1u, std::min(g_stores.size(), kStoreMenuSlots));
    case MenuView::Loot:     return 4u;
    case MenuView::Gym:      return 2u;
    }
    return 5u;
}

void process_overlay_key_events() {
    std::vector<KeyEvt> evts;
    {
        std::lock_guard<std::mutex> lock(g_key_mutex);
        if (g_key_events.empty()) return;
        evts.swap(g_key_events);
    }

    for (const auto& e : evts) {
        switch (e.kind) {
        case KeyEvtKind::Toggle: {
            const bool next = !g_overlay_open.load(std::memory_order_relaxed);
            g_overlay_open.store(next, std::memory_order_relaxed);
            if (next) {
                g_ov_view = MenuView::Main;
                g_ov_selected = 0;
                g_ov_refresh_ms = 0.0;
                refresh_all_lists();
            } else {
                g_waiting_rebind.store(false, std::memory_order_relaxed);
                rebuild_overlay_snapshot();
            }
            break;
        }
        case KeyEvtKind::StartRebind:
            g_waiting_rebind.store(true, std::memory_order_relaxed);
            rebuild_overlay_snapshot();
            break;
        case KeyEvtKind::CancelRebind:
            g_waiting_rebind.store(false, std::memory_order_relaxed);
            set_status("Rebind cancelled.");
            break;
        case KeyEvtKind::CompleteRebind:
            g_waiting_rebind.store(false, std::memory_order_relaxed);
            g_toggle_vk.store(e.vk, std::memory_order_relaxed);
            save_overlay_ini();
            set_status("Overlay hotkey set to " + cmv3::vk_to_name(e.vk) + " (saved).");
            break;
        case KeyEvtKind::Up: {
            const size_t n = current_overlay_row_count();
            if (n > 0u) g_ov_selected = (g_ov_selected == 0u) ? (n - 1u) : (g_ov_selected - 1u);
            rebuild_overlay_snapshot();
            break;
        }
        case KeyEvtKind::Down: {
            const size_t n = current_overlay_row_count();
            if (n > 0u) g_ov_selected = (g_ov_selected + 1u) % n;
            rebuild_overlay_snapshot();
            break;
        }
        case KeyEvtKind::Left:
        case KeyEvtKind::Right:
            if (g_ov_view == MenuView::Loot && g_ov_selected == 1u) {
                int32_t idx = g_opt_loot_radius_idx.load(std::memory_order_relaxed);
                const int32_t delta = (e.kind == KeyEvtKind::Right) ? 1 : -1;
                idx = (idx + delta + static_cast<int32_t>(kLootRadiusChoiceCount)) %
                      static_cast<int32_t>(kLootRadiusChoiceCount);
                cb_loot_radius_list(nullptr, idx);
                rebuild_overlay_snapshot();
            }
            break;
        case KeyEvtKind::Back:
            if (g_ov_view != MenuView::Main) {
                g_ov_view = MenuView::Main;
                g_ov_selected = 0;
                rebuild_overlay_snapshot();
            } else {
                g_overlay_open.store(false, std::memory_order_relaxed);
                rebuild_overlay_snapshot();
            }
            break;
        case KeyEvtKind::Enter:
            if (g_ov_view == MenuView::Main) {
                if (g_ov_selected == 0u) { g_ov_view = MenuView::Hideouts; g_ov_selected = 0; refresh_all_lists(); }
                else if (g_ov_selected == 1u) { g_ov_view = MenuView::Stores; g_ov_selected = 0; refresh_all_lists(); }
                else if (g_ov_selected == 2u) { g_ov_view = MenuView::Loot; g_ov_selected = 0; rebuild_overlay_snapshot(); }
                else if (g_ov_selected == 3u) { g_ov_view = MenuView::Gym; g_ov_selected = 0; rebuild_overlay_snapshot(); }
                else if (g_ov_selected == 4u) { exec_reset_nearest(); }
            } else if (g_ov_view == MenuView::Hideouts) {
                if (g_ov_selected == 0u) {
                    exec_reset_all_hideouts();
                } else {
                    exec_reset_hideout_slot(g_ov_selected - 1u);
                }
            } else if (g_ov_view == MenuView::Stores) {
                if (!g_stores.empty()) exec_reset_store_slot(g_ov_selected);
            } else if (g_ov_view == MenuView::Loot) {
                if (g_ov_selected == 0u) {
                    const bool nv = !g_opt_respawn_loot.load(std::memory_order_relaxed);
                    cb_toggle_loot(nullptr, nv ? 1 : 0);
                    rebuild_overlay_snapshot();
                } else if (g_ov_selected == 1u) {
                    int32_t idx = (g_opt_loot_radius_idx.load(std::memory_order_relaxed) + 1) %
                                  static_cast<int32_t>(kLootRadiusChoiceCount);
                    cb_loot_radius_list(nullptr, idx);
                    rebuild_overlay_snapshot();
                } else if (g_ov_selected == 2u) {
                    exec_clear_loot_here();
                }
            } else if (g_ov_view == MenuView::Gym) {
                if (g_ov_selected == 0u) {
                    const bool nv = !g_opt_no_gym_cooldown.load(std::memory_order_relaxed);
                    cb_toggle_gym(nullptr, nv ? 1 : 0);
                    rebuild_overlay_snapshot();
                }
            }
            break;
        }
    }
}

// ----------------------------------------------------------------------------
// Script Tick
// ----------------------------------------------------------------------------

void VISE_CALL on_tick(void*, double dt_seconds) {
    const double dt_ms = (dt_seconds > 0.0 && dt_seconds < 10.0) ? (dt_seconds * 1000.0) : 16.6;

    // 1. Lazy attach to vise-menu.asi
    if (!g_menu_attached) {
        g_menu_retry_ms += dt_ms;
        if (g_menu_retry_ms >= 500.0) {
            g_menu_retry_ms = 0.0;
            try_attach_menu();
        }
    }

    // 2. Drain queued menu actions on main script thread
    std::vector<PendingAction> actions;
    {
        std::lock_guard<std::mutex> lock(g_action_mutex);
        if (!g_pending_actions.empty()) {
            actions.swap(g_pending_actions);
        }
    }
    for (const auto& act : actions) {
        switch (act.kind) {
        case ActionKind::ResetNearest:     exec_reset_nearest(); break;
        case ActionKind::ResetAllHideouts: exec_reset_all_hideouts(); break;
        case ActionKind::RefreshLists:     refresh_all_lists(); set_status("Lists refreshed."); break;
        case ActionKind::ClearLootHere:    exec_clear_loot_here(); break;
        case ActionKind::ResetHideoutSlot: exec_reset_hideout_slot(act.slot_index); break;
        case ActionKind::ResetStoreSlot:   exec_reset_store_slot(act.slot_index); break;
        case ActionKind::ShowMain:     g_menu_view = MenuView::Main; apply_menu_view(); break;
        case ActionKind::ShowHideouts: g_menu_view = MenuView::Hideouts; refresh_all_lists(); apply_menu_view(); break;
        case ActionKind::ShowStores:   g_menu_view = MenuView::Stores; refresh_all_lists(); apply_menu_view(); break;
        case ActionKind::ShowLoot:     g_menu_view = MenuView::Loot; apply_menu_view(); break;
        case ActionKind::ShowGym:      g_menu_view = MenuView::Gym; apply_menu_view(); break;
        case ActionKind::StartRebind:
            g_overlay_open.store(true, std::memory_order_relaxed);
            g_waiting_rebind.store(true, std::memory_order_relaxed);
            rebuild_overlay_snapshot();
            break;
        }
    }

    process_overlay_key_events();
    if (g_overlay_open.load(std::memory_order_relaxed)) {
        g_ov_refresh_ms += dt_ms;
        if (g_ov_refresh_ms >= 2000.0) {
            g_ov_refresh_ms = 0.0;
            refresh_all_lists();
        }
    }

    // 3. Auto-refresh distance-sorted lists when menu opens (and every 2s while open)
    if (g_menu_attached && cmv3::menu_ext_has_abi_1_1(g_menu_ext)) {
        const bool is_open = (g_menu_ext->is_menu_open() != 0);
        if (is_open && !g_menu_was_open) {
            g_menu_refresh_ms = 0.0;
            refresh_all_lists();
        } else if (is_open) {
            g_menu_refresh_ms += dt_ms;
            if (g_menu_refresh_ms >= 2000.0) {
                g_menu_refresh_ms = 0.0;
                refresh_all_lists();
            }
        }
        g_menu_was_open = is_open;
    }

    // 4. Pillar 4 — No Gym Cooldown poll (every 500ms)
    if (g_gym_rediscover_cooldown_ms > 0.0) {
        g_gym_rediscover_cooldown_ms -= dt_ms;
    }
    g_gym_accum_ms += dt_ms;
    if (g_gym_accum_ms >= 500.0) {
        g_gym_accum_ms = 0.0;
        run_gym_pass();
    }
}

} // namespace

VISE_PLUGIN_ENTRY(const vise_host_api_v1* host, vise_plugin_info_v1* info) {
    const vise::Host api(host);
    if (const auto status = api.check(); status != VISE_OK) return status;
    if (g_host) return VISE_ERR_ALREADY_REGISTERED;
    if (!host->unregister_tick || !api.has_capability("script_tick")) return VISE_ERR_NOT_SUPPORTED;
    if (const auto status = vise::fill_info(info, kPluginName, kPluginVersion, kPluginAuthor); status != VISE_OK) {
        return status;
    }

    g_host = api;
    load_or_create_overlay_ini();
    init_persistence_pillar();
    rebuild_overlay_snapshot();
    try_attach_menu();

    if (api.has_capability("overlay_draw") && api.register_hud(on_hud, nullptr, &g_hud_handle) == VISE_OK) {
        g_has_hud = true;
        log_msg(VISE_LOG_INFO, "Standalone Vice City DX12 overlay registered (overlay_draw).");
    } else {
        log_msg(VISE_LOG_WARN, "overlay_draw unavailable; using VISE Extensions menu fallback.");
    }

    if (api.has_capability("keyboard") && api.register_key(on_key, nullptr, &g_key_handle) == VISE_OK) {
        g_has_key = true;
    } else {
        log_msg(VISE_LOG_WARN, "keyboard capability unavailable for standalone overlay hotkey.");
    }

    if (const auto status = api.register_tick(on_tick, nullptr, &g_tick_handle); status != VISE_OK) {
        detach_menu();
        g_host = vise::Host(nullptr);
        return status;
    }

    log_msg(VISE_LOG_INFO, std::string(kPluginName) + " v" + kPluginVersion + " initialized. No Gym Cooldown default=" +
        (g_opt_no_gym_cooldown.load(std::memory_order_relaxed) ? "ON" : "OFF") + ".");
    return VISE_OK;
}

VISE_PLUGIN_SHUTDOWN(const vise_host_api_v1* host) {
    if (g_host.get() != host) return;
    if (g_has_key) {
        (void)g_host.unregister_key(g_key_handle);
        g_has_key = false;
    }
    if (g_has_hud) {
        (void)g_host.unregister_hud(g_hud_handle);
        g_has_hud = false;
    }
    g_host.unregister_tick(g_tick_handle);
    detach_menu();
    g_gym_controllers.clear();
    g_compounds.clear();
    g_stores.clear();
    log_msg(VISE_LOG_INFO, std::string(kPluginName) + " shut down cleanly.");
    g_host = vise::Host(nullptr);
}

#endif // _WIN32
