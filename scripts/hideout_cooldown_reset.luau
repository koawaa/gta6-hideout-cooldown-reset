--!strict
-- GTA VI Hideout Cooldown Reset v1.0.0 — VODKA + VISE 0.9+ (GTA VI 1.0.2.1)
--
-- FR: Inspecte et réinitialise à la demande les planques de gangs en état
--     « Gang temporarily disbanded » (cooldown temps réel + timers en jeu + flag bit 10).
-- EN: Inspect and reset "Gang temporarily disbanded" gang hideout cooldowns on demand
--     (real-time cooldown + in-game timers + disbanded state flag bit 10).
--
-- Hotkeys / Raccourcis (modifiables dans CONFIG ci-dessous) :
--   PageUp   : Inspecter les planques en cooldown / dissoutes (lecture seule)
--   PageDown : Réinitialiser toutes les planques dissoutes / en cooldown
--   Menu VISE: Insert -> Extensions & Custom Menus -> Hideout Cooldown Reset
--
-- Safety / Sécurité :
--   - N'appelle JAMAIS _RESET_COMPOUND_SYSTEM ni _GET_ALL_FACTION_TERRITORIES.
--   - Chaque appel natif est protégé par pcall.
--   - Découverte dynamique des 69 compounds (aucun hash codé en dur).

local VERSION = "1.0.0"

--------------------------------------------------------------------------------
-- CONFIGURATION (modifiable selon vos préférences / editable to your liking)
--------------------------------------------------------------------------------
local CONFIG = {
    -- Codes de touches virtuelles Windows (VK) lus via vise.input.is_key_down
    -- Windows virtual-key codes (F9/F10 are reserved by Vodka)
    -- Exemples : 0x21 = PageUp, 0x22 = PageDown, 0x23 = End, 0x24 = Home, 0x77 = F8
    inspect_key = 0x21,
    inspect_key_name = "PageUp",

    reset_all_key = 0x22,
    reset_all_key_name = "PageDown",

    -- Anti-rebond entre deux actions clavier (en millisecondes)
    -- Debounce delay between hotkey triggers (milliseconds)
    debounce_ms = 1000,

    -- Rayon de recherche pour « Reset Nearest Hideout » (en mètres)
    -- Search radius for "Reset Nearest Hideout" (meters)
    nearest_radius_m = 500.0,

    -- Constantes internes Rockstar vérifiées (ne pas modifier)
    -- Verified Rockstar internal constants (do not change)
    disband_flag_bit = 10,
    reset_reason_hash = 0x77E1632D,
    log_prefix = "[HideoutReset]",
}

local ARRAY_DATA_OFF = 0x28
local META_SITE_HASH_OFF = 0x28
local MAX_COMPOUNDS = 256
local MAX_LOG_ENTRIES = 8

local custom_vise: any = nil
local function get_vise(): any
    if custom_vise ~= nil then return custom_vise end
    return (vise :: any)
end

local function log_line(msg: string)
    local v = get_vise()
    if type(v) ~= "table" or type(v.log) ~= "function" then return end
    local full = CONFIG.log_prefix .. " " .. msg
    if #full > 240 then
        full = string.sub(full, 1, 237) .. "..."
    end
    pcall(v.log, full)
end

local function notify(msg: string)
    local v = get_vise()
    if type(v) == "table" and type(v.gameui) == "table" and type(v.gameui.available) == "function" then
        local ok_avail, avail = pcall(v.gameui.available)
        if ok_avail and avail == true then
            pcall(v.gameui.notice, "tip", "Hideout Reset", msg, nil, 7)
        end
    end
end

local function safe_native(name: string, sig: string, ...: any): (boolean, ...any)
    local v = get_vise()
    if type(v) ~= "table" or type(v.native) ~= "table" or type(v.native.call) ~= "function" then
        return false, "vise.native.call unavailable"
    end
    return pcall(v.native.call, name, sig, ...)
end

local function u32_hex(v: number): string
    return string.format("0x%08X", bit32.band(v, 0xFFFFFFFF))
end

local function valid_ptr(ptr: any): boolean
    return type(ptr) == "string" and ptr ~= "" and ptr ~= "0x0000000000000000" and ptr ~= "0x0" and ptr ~= "0"
end

local function save(key: string, data: any)
    local v = get_vise()
    if type(v) ~= "table" or type(v.storage) ~= "table" or type(v.storage.set) ~= "function" then
        log_line("storage unavailable")
        return
    end
    local ok, res = pcall(v.storage.set, key, data)
    if not ok or res ~= true then
        log_line("storage.set(" .. key .. ") failed: ok=" .. tostring(ok) .. " err=" .. tostring(res))
    end
end

local function fmt_hm(sec: number): string
    if sec <= 0 then return "0m" end
    local h = math.floor(sec / 3600)
    local m = math.floor((sec % 3600) / 60)
    if h > 0 then
        return string.format("%dh %dm", h, m)
    elseif m > 0 then
        return string.format("%dm", m)
    else
        return string.format("%ds", sec)
    end
end

-- Dynamic discovery of all compound hashes via _GET_ALL_TERRITORY_DATA (RAGE array of inline u32)
local function list_compounds(): ({ number }?, string?)
    local ok, ptr = safe_native("MISC::_GET_ALL_TERRITORY_DATA", "->u64")
    if not ok then return nil, "GET_ALL_TERRITORY_DATA: " .. tostring(ptr) end
    if not valid_ptr(ptr) then return nil, "null territory ptr" end

    local v = get_vise()
    if type(v) ~= "table" or type(v.memory) ~= "table" or type(v.memory.read) ~= "function" then
        return nil, "vise.memory.read unavailable"
    end

    local ok_h, hdr = pcall(v.memory.read, ptr, ARRAY_DATA_OFF)
    if not ok_h or hdr == nil or buffer.len(hdr) < ARRAY_DATA_OFF then
        return nil, "header read failed: " .. tostring(hdr)
    end

    local count = buffer.readu32(hdr, 0x08)
    local esz = buffer.readu32(hdr, 0x10)
    if esz == 0 then esz = 4 end
    if esz < 4 or esz > 4096 or esz % 4 ~= 0 then
        return nil, "implausible elem_size " .. tostring(esz)
    end

    local n = math.min(count, MAX_COMPOUNDS)
    if n == 0 then return {}, nil end

    local ok_d, data = pcall(v.memory.read, ptr, ARRAY_DATA_OFF + n * esz)
    if not ok_d or data == nil or buffer.len(data) < ARRAY_DATA_OFF + n * esz then
        return nil, "data read failed: " .. tostring(data)
    end

    local out: { number } = table.create(n)
    for i = 0, n - 1 do
        local h = buffer.readu32(data, ARRAY_DATA_OFF + i * esz)
        if h ~= 0 then table.insert(out, h) end
    end
    return out, nil
end

type Clock = { gt: number, base: number }

local function read_clock(): Clock?
    local ok_gt, gt = safe_native("MISC::GET_GAME_TIMER", "->i32")
    local ok_b, base = safe_native("CLOCK::_GET_SECONDS_SINCE_BASE_YEAR", "->i32")
    if not ok_gt or not ok_b or type(gt) ~= "number" or type(base) ~= "number" then
        log_line("clock read failed: gt=" .. tostring(gt) .. " base=" .. tostring(base))
        return nil
    end
    return { gt = gt, base = base }
end

type CompoundState = {
    bit10: boolean,
    rec: number?,
    rst: number?,
    looted: boolean?,
    cd_found: boolean,
    cd_exp: number?,
}

local function read_state(hash: number): CompoundState
    local s: CompoundState = { bit10 = false, cd_found = false }
    local ok_f, f10 = safe_native("MISC::_IS_STATE_FLAG_OF_COMPOUND_SET", "u32,i32->b", hash, CONFIG.disband_flag_bit)
    if ok_f and f10 == true then s.bit10 = true end

    local ok_r, rec = safe_native("MISC::_GET_RECOVERY_TIME_OF_COMPOUND", "u32->i32", hash)
    if ok_r and type(rec) == "number" then s.rec = rec end

    local ok_s, rst = safe_native("MISC::_GET_RESET_TIME_OF_COMPOUND", "u32->i32", hash)
    if ok_s and type(rst) == "number" then s.rst = rst end

    local ok_l, looted = safe_native("MISC::_GET_LOOTED_FLAGS_OF_COMPOUND", "u32->b", hash)
    if ok_l and type(looted) == "boolean" then s.looted = looted end

    local cd_buf = buffer.create(16)
    local ok_c, has = safe_native("MISC::_TRY_GET_COOLDOWN_EXPIRY_TIME", "u32,buf->b", hash, cd_buf)
    if ok_c and has == true then
        s.cd_found = true
        s.cd_exp = buffer.readi32(cd_buf, 0)
    end
    return s
end

local function rt_rem_sec(s: CompoundState, c: Clock): number
    if s.cd_found and s.cd_exp ~= nil and (s.cd_exp :: number) > c.gt then
        return math.floor(((s.cd_exp :: number) - c.gt) / 1000)
    end
    return 0
end

local function rec_rem_sec(s: CompoundState, c: Clock): number
    if s.rec ~= nil and (s.rec :: number) > c.base then
        return (s.rec :: number) - c.base
    end
    return 0
end

local function rst_rem_sec(s: CompoundState, c: Clock): number
    if s.rst ~= nil and (s.rst :: number) > c.base then
        return (s.rst :: number) - c.base
    end
    return 0
end

local function is_target(s: CompoundState, c: Clock): boolean
    return s.bit10
        or rt_rem_sec(s, c) > 0
        or rec_rem_sec(s, c) > 0
        or rst_rem_sec(s, c) > 0
end

local function fmt_state(s: CompoundState, c: Clock): string
    return string.format(
        "bit10=%s rt=%s igRec=%s rec=%s rst=%s loot=%s",
        if s.bit10 then "1" else "0",
        fmt_hm(rt_rem_sec(s, c)),
        fmt_hm(rec_rem_sec(s, c)),
        tostring(s.rec or 0),
        tostring(s.rst or 0),
        if s.looted == nil then "?" elseif s.looted then "1" else "0"
    )
end

local function state_json(s: CompoundState, c: Clock): { [string]: any }
    return {
        bit10 = s.bit10,
        rt_rem = fmt_hm(rt_rem_sec(s, c)),
        ig_rec_rem = fmt_hm(rec_rem_sec(s, c)),
        rec = s.rec,
        rst = s.rst,
        looted = s.looted,
        cd_exp = if s.cd_found then s.cd_exp else nil,
    }
end

-- Session cache: robbery site hash -> compound hash (from metadata +0x28)
local site_to_compound: { [number]: number } = {}
local site_cache_built = false

local function clear_site_cache()
    table.clear(site_to_compound)
    site_cache_built = false
end

local function ensure_site_cache(hashes: { number }?): number
    if site_cache_built then
        local n = 0
        for _ in site_to_compound do n += 1 end
        return n
    end
    local list = hashes
    if list == nil then
        local loaded, _err = list_compounds()
        list = loaded
    end
    if list == nil then return 0 end

    local mapped = 0
    local buf = buffer.create(256)
    for _, ch in list do
        buffer.fill(buf, 0, 0, 256)
        local ok, got = safe_native("MISC::_GET_METADATA_OF_COMPOUND", "u32,buf->b", ch, buf)
        if ok and got == true then
            local sh = buffer.readu32(buf, META_SITE_HASH_OFF)
            if sh ~= 0 then
                site_to_compound[sh] = ch
                mapped += 1
            end
        end
    end
    site_cache_built = true
    return mapped
end

local function read_player_pos(): (number?, number?, number?)
    local v = get_vise()
    local ok_ped, ped = safe_native("PLAYER::PLAYER_PED_ID", "->h")
    if not ok_ped then return nil, nil, nil end
    if type(v) == "table" and type(v.native) == "table" and type(v.native.handle_valid) == "function" then
        local ok_hv, valid = pcall(v.native.handle_valid, ped)
        if not ok_hv or valid ~= true then return nil, nil, nil end
    elseif ped == nil or ped == 0 then
        return nil, nil, nil
    end

    local ok_pos, x, y, z = safe_native("ENTITY::GET_ENTITY_COORDS", "h,b->v3", ped, true)
    if not ok_pos or type(x) ~= "number" or type(y) ~= "number" or type(z) ~= "number" then
        return nil, nil, nil
    end
    return x, y, z
end

local function resolve_nearest_hideout(hashes: { number }?): (number?, number?)
    local sh: number? = nil
    local px, py, pz = read_player_pos()
    if px ~= nil and py ~= nil and pz ~= nil then
        local ok, h = safe_native("SCRIPT::_GET_NEAREST_ROBBERY_SITE", "v3,f32,b,b->u32", px, py, pz, CONFIG.nearest_radius_m, false, false)
        if ok and type(h) == "number" and h ~= 0 then
            sh = h
        end
    end
    if sh == nil then
        local ok_cnt, cnt = safe_native("SCRIPT::_GET_LOADED_ROBBERY_SITE_COUNT", "->i32")
        if ok_cnt and type(cnt) == "number" and cnt > 0 then
            local sbuf = buffer.create(256)
            local ok_i, got = safe_native("SCRIPT::_GET_LOADED_ROBBERY_SITE_INFO", "i32,sbuf->b", 0, sbuf)
            if ok_i and got == true then
                local lh = buffer.readu32(sbuf, 0x18)
                if lh ~= 0 then sh = lh end
            end
        end
    end
    if sh == nil then return nil, nil end
    ensure_site_cache(hashes)
    return sh, site_to_compound[sh]
end

-- Verified 5-step Rockstar compound reactivation sequence
local function reset_one_compound(hash: number, c: Clock): { [string]: any }
    local before = read_state(hash)
    local calls: { [string]: string } = {}

    -- 1. Expire real-time cooldown (GET_GAME_TIMER) if active
    if rt_rem_sec(before, c) > 0 then
        local ok1, e1 = safe_native("MISC::_SET_COOLDOWN_EXPIRY_TIME", "u32,i32->", hash, c.gt)
        calls.cd = if ok1 then "ok" else tostring(e1)
    else
        calls.cd = "skip"
    end

    -- 2. Clear in-game recovery time
    local ok2, e2 = safe_native("MISC::_SET_RECOVERY_TIME_OF_COMPOUND", "u32,i32->", hash, 0)
    calls.rec = if ok2 then "ok" else tostring(e2)

    -- 3. Clear scheduled reset time
    local ok3, e3 = safe_native("MISC::_SET_SCHEDULED_RESET_TIME_OF_COMPOUND", "u32,i32->", hash, 0)
    calls.rst = if ok3 then "ok" else tostring(e3)

    -- 4. Clear looted flags (u32,u8-> with u32,i32-> fallback for VISE signature parser)
    local ok4, e4 = safe_native("MISC::_SET_LOOTED_FLAGS_OF_COMPOUND", "u32,u8->", hash, 0)
    if ok4 then
        calls.loot = "ok(u8)"
    else
        local ok4b, e4b = safe_native("MISC::_SET_LOOTED_FLAGS_OF_COMPOUND", "u32,i32->", hash, 0)
        calls.loot = if ok4b then "ok(i32)" else (tostring(e4) .. " / " .. tostring(e4b))
    end

    -- 5. Clear disbanded state flag bit 10 with Rockstar reason hash 0x77E1632D
    local ok5, e5 = safe_native(
        "MISC::_SET_STATE_FLAG_OF_COMPOUND",
        "u32,i32,b,u32->",
        hash,
        CONFIG.disband_flag_bit,
        false,
        CONFIG.reset_reason_hash
    )
    calls.flag10 = if ok5 then "ok" else tostring(e5)

    local after = read_state(hash)
    local reactivated = not is_target(after, c)
    return {
        hash = u32_hex(hash),
        before = state_json(before, c),
        after = state_json(after, c),
        before_str = fmt_state(before, c),
        after_str = fmt_state(after, c),
        calls = calls,
        reactivated = reactivated,
    }
end

local function natives_ready(): boolean
    local v = get_vise()
    if type(v) ~= "table" or type(v.native) ~= "table" or type(v.native.available) ~= "function" then
        return false
    end
    local ok, avail = pcall(v.native.available)
    return ok and avail == true
end

local function inspect(source: string): { [string]: any }?
    if not natives_ready() then
        log_line("natives unavailable")
        return nil
    end
    local c = read_clock()
    if c == nil then return nil end

    local hashes, err = list_compounds()
    if hashes == nil then
        log_line("compound list failed: " .. tostring(err))
        notify("Compound list failed (see vise.log).")
        return nil
    end

    local sh, nearest_ch = resolve_nearest_hideout(hashes)
    local targets: { { [string]: any } } = {}
    local target_lines: { string } = {}
    local max_rt = 0
    local max_ig = 0

    for _, h in hashes do
        local s = read_state(h)
        if is_target(s, c) then
            local rt = rt_rem_sec(s, c)
            local ig = math.max(rec_rem_sec(s, c), rst_rem_sec(s, c))
            if rt > max_rt then max_rt = rt end
            if ig > max_ig then max_ig = ig end

            local tag = if nearest_ch == h then " [NEAREST]" else ""
            table.insert(targets, {
                hash = u32_hex(h),
                is_nearest = (nearest_ch == h),
                state = state_json(s, c),
            })
            if #target_lines < MAX_LOG_ENTRIES then
                table.insert(target_lines, string.format("  %s%s: %s", u32_hex(h), tag, fmt_state(s, c)))
            end
        end
    end

    local nearest_info: { [string]: any }? = nil
    if sh ~= nil then
        nearest_info = {
            site = u32_hex(sh),
            compound = if nearest_ch then u32_hex(nearest_ch) else nil,
            state = if nearest_ch then state_json(read_state(nearest_ch), c) else nil,
        }
    end

    local report = {
        version = VERSION,
        source = source,
        game_timer = c.gt,
        base_sec = c.base,
        total_compounds = #hashes,
        disbanded_count = #targets,
        max_rt_rem = fmt_hm(max_rt),
        max_ig_rem = fmt_hm(max_ig),
        nearest = nearest_info,
        targets = targets,
    }
    save("last_inspect", report)

    log_line(string.format(
        "Inspect (%s): %d/%d disbanded/cooldown | maxRT=%s maxIG=%s | nearest site=%s -> compound=%s",
        source,
        #targets,
        #hashes,
        fmt_hm(max_rt),
        fmt_hm(max_ig),
        if sh then u32_hex(sh) else "none",
        if nearest_ch then u32_hex(nearest_ch) else "none"
    ))
    for _, line in target_lines do
        log_line(line)
    end
    if #targets > MAX_LOG_ENTRIES then
        log_line(string.format("  ... +%d more (see JSON)", #targets - MAX_LOG_ENTRIES))
    end

    if #targets > 0 then
        notify(string.format(
            "%d disbanded hideout(s) (max RT: %s, IG: %s). Press %s to reset.",
            #targets,
            fmt_hm(max_rt),
            fmt_hm(max_ig),
            CONFIG.reset_all_key_name
        ))
    else
        notify(string.format("0 disbanded hideout(s) found (%d scanned).", #hashes))
    end
    return report
end

local function reset_nearest(source: string): { [string]: any }?
    if not natives_ready() then
        log_line("natives unavailable")
        return nil
    end
    local c = read_clock()
    if c == nil then return nil end

    local sh, ch = resolve_nearest_hideout(nil)
    if sh == nil or ch == nil then
        log_line(string.format(
            "Reset Nearest (%s): no mapped hideout within %.0fm (site=%s)",
            source,
            CONFIG.nearest_radius_m,
            if sh then u32_hex(sh) else "none"
        ))
        notify(string.format("No hideout found within %.0fm.", CONFIG.nearest_radius_m))
        return nil
    end

    local res = reset_one_compound(ch, c)
    local report = {
        version = VERSION,
        source = source,
        game_timer = c.gt,
        base_sec = c.base,
        site = u32_hex(sh),
        result = res,
    }
    save("last_reset_nearest", report)

    log_line(string.format("Reset Nearest (%s): site=%s -> %s reactivated=%s", source, u32_hex(sh), res.hash, tostring(res.reactivated)))
    log_line(string.format("  BEFORE: %s", res.before_str))
    log_line(string.format("  AFTER : %s", res.after_str))

    if res.reactivated then
        notify("Nearest hideout reactivated! Move ~1-3 km away and return so the gang respawns.")
    else
        notify("Nearest hideout reset ran (check vise.log).")
    end
    return report
end

local function reset_all(source: string): { [string]: any }?
    if not natives_ready() then
        log_line("natives unavailable")
        return nil
    end
    local c = read_clock()
    if c == nil then return nil end

    local hashes, err = list_compounds()
    if hashes == nil then
        log_line("compound list failed: " .. tostring(err))
        notify("Compound list failed (see vise.log).")
        return nil
    end

    local results: { { [string]: any } } = {}
    local reactivated_count = 0
    for _, h in hashes do
        local s = read_state(h)
        if is_target(s, c) then
            local r = reset_one_compound(h, c)
            if r.reactivated then reactivated_count += 1 end
            table.insert(results, r)
        end
    end

    local report = {
        version = VERSION,
        source = source,
        game_timer = c.gt,
        base_sec = c.base,
        targeted = #results,
        reactivated = reactivated_count,
        results = results,
    }

    -- Never overwrite a useful saved reset report with an empty scan
    if #results > 0 then
        save("last_reset", report)
    end

    log_line(string.format("Reset All (%s): %d targeted, %d reactivated", source, #results, reactivated_count))
    for i = 1, math.min(#results, MAX_LOG_ENTRIES) do
        local r = results[i]
        log_line(string.format("  %s: %s -> %s", r.hash, r.before_str, r.after_str))
    end

    if #results == 0 then
        notify("No disbanded hideouts to reset.")
    else
        notify(string.format(
            "%d hideout(s) reactivated! Move ~1-3 km away and return so the gang respawns.",
            reactivated_count
        ))
    end
    return report
end

-- VISE runtime wiring (menu, hotkeys, lifecycle)
local v_rt = get_vise()
if type(v_rt) == "table" and type(v_rt.on_tick) == "function" then
    local ok_mb, MenuBridge = pcall(require, "menu_bridge")
    local bridge: any = nil
    if ok_mb and type(MenuBridge) == "table" and type(MenuBridge.new) == "function" then
        bridge = MenuBridge.new()
        local page = bridge:add_menu(
            "hideout_cooldown_reset",
            "Hideout Cooldown Reset",
            "Inspect and reactivate disbanded gang hideouts (compounds)"
        )
        page:add_action(
            "inspect",
            "Inspect Hideout Cooldowns (" .. CONFIG.inspect_key_name .. ")",
            "Read-only scan of disbanded hideouts, timers and nearest site",
            function()
                inspect("vise_menu")
            end
        )
        page:add_action(
            "reset_nearest",
            "Reset Nearest Hideout",
            string.format("Reactivates only the nearest hideout within %.0fm", CONFIG.nearest_radius_m),
            function()
                reset_nearest("vise_menu")
            end
        )
        page:add_action(
            "reset_all",
            "Reset All Disbanded Hideouts (" .. CONFIG.reset_all_key_name .. ")",
            "Runs the 5-step Rockstar reset on all disbanded / cooldown hideouts",
            function()
                reset_all("vise_menu")
            end
        )
        bridge:sync(true)
    end

    local key_down: { [number]: boolean } = {}
    local function key_pressed(vk: number): boolean
        local ok, down = pcall(v_rt.input.is_key_down, vk)
        local is_down = ok and down == true
        local was_down = key_down[vk] == true
        key_down[vk] = is_down
        return is_down and not was_down
    end

    local elapsed_ms = 0.0
    local last_action_ms = -1e9
    v_rt.on_tick(function(dt: number)
        elapsed_ms += (if type(dt) == "number" and dt > 0 then dt else 0.016) * 1000
        if bridge ~= nil then
            bridge:poll()
        end
        if type(v_rt.input) ~= "table" or type(v_rt.input.is_key_down) ~= "function" then return end
        local insp = key_pressed(CONFIG.inspect_key)
        local rst = key_pressed(CONFIG.reset_all_key)
        if (elapsed_ms - last_action_ms) < CONFIG.debounce_ms then return end
        if insp then
            last_action_ms = elapsed_ms
            inspect("hotkey_" .. CONFIG.inspect_key_name)
        elseif rst then
            last_action_ms = elapsed_ms
            reset_all("hotkey_" .. CONFIG.reset_all_key_name)
        end
    end)

    if type(v_rt.on_unload) == "function" then
        v_rt.on_unload(function(reason: string)
            log_line("Unloading (" .. tostring(reason) .. ")")
        end)
    end

    log_line(string.format(
        "Loaded v%s. %s = inspect, %s = reset all disbanded. Menu: Extensions -> Hideout Cooldown Reset.",
        VERSION,
        CONFIG.inspect_key_name,
        CONFIG.reset_all_key_name
    ))
end

return {
    VERSION = VERSION,
    _set_vise_for_tests = function(v: any) custom_vise = v end,
    CONFIG = CONFIG,
    fmt_hm = fmt_hm,
    u32_hex = u32_hex,
    valid_ptr = valid_ptr,
    list_compounds = list_compounds,
    read_clock = read_clock,
    read_state = read_state,
    rt_rem_sec = rt_rem_sec,
    rec_rem_sec = rec_rem_sec,
    rst_rem_sec = rst_rem_sec,
    is_target = is_target,
    clear_site_cache = clear_site_cache,
    ensure_site_cache = ensure_site_cache,
    resolve_nearest_hideout = resolve_nearest_hideout,
    reset_one_compound = reset_one_compound,
    inspect = inspect,
    reset_nearest = reset_nearest,
    reset_all = reset_all,
}
