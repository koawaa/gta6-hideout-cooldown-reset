--!strict
-- GTA VI Hideout Cooldown Reset v2.0.0 - VISE 0.9+ (GTA VI PC)
--
-- Inspect, customize, and reset "Gang temporarily disbanded" gang hideout cooldowns
-- (real-time cooldown + in-game timers + disbanded state flag bit 10).
--
-- Default Hotkeys (toggleable in VISE Settings, editable in CONFIG below):
--   PageUp   : Inspect cooling-down / disbanded hideouts (read-only)
--   PageDown : Reset all disbanded / cooling-down hideouts
--   VISE Menu: Insert -> Extensions & Custom Menus ->
--              - Hideout Cooldown Reset
--              - Hideout Reset: Active Cooldowns
--              - Hideout Reset: Settings
--
-- Safety:
--   - NEVER calls _RESET_COMPOUND_SYSTEM or _GET_ALL_FACTION_TERRITORIES.
--   - Every native call is wrapped in pcall.
--   - Dynamic discovery of all compounds (zero hardcoded hashes).

local VERSION = "2.0.0"

--------------------------------------------------------------------------------
-- CONFIGURATION (editable defaults)
--------------------------------------------------------------------------------
local CONFIG = {
    -- Windows virtual-key codes (VK) read via vise.input.is_key_down
    -- Examples: 0x21 = PageUp, 0x22 = PageDown, 0x23 = End, 0x24 = Home, 0x77 = F8
    inspect_key = 0x21,
    inspect_key_name = "PageUp",

    reset_all_key = 0x22,
    reset_all_key_name = "PageDown",

    -- Debounce delay between hotkey triggers (milliseconds)
    debounce_ms = 1000,

    -- Periodic scan interval when real-time auto-reset is enabled (milliseconds)
    auto_check_interval_ms = 5000,

    -- Search radius for nearest-hideout actions (meters)
    nearest_radius_m = 500.0,

    -- Verified Rockstar internal constants (do not change)
    disband_flag_bit = 10,
    reset_reason_hash = 0x77E1632D,
    log_prefix = "[HideoutReset]",
}

local ARRAY_DATA_OFF = 0x28
local META_SITE_HASH_OFF = 0x28
local MAX_COMPOUNDS = 256
local MAX_LOG_ENTRIES = 8
local ACTIVE_SLOT_COUNT = 8
local MIN_TIMER_MINUTES = 1
local MAX_TIMER_MINUTES = 1440
local MAX_I32 = 2147483647

local AUTO_RESET_PRESETS: { number } = { 5, 10, 15, 30, 60, 120 }
local GAME_COOLDOWN_PRESETS: { number } = { 5, 15, 30, 60, 360, 1440 }

export type Settings = {
    auto_reset_enabled: boolean,
    auto_reset_minutes: number,
    custom_game_cooldown_minutes: number,
    reset_loot_flags: boolean,
    hotkeys_enabled: boolean,
    silent_mode: boolean,
}

local DEFAULT_SETTINGS: Settings = {
    auto_reset_enabled = false,
    auto_reset_minutes = 15,
    custom_game_cooldown_minutes = 30,
    reset_loot_flags = true,
    hotkeys_enabled = true,
    silent_mode = false,
}

local settings: Settings = {
    auto_reset_enabled = DEFAULT_SETTINGS.auto_reset_enabled,
    auto_reset_minutes = DEFAULT_SETTINGS.auto_reset_minutes,
    custom_game_cooldown_minutes = DEFAULT_SETTINGS.custom_game_cooldown_minutes,
    reset_loot_flags = DEFAULT_SETTINGS.reset_loot_flags,
    hotkeys_enabled = DEFAULT_SETTINGS.hotkeys_enabled,
    silent_mode = DEFAULT_SETTINGS.silent_mode,
}

-- Map of compound hex hash ("0xXXXXXXXX") -> first_seen GET_GAME_TIMER (ms)
local auto_timers: { [string]: number } = {}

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

local function notify(msg: string, is_error: boolean?)
    if settings.silent_mode and is_error ~= true then
        return
    end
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

local function clamp_i32(v: number): number
    local n = math.floor(v)
    if n > MAX_I32 then return MAX_I32 end
    if n < 0 then return 0 end
    return n
end

local function clamp_minutes(v: any, fallback: number): number
    if type(v) ~= "number" or v ~= v or math.abs(v) >= 1e9 then
        return fallback
    end
    local rounded = math.floor(v + 0.5)
    if rounded < MIN_TIMER_MINUTES then return MIN_TIMER_MINUTES end
    if rounded > MAX_TIMER_MINUTES then return MAX_TIMER_MINUTES end
    return rounded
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

local function load_stored(key: string): any
    local v = get_vise()
    if type(v) ~= "table" or type(v.storage) ~= "table" or type(v.storage.get) ~= "function" then
        return nil
    end
    local ok, val = pcall(v.storage.get, key)
    if not ok then
        log_line("storage.get(" .. key .. ") failed: " .. tostring(val))
        return nil
    end
    return val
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

local function fmt_minutes(mins: number): string
    local m = clamp_minutes(mins, 1)
    if m == 1440 then
        return "24h (1d)"
    elseif m >= 60 and (m % 60 == 0) then
        return string.format("%dh", math.floor(m / 60))
    elseif m >= 60 then
        return string.format("%dh %dm", math.floor(m / 60), m % 60)
    else
        return string.format("%dm", m)
    end
end

--------------------------------------------------------------------------------
-- PERSISTENT SETTINGS
--------------------------------------------------------------------------------
local function sanitize_settings(raw: any): Settings
    local out: Settings = {
        auto_reset_enabled = DEFAULT_SETTINGS.auto_reset_enabled,
        auto_reset_minutes = DEFAULT_SETTINGS.auto_reset_minutes,
        custom_game_cooldown_minutes = DEFAULT_SETTINGS.custom_game_cooldown_minutes,
        reset_loot_flags = DEFAULT_SETTINGS.reset_loot_flags,
        hotkeys_enabled = DEFAULT_SETTINGS.hotkeys_enabled,
        silent_mode = DEFAULT_SETTINGS.silent_mode,
    }
    if type(raw) ~= "table" then
        return out
    end
    if type(raw.auto_reset_enabled) == "boolean" then
        out.auto_reset_enabled = raw.auto_reset_enabled
    end
    if raw.auto_reset_minutes ~= nil then
        out.auto_reset_minutes = clamp_minutes(raw.auto_reset_minutes, DEFAULT_SETTINGS.auto_reset_minutes)
    end
    if raw.custom_game_cooldown_minutes ~= nil then
        out.custom_game_cooldown_minutes = clamp_minutes(raw.custom_game_cooldown_minutes, DEFAULT_SETTINGS.custom_game_cooldown_minutes)
    end
    if type(raw.reset_loot_flags) == "boolean" then
        out.reset_loot_flags = raw.reset_loot_flags
    end
    if type(raw.hotkeys_enabled) == "boolean" then
        out.hotkeys_enabled = raw.hotkeys_enabled
    end
    if type(raw.silent_mode) == "boolean" then
        out.silent_mode = raw.silent_mode
    end
    return out
end

local function copy_settings(src: Settings): Settings
    return {
        auto_reset_enabled = src.auto_reset_enabled,
        auto_reset_minutes = src.auto_reset_minutes,
        custom_game_cooldown_minutes = src.custom_game_cooldown_minutes,
        reset_loot_flags = src.reset_loot_flags,
        hotkeys_enabled = src.hotkeys_enabled,
        silent_mode = src.silent_mode,
    }
end

local function get_settings(): Settings
    return copy_settings(settings)
end

local function save_settings()
    save("settings", copy_settings(settings))
end

local function load_settings(): Settings
    local raw = load_stored("settings")
    settings = sanitize_settings(raw)
    return get_settings()
end

local function update_setting(key: string, value: any): Settings
    local merged: { [string]: any } = copy_settings(settings) :: any
    merged[key] = value
    settings = sanitize_settings(merged)
    save_settings()
    return get_settings()
end

local function reset_settings(): Settings
    settings = copy_settings(DEFAULT_SETTINGS)
    save_settings()
    return get_settings()
end

local function cycle_preset(current: number, presets: { number }): number
    for i, p in ipairs(presets) do
        if p > current then
            return p
        end
    end
    return presets[1]
end

local function adjust_minutes(current: number, delta: number): number
    return clamp_minutes(current + delta, current)
end

local function clear_auto_timers(persist: boolean?)
    table.clear(auto_timers)
    if persist == true then
        save("auto_timers", {})
    end
end

local function get_auto_timers(): { [string]: number }
    local out: { [string]: number } = {}
    for k, v in auto_timers do
        out[k] = v
    end
    return out
end

local function load_auto_timers()
    table.clear(auto_timers)
    local raw = load_stored("auto_timers")
    if type(raw) ~= "table" then return end
    for k, v in raw do
        if type(k) == "string" and type(v) == "number" and v == v and v >= 0 and v <= MAX_I32 then
            auto_timers[k] = math.floor(v)
        end
    end
end

local function clear_auto_timer_for(hash: number)
    local key = u32_hex(hash)
    if auto_timers[key] ~= nil then
        auto_timers[key] = nil
        save("auto_timers", get_auto_timers())
    end
end

--------------------------------------------------------------------------------
-- COMPOUND DISCOVERY & STATE READING
--------------------------------------------------------------------------------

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

export type Clock = { gt: number, base: number }

local function read_clock(): Clock?
    local ok_gt, gt = safe_native("MISC::GET_GAME_TIMER", "->i32")
    local ok_b, base = safe_native("CLOCK::_GET_SECONDS_SINCE_BASE_YEAR", "->i32")
    if not ok_gt or not ok_b or type(gt) ~= "number" or type(base) ~= "number" then
        log_line("clock read failed: gt=" .. tostring(gt) .. " base=" .. tostring(base))
        return nil
    end
    return { gt = gt, base = base }
end

export type CompoundState = {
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

--------------------------------------------------------------------------------
-- RESET & CUSTOM GAME COOLDOWN OPERATIONS
--------------------------------------------------------------------------------

-- Verified 5-step Rockstar compound reactivation sequence
-- When reset_loot_flags is false (or overridden false), step 4 is skipped (gang-only reset).
local function reset_one_compound(hash: number, c: Clock, reset_loot_override: boolean?): { [string]: any }
    local before = read_state(hash)
    local calls: { [string]: string } = {}
    local should_reset_loot = if reset_loot_override ~= nil then reset_loot_override else settings.reset_loot_flags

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

    -- 4. Clear looted flags if enabled (u32,u8-> with u32,i32-> fallback for VISE signature parser)
    if should_reset_loot then
        local ok4, e4 = safe_native("MISC::_SET_LOOTED_FLAGS_OF_COMPOUND", "u32,u8->", hash, 0)
        if ok4 then
            calls.loot = "ok(u8)"
        else
            local ok4b, e4b = safe_native("MISC::_SET_LOOTED_FLAGS_OF_COMPOUND", "u32,i32->", hash, 0)
            calls.loot = if ok4b then "ok(i32)" else (tostring(e4) .. " / " .. tostring(e4b))
        end
    else
        calls.loot = "skip(gang_only)"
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
        reset_loot_flags = should_reset_loot,
        before = state_json(before, c),
        after = state_json(after, c),
        before_str = fmt_state(before, c),
        after_str = fmt_state(after, c),
        calls = calls,
        reactivated = reactivated,
    }
end

-- Rewrite a compound's native real-time and in-game cooldown timers to a custom duration (minutes)
local function set_cooldown_one_compound(hash: number, c: Clock, minutes: number): { [string]: any }
    local mins = clamp_minutes(minutes, settings.custom_game_cooldown_minutes)
    local sec = mins * 60
    local target_cd_exp = clamp_i32(c.gt + sec * 1000)
    local target_ig_exp = clamp_i32(c.base + sec)

    local before = read_state(hash)
    local calls: { [string]: string } = {}

    local ok1, e1 = safe_native("MISC::_SET_COOLDOWN_EXPIRY_TIME", "u32,i32->", hash, target_cd_exp)
    calls.cd = if ok1 then "ok" else tostring(e1)

    local ok2, e2 = safe_native("MISC::_SET_RECOVERY_TIME_OF_COMPOUND", "u32,i32->", hash, target_ig_exp)
    calls.rec = if ok2 then "ok" else tostring(e2)

    if before.rst ~= nil and (before.rst :: number) > 0 then
        local ok3, e3 = safe_native("MISC::_SET_SCHEDULED_RESET_TIME_OF_COMPOUND", "u32,i32->", hash, target_ig_exp)
        calls.rst = if ok3 then "ok" else tostring(e3)
    else
        calls.rst = "skip"
    end

    local after = read_state(hash)
    return {
        hash = u32_hex(hash),
        minutes = mins,
        target_cd_exp = target_cd_exp,
        target_ig_exp = target_ig_exp,
        before = state_json(before, c),
        after = state_json(after, c),
        before_str = fmt_state(before, c),
        after_str = fmt_state(after, c),
        calls = calls,
        updated = ok1 and ok2,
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

export type DisbandedEntry = {
    hash_num: number,
    hash: string,
    is_nearest: boolean,
    rt_sec: number,
    ig_sec: number,
    auto_rem_sec: number?,
    state: CompoundState,
}

local function get_disbanded_list(): ({ DisbandedEntry }?, string?)
    if not natives_ready() then
        return nil, "natives unavailable"
    end
    local c = read_clock()
    if c == nil then return nil, "clock read failed" end

    local hashes, err = list_compounds()
    if hashes == nil then
        return nil, err or "compound list failed"
    end

    local _sh, nearest_ch = resolve_nearest_hideout(hashes)
    local out: { DisbandedEntry } = {}
    local delay_sec = settings.auto_reset_minutes * 60

    for _, h in hashes do
        local s = read_state(h)
        if is_target(s, c) then
            local hex = u32_hex(h)
            local auto_rem: number? = nil
            if settings.auto_reset_enabled then
                local seen = auto_timers[hex]
                if seen ~= nil and c.gt >= seen then
                    local elapsed = math.floor((c.gt - seen) / 1000)
                    auto_rem = math.max(0, delay_sec - elapsed)
                else
                    auto_rem = delay_sec
                end
            end
            table.insert(out, {
                hash_num = h,
                hash = hex,
                is_nearest = (nearest_ch == h),
                rt_sec = rt_rem_sec(s, c),
                ig_sec = math.max(rec_rem_sec(s, c), rst_rem_sec(s, c)),
                auto_rem_sec = auto_rem,
                state = s,
            })
        end
    end

    table.sort(out, function(a: DisbandedEntry, b: DisbandedEntry): boolean
        if a.is_nearest ~= b.is_nearest then
            return a.is_nearest
        end
        local a_max = math.max(a.rt_sec, a.ig_sec)
        local b_max = math.max(b.rt_sec, b.ig_sec)
        if a_max ~= b_max then
            return a_max > b_max
        end
        return a.hash < b.hash
    end)

    return out, nil
end

local function format_slot_label(index: number, entry: DisbandedEntry?): string
    if entry == nil then
        return string.format("#%d (Empty slot)", index)
    end
    local tag = if entry.is_nearest then " [NEAR]" else ""
    local game_sec = math.max(entry.rt_sec, entry.ig_sec)
    local timer_part = if entry.auto_rem_sec ~= nil
        then string.format("CD %s | Auto %s", fmt_hm(game_sec), fmt_hm(entry.auto_rem_sec))
        else string.format("CD %s", fmt_hm(game_sec))
    return string.format("#%d Reset %s%s (%s)", index, entry.hash, tag, timer_part)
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
        notify("Compound list failed (see vise.log).", true)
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

local function reset_compound_by_hash(hash: number, source: string): { [string]: any }?
    if not natives_ready() then
        log_line("natives unavailable")
        return nil
    end
    local c = read_clock()
    if c == nil then return nil end

    local res = reset_one_compound(hash, c)
    if res.reactivated then
        clear_auto_timer_for(hash)
    end

    local report = {
        version = VERSION,
        source = source,
        game_timer = c.gt,
        base_sec = c.base,
        result = res,
    }
    save("last_reset_single", report)

    log_line(string.format("Reset Single (%s): %s reactivated=%s loot=%s", source, res.hash, tostring(res.reactivated), tostring(res.calls.loot)))
    log_line(string.format("  BEFORE: %s", res.before_str))
    log_line(string.format("  AFTER : %s", res.after_str))

    if res.reactivated then
        notify(string.format("Hideout %s reactivated! Move ~1-3 km away and return.", res.hash))
    else
        notify(string.format("Reset ran for %s (check vise.log).", res.hash))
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
    if res.reactivated then
        clear_auto_timer_for(ch)
    end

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
        notify("Compound list failed (see vise.log).", true)
        return nil
    end

    local results: { { [string]: any } } = {}
    local reactivated_count = 0
    local timers_changed = false
    for _, h in hashes do
        local s = read_state(h)
        if is_target(s, c) then
            local r = reset_one_compound(h, c)
            if r.reactivated then
                reactivated_count += 1
                local key = u32_hex(h)
                if auto_timers[key] ~= nil then
                    auto_timers[key] = nil
                    timers_changed = true
                end
            end
            table.insert(results, r)
        end
    end

    if timers_changed then
        save("auto_timers", get_auto_timers())
    end

    local report = {
        version = VERSION,
        source = source,
        game_timer = c.gt,
        base_sec = c.base,
        targeted = #results,
        reactivated = reactivated_count,
        reset_loot_flags = settings.reset_loot_flags,
        results = results,
    }

    -- Never overwrite a useful saved reset report with an empty scan
    if #results > 0 then
        save("last_reset", report)
    end

    log_line(string.format("Reset All (%s): %d targeted, %d reactivated (loot=%s)", source, #results, reactivated_count, tostring(settings.reset_loot_flags)))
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

local function set_cooldown_nearest(source: string, minutes_override: number?): { [string]: any }?
    if not natives_ready() then
        log_line("natives unavailable")
        return nil
    end
    local c = read_clock()
    if c == nil then return nil end

    local sh, ch = resolve_nearest_hideout(nil)
    if sh == nil or ch == nil then
        log_line(string.format(
            "Set Nearest Cooldown (%s): no mapped hideout within %.0fm (site=%s)",
            source,
            CONFIG.nearest_radius_m,
            if sh then u32_hex(sh) else "none"
        ))
        notify(string.format("No hideout found within %.0fm.", CONFIG.nearest_radius_m))
        return nil
    end

    local mins = clamp_minutes(minutes_override or settings.custom_game_cooldown_minutes, settings.custom_game_cooldown_minutes)
    local res = set_cooldown_one_compound(ch, c, mins)
    local report = {
        version = VERSION,
        source = source,
        game_timer = c.gt,
        base_sec = c.base,
        site = u32_hex(sh),
        minutes = mins,
        result = res,
    }
    save("last_set_cooldown_nearest", report)

    log_line(string.format("Set Nearest Cooldown (%s): %s -> %s updated=%s", source, res.hash, fmt_minutes(mins), tostring(res.updated)))
    log_line(string.format("  BEFORE: %s", res.before_str))
    log_line(string.format("  AFTER : %s", res.after_str))

    if res.updated then
        notify(string.format("Nearest hideout (%s) cooldown set to %s.", res.hash, fmt_minutes(mins)))
    else
        notify("Nearest hideout cooldown update failed (check vise.log).", true)
    end
    return report
end

local function set_cooldown_all(source: string, minutes_override: number?): { [string]: any }?
    if not natives_ready() then
        log_line("natives unavailable")
        return nil
    end
    local c = read_clock()
    if c == nil then return nil end

    local hashes, err = list_compounds()
    if hashes == nil then
        log_line("compound list failed: " .. tostring(err))
        notify("Compound list failed (see vise.log).", true)
        return nil
    end

    local mins = clamp_minutes(minutes_override or settings.custom_game_cooldown_minutes, settings.custom_game_cooldown_minutes)
    local results: { { [string]: any } } = {}
    local updated_count = 0

    for _, h in hashes do
        local s = read_state(h)
        if is_target(s, c) then
            local r = set_cooldown_one_compound(h, c, mins)
            if r.updated then updated_count += 1 end
            table.insert(results, r)
        end
    end

    local report = {
        version = VERSION,
        source = source,
        game_timer = c.gt,
        base_sec = c.base,
        minutes = mins,
        targeted = #results,
        updated = updated_count,
        results = results,
    }

    if #results > 0 then
        save("last_set_cooldown_all", report)
    end

    log_line(string.format("Set All Cooldown (%s): %d targeted, %d updated -> %s", source, #results, updated_count, fmt_minutes(mins)))
    for i = 1, math.min(#results, MAX_LOG_ENTRIES) do
        local r = results[i]
        log_line(string.format("  %s: %s -> %s", r.hash, r.before_str, r.after_str))
    end

    if #results == 0 then
        notify("No disbanded hideouts to update.")
    else
        notify(string.format("%d hideout(s) cooldown set to %s.", updated_count, fmt_minutes(mins)))
    end
    return report
end

--------------------------------------------------------------------------------
-- REAL-TIME AUTO-RESET TIMER
--------------------------------------------------------------------------------
local function tick_auto_reset(source: string?): { [string]: any }?
    if not settings.auto_reset_enabled then
        return nil
    end
    if not natives_ready() then
        return nil
    end
    local c = read_clock()
    if c == nil then return nil end

    local hashes, err = list_compounds()
    if hashes == nil then
        log_line("auto-reset scan failed: " .. tostring(err))
        return nil
    end

    local delay_sec = settings.auto_reset_minutes * 60
    local active_keys: { [string]: boolean } = {}
    local results: { { [string]: any } } = {}
    local reactivated_count = 0
    local timers_dirty = false

    for _, h in hashes do
        local key = u32_hex(h)
        active_keys[key] = true
        local s = read_state(h)
        if is_target(s, c) then
            local seen_gt = auto_timers[key]
            if seen_gt == nil or c.gt < seen_gt then
                auto_timers[key] = c.gt
                timers_dirty = true
                log_line(string.format("Auto-reset tracking %s (delay %s)", key, fmt_minutes(settings.auto_reset_minutes)))
            else
                local elapsed_sec = math.floor((c.gt - seen_gt) / 1000)
                if elapsed_sec >= delay_sec then
                    local r = reset_one_compound(h, c)
                    if r.reactivated then
                        reactivated_count += 1
                        auto_timers[key] = nil
                        timers_dirty = true
                    end
                    table.insert(results, r)
                end
            end
        elseif auto_timers[key] ~= nil then
            auto_timers[key] = nil
            timers_dirty = true
        end
    end

    -- Prune any stale keys not present in the current compound list
    for k in auto_timers do
        if not active_keys[k] then
            auto_timers[k] = nil
            timers_dirty = true
        end
    end

    if timers_dirty then
        save("auto_timers", get_auto_timers())
    end

    if #results == 0 then
        return nil
    end

    local src = source or "auto_reset_timer"
    local report = {
        version = VERSION,
        source = src,
        game_timer = c.gt,
        base_sec = c.base,
        delay_minutes = settings.auto_reset_minutes,
        targeted = #results,
        reactivated = reactivated_count,
        results = results,
    }
    save("last_auto_reset", report)

    log_line(string.format("Auto-Reset (%s): %d/%d reactivated after %s", src, reactivated_count, #results, fmt_minutes(settings.auto_reset_minutes)))
    for i = 1, math.min(#results, MAX_LOG_ENTRIES) do
        local r = results[i]
        log_line(string.format("  %s: %s -> %s", r.hash, r.before_str, r.after_str))
    end

    notify(string.format("Auto-reset reactivated %d hideout(s) after %s.", reactivated_count, fmt_minutes(settings.auto_reset_minutes)))
    return report
end

--------------------------------------------------------------------------------
-- HOTKEY HELPER (testable)
--------------------------------------------------------------------------------
local key_down: { [number]: boolean } = {}
local last_hotkey_ms = -1e9

local function reset_hotkey_state()
    table.clear(key_down)
    last_hotkey_ms = -1e9
end

local function poll_hotkeys(elapsed_ms: number): string?
    local v = get_vise()
    if type(v) ~= "table" or type(v.input) ~= "table" or type(v.input.is_key_down) ~= "function" then
        return nil
    end
    if not settings.hotkeys_enabled then
        table.clear(key_down)
        return nil
    end

    local function key_pressed(vk: number): boolean
        local ok, down = pcall(v.input.is_key_down, vk)
        local is_down = ok and down == true
        local was_down = key_down[vk] == true
        key_down[vk] = is_down
        return is_down and not was_down
    end

    local insp = key_pressed(CONFIG.inspect_key)
    local rst = key_pressed(CONFIG.reset_all_key)
    if (elapsed_ms - last_hotkey_ms) < CONFIG.debounce_ms then
        return nil
    end
    if insp then
        last_hotkey_ms = elapsed_ms
        inspect("hotkey_" .. CONFIG.inspect_key_name)
        return "inspect"
    elseif rst then
        last_hotkey_ms = elapsed_ms
        reset_all("hotkey_" .. CONFIG.reset_all_key_name)
        return "reset_all"
    end
    return nil
end

--------------------------------------------------------------------------------
-- VISE RUNTIME WIRING (3 menu pages, hotkeys, periodic auto-reset, lifecycle)
--------------------------------------------------------------------------------
local v_rt = get_vise()
if type(v_rt) == "table" and type(v_rt.on_tick) == "function" then
    load_settings()
    load_auto_timers()

    local ok_mb, MenuBridge = pcall(require, "menu_bridge")
    local bridge: any = nil
    local main_page: any = nil
    local active_page: any = nil
    local settings_page: any = nil
    local active_slots: { [number]: DisbandedEntry? } = {}

    local function sync_menu_labels()
        if bridge == nil then return end
        if main_page ~= nil then
            main_page:set_label("set_cd_nearest", "Set Nearest Cooldown: " .. fmt_minutes(settings.custom_game_cooldown_minutes))
            main_page:set_label("set_cd_all", "Set All Disbanded Cooldown: " .. fmt_minutes(settings.custom_game_cooldown_minutes))
        end
        if settings_page ~= nil then
            settings_page:set_toggle("auto_reset_enabled", settings.auto_reset_enabled)
            settings_page:set_label("auto_delay_preset", "Auto-Reset Delay: " .. fmt_minutes(settings.auto_reset_minutes) .. " (Next Preset)")
            settings_page:set_label("game_cd_preset", "Game Cooldown: " .. fmt_minutes(settings.custom_game_cooldown_minutes) .. " (Next Preset)")
            settings_page:set_toggle("reset_loot_flags", settings.reset_loot_flags)
            settings_page:set_toggle("hotkeys_enabled", settings.hotkeys_enabled)
            settings_page:set_toggle("silent_mode", settings.silent_mode)
        end
        bridge:sync()
    end

    local function refresh_active_menu(notify_user: boolean?)
        if active_page == nil or bridge == nil then return end
        local list, err = get_disbanded_list()
        if list == nil then
            if notify_user then
                notify("Could not scan hideouts (" .. tostring(err) .. ").", true)
            end
            return
        end
        local count = #list
        local suffix = if count > ACTIVE_SLOT_COUNT then string.format("%d found, top %d shown", count, ACTIVE_SLOT_COUNT) else string.format("%d found", count)
        active_page:set_label("refresh_active", "Refresh Active Hideouts (" .. suffix .. ")")
        for i = 1, ACTIVE_SLOT_COUNT do
            local entry = list[i]
            active_slots[i] = entry
            active_page:set_label("slot_" .. tostring(i), format_slot_label(i, entry))
        end
        bridge:sync()
        if notify_user then
            notify(string.format("Active cooldowns refreshed: %d disbanded hideout(s).", count))
        end
    end

    if ok_mb and type(MenuBridge) == "table" and type(MenuBridge.new) == "function" then
        bridge = MenuBridge.new()

        -- Page 1: Main Actions
        main_page = bridge:add_menu(
            "hideout_cooldown_reset",
            "Hideout Cooldown Reset",
            "Inspect, shorten, and reactivate disbanded gang hideouts"
        )
        main_page:add_action(
            "inspect",
            "Inspect Hideout Cooldowns (" .. CONFIG.inspect_key_name .. ")",
            "Read-only scan of disbanded hideouts, timers, and nearest site",
            function()
                inspect("vise_menu")
                refresh_active_menu(false)
            end
        )
        main_page:add_action(
            "reset_nearest",
            "Reset Nearest Hideout",
            string.format("Instant reset of the nearest hideout within %.0fm", CONFIG.nearest_radius_m),
            function()
                reset_nearest("vise_menu")
                refresh_active_menu(false)
            end
        )
        main_page:add_action(
            "reset_all",
            "Reset All Disbanded Hideouts (" .. CONFIG.reset_all_key_name .. ")",
            "Instant reset of all disbanded / cooling-down hideouts",
            function()
                reset_all("vise_menu")
                refresh_active_menu(false)
            end
        )
        main_page:add_action(
            "set_cd_nearest",
            "Set Nearest Cooldown: " .. fmt_minutes(settings.custom_game_cooldown_minutes),
            "Rewrite the nearest hideout's game cooldown timer (configure duration in Settings)",
            function()
                set_cooldown_nearest("vise_menu")
                refresh_active_menu(false)
            end
        )
        main_page:add_action(
            "set_cd_all",
            "Set All Disbanded Cooldown: " .. fmt_minutes(settings.custom_game_cooldown_minutes),
            "Rewrite all disbanded hideouts' game cooldown timers (configure duration in Settings)",
            function()
                set_cooldown_all("vise_menu")
                refresh_active_menu(false)
            end
        )

        -- Page 2: Active Disbanded Hideouts (per-hideout reset)
        active_page = bridge:add_menu(
            "hideout_cooldown_active",
            "Hideout Reset: Active Cooldowns",
            "Select Refresh to list disbanded hideouts, then click any slot to reset just that one"
        )
        active_page:add_action(
            "refresh_active",
            "Refresh Active Hideouts (click to scan)",
            "Scan all compounds and populate the per-hideout reset slots below",
            function()
                refresh_active_menu(true)
            end
        )
        for i = 1, ACTIVE_SLOT_COUNT do
            local slot_idx = i
            active_page:add_action(
                "slot_" .. tostring(slot_idx),
                format_slot_label(slot_idx, nil),
                "Reset this specific disbanded hideout on demand",
                function()
                    local entry = active_slots[slot_idx]
                    if entry == nil then
                        notify("Empty slot. Select Refresh Active Hideouts first.")
                        return
                    end
                    reset_compound_by_hash(entry.hash_num, "vise_menu_slot_" .. tostring(slot_idx))
                    refresh_active_menu(false)
                end
            )
        end

        -- Page 3: Persistent Settings & Timers
        settings_page = bridge:add_menu(
            "hideout_cooldown_settings",
            "Hideout Reset: Settings",
            "Configure auto-reset timer, custom game cooldown, loot flags, hotkeys, and silent mode"
        )
        settings_page:add_toggle(
            "auto_reset_enabled",
            "Auto-Reset Timer (Real-Time)",
            "Automatically reactivate disbanded hideouts after your custom real-time delay",
            settings.auto_reset_enabled,
            function(on: boolean)
                update_setting("auto_reset_enabled", on)
                log_line("Setting auto_reset_enabled=" .. tostring(on))
                notify(if on then ("Auto-reset ON (" .. fmt_minutes(settings.auto_reset_minutes) .. ").") else "Auto-reset OFF.")
                refresh_active_menu(false)
            end
        )
        settings_page:add_action(
            "auto_delay_preset",
            "Auto-Reset Delay: " .. fmt_minutes(settings.auto_reset_minutes) .. " (Next Preset)",
            "Cycle auto-reset delay presets: 5m, 10m, 15m, 30m, 1h, 2h",
            function()
                local next_val = cycle_preset(settings.auto_reset_minutes, AUTO_RESET_PRESETS)
                update_setting("auto_reset_minutes", next_val)
                sync_menu_labels()
                notify("Auto-reset delay set to " .. fmt_minutes(settings.auto_reset_minutes) .. ".")
            end
        )
        settings_page:add_action(
            "auto_delay_minus",
            "Auto-Reset Delay: -5m",
            "Decrease real-time auto-reset delay by 5 minutes (min 1m)",
            function()
                update_setting("auto_reset_minutes", adjust_minutes(settings.auto_reset_minutes, -5))
                sync_menu_labels()
            end
        )
        settings_page:add_action(
            "auto_delay_plus",
            "Auto-Reset Delay: +5m",
            "Increase real-time auto-reset delay by 5 minutes (max 24h)",
            function()
                update_setting("auto_reset_minutes", adjust_minutes(settings.auto_reset_minutes, 5))
                sync_menu_labels()
            end
        )
        settings_page:add_action(
            "game_cd_preset",
            "Game Cooldown: " .. fmt_minutes(settings.custom_game_cooldown_minutes) .. " (Next Preset)",
            "Cycle custom game cooldown presets: 5m, 15m, 30m, 1h, 6h, 24h (1d)",
            function()
                local next_val = cycle_preset(settings.custom_game_cooldown_minutes, GAME_COOLDOWN_PRESETS)
                update_setting("custom_game_cooldown_minutes", next_val)
                sync_menu_labels()
                notify("Custom game cooldown set to " .. fmt_minutes(settings.custom_game_cooldown_minutes) .. ".")
            end
        )
        settings_page:add_action(
            "game_cd_minus",
            "Game Cooldown: -5m",
            "Decrease custom game cooldown duration by 5 minutes (min 1m)",
            function()
                update_setting("custom_game_cooldown_minutes", adjust_minutes(settings.custom_game_cooldown_minutes, -5))
                sync_menu_labels()
            end
        )
        settings_page:add_action(
            "game_cd_plus",
            "Game Cooldown: +5m",
            "Increase custom game cooldown duration by 5 minutes (max 24h)",
            function()
                update_setting("custom_game_cooldown_minutes", adjust_minutes(settings.custom_game_cooldown_minutes, 5))
                sync_menu_labels()
            end
        )
        settings_page:add_toggle(
            "reset_loot_flags",
            "Reset Loot Flags (OFF = Gang Only)",
            "When ON, resets also clear compound loot flags; when OFF, only the gang & timers reset",
            settings.reset_loot_flags,
            function(on: boolean)
                update_setting("reset_loot_flags", on)
                log_line("Setting reset_loot_flags=" .. tostring(on))
                notify(if on then "Reset mode: Gang + Loot flags." else "Reset mode: Gang only (loot flags preserved).")
            end
        )
        settings_page:add_toggle(
            "hotkeys_enabled",
            "Enable Hotkeys (" .. CONFIG.inspect_key_name .. " / " .. CONFIG.reset_all_key_name .. ")",
            "Toggle keyboard hotkeys on or off without editing the script",
            settings.hotkeys_enabled,
            function(on: boolean)
                update_setting("hotkeys_enabled", on)
                log_line("Setting hotkeys_enabled=" .. tostring(on))
                notify(if on then "Hotkeys enabled." else "Hotkeys disabled.")
            end
        )
        settings_page:add_toggle(
            "silent_mode",
            "Silent Mode (Hide Popups)",
            "Suppress non-error in-game notifications (all actions are still logged to vise.log)",
            settings.silent_mode,
            function(on: boolean)
                update_setting("silent_mode", on)
                log_line("Setting silent_mode=" .. tostring(on))
                if not on then
                    notify("Silent mode disabled.")
                end
            end
        )
        settings_page:add_action(
            "reset_defaults",
            "Reset Settings to Defaults",
            "Restore all Hideout Cooldown Reset settings to their default values",
            function()
                reset_settings()
                sync_menu_labels()
                log_line("Settings reset to defaults")
                notify("Settings restored to defaults.")
            end
        )

        bridge:sync(true)
    end

    local elapsed_ms = 0.0
    local last_auto_check_ms = 0.0
    v_rt.on_tick(function(dt: number)
        elapsed_ms += (if type(dt) == "number" and dt > 0 then dt else 0.016) * 1000
        if bridge ~= nil then
            bridge:poll()
        end

        if settings.auto_reset_enabled and (elapsed_ms - last_auto_check_ms) >= CONFIG.auto_check_interval_ms then
            last_auto_check_ms = elapsed_ms
            local auto_report = tick_auto_reset("auto_reset_timer")
            if auto_report ~= nil then
                refresh_active_menu(false)
            end
        end

        local fired = poll_hotkeys(elapsed_ms)
        if fired ~= nil then
            refresh_active_menu(false)
        end
    end)

    if type(v_rt.on_unload) == "function" then
        v_rt.on_unload(function(reason: string)
            log_line("Unloading (" .. tostring(reason) .. ")")
        end)
    end

    log_line(string.format(
        "Loaded v%s. %s=inspect, %s=reset all | auto=%s(%s) gameCD=%s loot=%s hotkeys=%s silent=%s",
        VERSION,
        CONFIG.inspect_key_name,
        CONFIG.reset_all_key_name,
        tostring(settings.auto_reset_enabled),
        fmt_minutes(settings.auto_reset_minutes),
        fmt_minutes(settings.custom_game_cooldown_minutes),
        tostring(settings.reset_loot_flags),
        tostring(settings.hotkeys_enabled),
        tostring(settings.silent_mode)
    ))
end

return {
    VERSION = VERSION,
    _set_vise_for_tests = function(v: any) custom_vise = v end,
    CONFIG = CONFIG,
    DEFAULT_SETTINGS = DEFAULT_SETTINGS,
    AUTO_RESET_PRESETS = AUTO_RESET_PRESETS,
    GAME_COOLDOWN_PRESETS = GAME_COOLDOWN_PRESETS,
    ACTIVE_SLOT_COUNT = ACTIVE_SLOT_COUNT,
    fmt_hm = fmt_hm,
    fmt_minutes = fmt_minutes,
    u32_hex = u32_hex,
    valid_ptr = valid_ptr,
    clamp_i32 = clamp_i32,
    sanitize_settings = sanitize_settings,
    get_settings = get_settings,
    load_settings = load_settings,
    save_settings = save_settings,
    update_setting = update_setting,
    reset_settings = reset_settings,
    cycle_preset = cycle_preset,
    adjust_minutes = adjust_minutes,
    get_auto_timers = get_auto_timers,
    clear_auto_timers = clear_auto_timers,
    load_auto_timers = load_auto_timers,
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
    set_cooldown_one_compound = set_cooldown_one_compound,
    get_disbanded_list = get_disbanded_list,
    format_slot_label = format_slot_label,
    inspect = inspect,
    reset_compound_by_hash = reset_compound_by_hash,
    reset_nearest = reset_nearest,
    reset_all = reset_all,
    set_cooldown_nearest = set_cooldown_nearest,
    set_cooldown_all = set_cooldown_all,
    tick_auto_reset = tick_auto_reset,
    reset_hotkey_state = reset_hotkey_state,
    poll_hotkeys = poll_hotkeys,
}
