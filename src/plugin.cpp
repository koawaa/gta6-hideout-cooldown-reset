[... earlier output omitted: 1037 lines, 37699 characters dropped from the start ...]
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
