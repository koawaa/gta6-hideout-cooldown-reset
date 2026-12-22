--!strict
-- Automated test suite for scripts/hideout_cooldown_reset.luau
-- Runs under standard Luau CLI (luau tests/test_hideout_reset.luau) with a mocked VISE runtime.

local passed = 0
local failed = 0

local function assert_eq(actual: any, expected: any, msg: string)
    if actual ~= expected then
        error(string.format("%s: expected %s, got %s", msg, tostring(expected), tostring(actual)), 2)
    end
end

local function assert_true(cond: any, msg: string)
    if not cond then
        error(msg .. ": expected truthy value, got " .. tostring(cond), 2)
    end
end

local function test(name: string, fn: () -> ())
    local ok, err = pcall(fn)
    if ok then
        passed += 1
        print("[PASS] " .. name)
    else
        failed += 1
        print("[FAIL] " .. name .. " -> " .. tostring(err))
    end
end

-- Mock VISE runtime state (reconfigured per test)
type MockCompound = {
    bit10: boolean,
    rec: number,
    rst: number,
    looted: boolean,
    cd_found: boolean,
    cd_exp: number,
    site_hash: number,
}

local state = {
    gt = 1000000,
    base = 3000000,
    compounds = {} :: { [number]: MockCompound },
    compound_order = {} :: { number },
    territory_ptr = "0x00007FF012340000" :: any,
    elem_size = 4,
    declared_count = nil :: number?,
    nearest_site = 0,
    loaded_site = 0,
    player_pos = { 100.0, 200.0, 30.0 },
    u8_fails = false,
    throw_on_native = {} :: { [string]: boolean },
    native_calls = {} :: { { name: string, sig: string, args: { any } } },
    storage = {} :: { [string]: any },
    notices = {} :: { string },
    logs = {} :: { string },
    keys_down = {} :: { [number]: boolean },
}

local function reset_mock()
    state.gt = 1000000
    state.base = 3000000
    state.compounds = {}
    state.compound_order = {}
    state.territory_ptr = "0x00007FF012340000"
    state.elem_size = 4
    state.declared_count = nil
    state.nearest_site = 0
    state.loaded_site = 0
    state.player_pos = { 100.0, 200.0, 30.0 }
    state.u8_fails = false
    state.throw_on_native = {}
    state.native_calls = {}
    state.storage = {}
    state.notices = {}
    state.logs = {}
    state.keys_down = {}
end

local function add_compound(hash: number, c: MockCompound)
    state.compounds[hash] = c
    table.insert(state.compound_order, hash)
end

local function count_calls(name: string): number
    local n = 0
    for _, call in state.native_calls do
        if call.name == name then n += 1 end
    end
    return n
end

-- Install mock global vise before requiring the mod
local mock_vise: any = {
    log = function(msg: string)
        table.insert(state.logs, msg)
    end,
    gameui = {
        available = function() return true end,
        notice = function(_kind: string, _title: string, msg: string)
            table.insert(state.notices, msg)
        end,
    },
    storage = {
        get = function(k: string)
            return state.storage[k]
        end,
        set = function(k: string, v: any)
            state.storage[k] = v
            return true
        end,
    },
    input = {
        is_key_down = function(vk: number)
            return state.keys_down[vk] == true
        end,
    },
    memory = {
        read = function(ptr: string, size: number)
            assert_eq(ptr, state.territory_ptr, "memory.read ptr")
            local buf = buffer.create(size)
            local cnt = if state.declared_count ~= nil then state.declared_count else #state.compound_order
            if size >= 0x28 then
                buffer.writeu32(buf, 0x08, cnt)
                buffer.writeu32(buf, 0x10, state.elem_size)
            end
            local esz = if state.elem_size == 0 then 4 else state.elem_size
            if size > 0x28 and esz >= 4 then
                local max_n = math.floor((size - 0x28) / esz)
                for i = 0, max_n - 1 do
                    local h = state.compound_order[i + 1] or (0x10000000 + i)
                    buffer.writeu32(buf, 0x28 + i * esz, h)
                end
            end
            return buf
        end,
    },
    native = {
        available = function() return true end,
        handle_valid = function(h: any) return type(h) == "number" and h > 0 end,
        call = function(name: string, sig: string, ...: any): ...any
            local args = { ... }
            table.insert(state.native_calls, { name = name, sig = sig, args = args })

            -- Safety invariant: NEVER call dangerous natives
            if name == "MISC::_RESET_COMPOUND_SYSTEM" or name == "MISC::_GET_ALL_FACTION_TERRITORIES" then
                error("FORBIDDEN NATIVE CALLED: " .. name)
            end
            if state.throw_on_native[name] then
                error("Simulated native throw: " .. name)
            end

            if name == "MISC::_GET_ALL_TERRITORY_DATA" then
                return state.territory_ptr
            elseif name == "MISC::GET_GAME_TIMER" then
                return state.gt
            elseif name == "CLOCK::_GET_SECONDS_SINCE_BASE_YEAR" then
                return state.base
            elseif name == "PLAYER::PLAYER_PED_ID" then
                return 42
            elseif name == "ENTITY::GET_ENTITY_COORDS" then
                return state.player_pos[1], state.player_pos[2], state.player_pos[3]
            elseif name == "SCRIPT::_GET_NEAREST_ROBBERY_SITE" then
                return state.nearest_site
            elseif name == "SCRIPT::_GET_LOADED_ROBBERY_SITE_COUNT" then
                return if state.loaded_site ~= 0 then 1 else 0
            elseif name == "SCRIPT::_GET_LOADED_ROBBERY_SITE_INFO" then
                local sbuf = args[2]
                buffer.writeu32(sbuf, 0x18, state.loaded_site)
                return state.loaded_site ~= 0
            elseif name == "MISC::_GET_METADATA_OF_COMPOUND" then
                local ch = args[1]
                local buf = args[2]
                local c = state.compounds[ch]
                if c and c.site_hash ~= 0 then
                    buffer.writeu32(buf, 0x28, c.site_hash)
                    return true
                end
                return false
            elseif name == "MISC::_IS_STATE_FLAG_OF_COMPOUND_SET" then
                local c = state.compounds[args[1]]
                return c ~= nil and args[2] == 10 and c.bit10
            elseif name == "MISC::_GET_RECOVERY_TIME_OF_COMPOUND" then
                local c = state.compounds[args[1]]
                return if c then c.rec else 0
            elseif name == "MISC::_GET_RESET_TIME_OF_COMPOUND" then
                local c = state.compounds[args[1]]
                return if c then c.rst else 0
            elseif name == "MISC::_GET_LOOTED_FLAGS_OF_COMPOUND" then
                local c = state.compounds[args[1]]
                return if c then c.looted else false
            elseif name == "MISC::_TRY_GET_COOLDOWN_EXPIRY_TIME" then
                local c = state.compounds[args[1]]
                local buf = args[2]
                if c and c.cd_found then
                    buffer.writei32(buf, 0, c.cd_exp)
                    return true
                end
                return false
            elseif name == "MISC::_SET_COOLDOWN_EXPIRY_TIME" then
                local c = state.compounds[args[1]]
                if c then
                    c.cd_found = true
                    c.cd_exp = args[2]
                end
                return
            elseif name == "MISC::_SET_RECOVERY_TIME_OF_COMPOUND" then
                local c = state.compounds[args[1]]
                if c then c.rec = args[2] end
                return
            elseif name == "MISC::_SET_SCHEDULED_RESET_TIME_OF_COMPOUND" then
                local c = state.compounds[args[1]]
                if c then c.rst = args[2] end
                return
            elseif name == "MISC::_SET_LOOTED_FLAGS_OF_COMPOUND" then
                if state.u8_fails and sig == "u32,u8->" then
                    error("unsupported signature token u8")
                end
                local c = state.compounds[args[1]]
                if c then c.looted = (args[2] ~= 0) end
                return
            elseif name == "MISC::_SET_STATE_FLAG_OF_COMPOUND" then
                local c = state.compounds[args[1]]
                if c and args[2] == 10 and args[4] == 0x77E1632D then
                    c.bit10 = args[3] == true
                end
                return
            end
            error("Unhandled mock native: " .. name)
        end,
    },
}

local mod: any = require("../scripts/hideout_cooldown_reset")
mod._set_vise_for_tests(mock_vise)

--------------------------------------------------------------------------------
-- 1. RAGE array parsing tests
--------------------------------------------------------------------------------
test("list_compounds: normal RAGE array parsing", function()
    reset_mock()
    add_compound(0x4A01380E, { bit10 = false, rec = 0, rst = 0, looted = false, cd_found = false, cd_exp = 0, site_hash = 0x9DF37065 })
    add_compound(0x06F093E8, { bit10 = true, rec = 0, rst = 0, looted = true, cd_found = false, cd_exp = 0, site_hash = 0 })
    local list, err = mod.list_compounds()
    assert_eq(err, nil, "no error")
    assert_eq(#list, 2, "2 compounds parsed")
    assert_eq(list[1], 0x4A01380E, "first hash")
    assert_eq(list[2], 0x06F093E8, "second hash")
end)

test("list_compounds: rejects null territory pointer", function()
    reset_mock()
    state.territory_ptr = "0x0000000000000000"
    local list, err = mod.list_compounds()
    assert_eq(list, nil, "nil list on null ptr")
    assert_true(err ~= nil and string.find(err, "null"), "null error message")
end)

test("list_compounds: rejects implausible elem_size", function()
    reset_mock()
    state.elem_size = 5
    local list, err = mod.list_compounds()
    assert_eq(list, nil, "nil list on odd elem_size")
    assert_true(err ~= nil and string.find(err, "implausible"), "implausible elem_size message")

    state.elem_size = 8192
    local list2, err2 = mod.list_compounds()
    assert_eq(list2, nil, "nil list on huge elem_size")
    assert_true(err2 ~= nil and string.find(err2, "implausible"), "huge elem_size message")
end)

test("list_compounds: elem_size 0 falls back to 4", function()
    reset_mock()
    state.elem_size = 0
    add_compound(0x7BDF2CA6, { bit10 = false, rec = 0, rst = 0, looted = false, cd_found = false, cd_exp = 0, site_hash = 0 })
    local list, err = mod.list_compounds()
    assert_eq(err, nil, "no error")
    assert_eq(#list, 1, "1 compound")
    assert_eq(list[1], 0x7BDF2CA6, "hash matches")
end)

test("list_compounds: caps count at MAX_COMPOUNDS (256)", function()
    reset_mock()
    state.declared_count = 512
    local list, err = mod.list_compounds()
    assert_eq(err, nil, "no error")
    assert_eq(#list, 256, "capped at 256")
end)

--------------------------------------------------------------------------------
-- 2. Disbanded / cooldown detection tests
--------------------------------------------------------------------------------
test("is_target: bit 10 only", function()
    local c = { gt = 1000000, base = 3000000 }
    local s = { bit10 = true, rec = 0, rst = 0, looted = false, cd_found = false, cd_exp = nil }
    assert_true(mod.is_target(s, c), "bit10 only must be target")
end)

test("is_target: RT cooldown only", function()
    local c = { gt = 1000000, base = 3000000 }
    local s = { bit10 = false, rec = 0, rst = 0, looted = false, cd_found = true, cd_exp = 1060000 }
    assert_eq(mod.rt_rem_sec(s, c), 60, "60s RT remaining")
    assert_true(mod.is_target(s, c), "RT cooldown only must be target")
end)

test("is_target: IG recovery only", function()
    local c = { gt = 1000000, base = 3000000 }
    local s = { bit10 = false, rec = 3003600, rst = 0, looted = false, cd_found = false, cd_exp = nil }
    assert_eq(mod.rec_rem_sec(s, c), 3600, "3600s IG recovery")
    assert_true(mod.is_target(s, c), "IG recovery only must be target")
end)

test("is_target: untouched compound is not a target", function()
    local c = { gt = 1000000, base = 3000000 }
    local s = { bit10 = false, rec = 2999999, rst = 2999999, looted = false, cd_found = true, cd_exp = 999000 }
    assert_eq(mod.is_target(s, c), false, "expired/clean compound must not be target")
end)

--------------------------------------------------------------------------------
-- 3. 5-step Rockstar reset sequence & u8->i32 fallback tests
--------------------------------------------------------------------------------
test("reset_one_compound: full 5-step reset with RT cooldown + BEFORE->AFTER verification", function()
    reset_mock()
    local h = 0x06F093E8
    add_compound(h, {
        bit10 = true,
        rec = state.base + 7200,
        rst = state.base + 7200,
        looted = true,
        cd_found = true,
        cd_exp = state.gt + 120000,
        site_hash = 0,
    })
    local res = mod.reset_one_compound(h, { gt = state.gt, base = state.base })
    assert_eq(res.reactivated, true, "compound reactivated")
    assert_eq(res.calls.cd, "ok", "RT cooldown cleared")
    assert_eq(res.calls.rec, "ok", "recovery cleared")
    assert_eq(res.calls.rst, "ok", "scheduled reset cleared")
    assert_eq(res.calls.loot, "ok(u8)", "looted cleared via u8")
    assert_eq(res.calls.flag10, "ok", "bit 10 cleared")
    assert_eq(res.before.bit10, true, "before bit10 true")
    assert_eq(res.after.bit10, false, "after bit10 false")
    assert_eq(res.after.rec, 0, "after rec 0")
    assert_eq(res.after.rst, 0, "after rst 0")
    assert_eq(res.after.looted, false, "after looted false")
end)

test("reset_one_compound: falls back from u8 to i32 when VISE rejects u8", function()
    reset_mock()
    state.u8_fails = true
    local h = 0x4A01380E
    add_compound(h, {
        bit10 = true,
        rec = 2719185,
        rst = 2719185,
        looted = true,
        cd_found = false,
        cd_exp = 0,
        site_hash = 0x9DF37065,
    })
    local res = mod.reset_one_compound(h, { gt = state.gt, base = state.base })
    assert_eq(res.reactivated, true, "reactivated after fallback")
    assert_eq(res.calls.cd, "skip", "cd skipped when inactive")
    assert_eq(res.calls.loot, "ok(i32)", "fallback to i32 succeeded")
    assert_eq(res.after.looted, false, "looted cleared")
end)

--------------------------------------------------------------------------------
-- 4. Nearest hideout resolution + session cache + fallback tests
--------------------------------------------------------------------------------
test("resolve_nearest_hideout: maps site via +0x28 metadata and caches per session", function()
    reset_mock()
    mod.clear_site_cache()
    add_compound(0x4A01380E, { bit10 = true, rec = 0, rst = 0, looted = false, cd_found = false, cd_exp = 0, site_hash = 0x9DF37065 })
    state.nearest_site = 0x9DF37065

    local sh1, ch1 = mod.resolve_nearest_hideout(nil)
    assert_eq(sh1, 0x9DF37065, "site hash")
    assert_eq(ch1, 0x4A01380E, "compound hash")
    local meta_calls_1 = count_calls("MISC::_GET_METADATA_OF_COMPOUND")
    assert_eq(meta_calls_1, 1, "metadata queried once")

    local sh2, ch2 = mod.resolve_nearest_hideout(nil)
    assert_eq(sh2, 0x9DF37065, "cached site hash")
    assert_eq(ch2, 0x4A01380E, "cached compound hash")
    assert_eq(count_calls("MISC::_GET_METADATA_OF_COMPOUND"), meta_calls_1, "cache avoided re-querying metadata")
end)

test("resolve_nearest_hideout: falls back to loaded robbery site and handles none gracefully", function()
    reset_mock()
    mod.clear_site_cache()
    add_compound(0x4A01380E, { bit10 = true, rec = 0, rst = 0, looted = false, cd_found = false, cd_exp = 0, site_hash = 0x9DF37065 })
    state.nearest_site = 0
    state.loaded_site = 0x9DF37065

    local sh, ch = mod.resolve_nearest_hideout(nil)
    assert_eq(sh, 0x9DF37065, "fallback loaded site hash")
    assert_eq(ch, 0x4A01380E, "fallback compound hash")

    state.loaded_site = 0
    local sh_none, ch_none = mod.resolve_nearest_hideout(nil)
    assert_eq(sh_none, nil, "nil site when none in radius")
    assert_eq(ch_none, nil, "nil compound when none in radius")
end)

--------------------------------------------------------------------------------
-- 5. pcall resilience tests
--------------------------------------------------------------------------------
test("pcall resilience: native throw does not crash list_compounds or reset_one_compound", function()
    reset_mock()
    state.throw_on_native["MISC::_GET_ALL_TERRITORY_DATA"] = true
    local list, err = mod.list_compounds()
    assert_eq(list, nil, "list is nil on throw")
    assert_true(err ~= nil and string.find(err, "Simulated native throw"), "error captured")

    reset_mock()
    local h = 0xAB25EE93
    add_compound(h, { bit10 = true, rec = 0, rst = 0, looted = false, cd_found = false, cd_exp = 0, site_hash = 0 })
    state.throw_on_native["MISC::_SET_STATE_FLAG_OF_COMPOUND"] = true
    local res = mod.reset_one_compound(h, { gt = state.gt, base = state.base })
    assert_eq(res.reactivated, false, "not reactivated when flag10 native threw")
    assert_true(string.find(res.calls.flag10, "Simulated native throw"), "flag10 error recorded")
end)

--------------------------------------------------------------------------------
-- 6. Empty-scan non-overwrite of saved reset report + inspect notice
--------------------------------------------------------------------------------
test("reset_all: empty scan does NOT overwrite previous saved reset report", function()
    reset_mock()
    mod.clear_site_cache()
    add_compound(0x4A01380E, { bit10 = true, rec = 2719185, rst = 2719185, looted = true, cd_found = false, cd_exp = 0, site_hash = 0x9DF37065 })
    add_compound(0x11111111, { bit10 = false, rec = 0, rst = 0, looted = false, cd_found = false, cd_exp = 0, site_hash = 0 })

    local r1 = mod.reset_all("test_run_1")
    assert_eq(r1.targeted, 1, "1 targeted on first run")
    assert_eq(r1.reactivated, 1, "1 reactivated on first run")
    assert_true(state.storage.last_reset ~= nil, "last_reset saved")
    assert_eq(state.storage.last_reset.source, "test_run_1", "saved source is run 1")
    assert_true(string.find(state.notices[#state.notices], "1%-3 km") ~= nil, "notice includes 1-3 km respawn tip")

    -- Second run finds 0 targets and MUST NOT overwrite state.storage.last_reset
    local r2 = mod.reset_all("test_run_2_empty")
    assert_eq(r2.targeted, 0, "0 targeted on second run")
    assert_eq(state.storage.last_reset.source, "test_run_1", "previous reset report preserved")
end)

test("inspect: reports disbanded count + max RT/IG timers", function()
    reset_mock()
    mod.clear_site_cache()
    add_compound(0x06F093E8, {
        bit10 = true,
        rec = state.base + 7200,
        rst = state.base + 7200,
        looted = true,
        cd_found = true,
        cd_exp = state.gt + 3660000, -- 1h 1m
        site_hash = 0,
    })
    local rep = mod.inspect("test_inspect")
    assert_eq(rep.disbanded_count, 1, "1 disbanded")
    assert_eq(rep.max_rt_rem, "1h 1m", "max RT formatted")
    assert_eq(rep.max_ig_rem, "2h 0m", "max IG formatted")
    assert_true(state.storage.last_inspect ~= nil, "last_inspect saved")
    assert_true(string.find(state.notices[#state.notices], "1h 1m") ~= nil, "inspect notice shows RT remaining")
end)


--------------------------------------------------------------------------------
-- v2.0.0 TESTS: Settings, Loot Toggle, Custom Game Cooldown, Auto-Reset,
--               Single-Compound List/Reset, Hotkeys Toggle, Silent Mode
--------------------------------------------------------------------------------

local function reset_v2()
    reset_mock()
    mod.clear_site_cache()
    mod.clear_auto_timers(false)
    mod.reset_hotkey_state()
    mod.reset_settings()
    state.storage = {}
    state.notices = {}
    state.logs = {}
    state.native_calls = {}
end

test("v2.0.0 version check", function()
    assert_eq(mod.VERSION, "2.0.0", "VERSION is 2.0.0")
end)

test("settings: defaults, save/load round-trip, and reset_settings", function()
    reset_v2()
    local d = mod.get_settings()
    assert_eq(d.auto_reset_enabled, false, "default auto_reset_enabled")
    assert_eq(d.auto_reset_minutes, 15, "default auto_reset_minutes")
    assert_eq(d.custom_game_cooldown_minutes, 30, "default custom_game_cooldown_minutes")
    assert_eq(d.reset_loot_flags, true, "default reset_loot_flags")
    assert_eq(d.hotkeys_enabled, true, "default hotkeys_enabled")
    assert_eq(d.silent_mode, false, "default silent_mode")

    mod.update_setting("auto_reset_enabled", true)
    mod.update_setting("auto_reset_minutes", 45)
    mod.update_setting("custom_game_cooldown_minutes", 60)
    mod.update_setting("reset_loot_flags", false)
    mod.update_setting("hotkeys_enabled", false)
    mod.update_setting("silent_mode", true)

    assert_true(state.storage.settings ~= nil, "settings persisted to storage")
    -- Reload from storage
    local loaded = mod.load_settings()
    assert_eq(loaded.auto_reset_enabled, true, "loaded auto_reset_enabled")
    assert_eq(loaded.auto_reset_minutes, 45, "loaded auto_reset_minutes")
    assert_eq(loaded.custom_game_cooldown_minutes, 60, "loaded custom_game_cooldown_minutes")
    assert_eq(loaded.reset_loot_flags, false, "loaded reset_loot_flags")
    assert_eq(loaded.hotkeys_enabled, false, "loaded hotkeys_enabled")
    assert_eq(loaded.silent_mode, true, "loaded silent_mode")

    local restored = mod.reset_settings()
    assert_eq(restored.auto_reset_enabled, false, "restored auto_reset_enabled")
    assert_eq(restored.auto_reset_minutes, 15, "restored auto_reset_minutes")
    assert_eq(restored.reset_loot_flags, true, "restored reset_loot_flags")
    assert_eq(restored.silent_mode, false, "restored silent_mode")
end)

test("settings: sanitize_settings rejects corrupt values and clamps out-of-range numbers", function()
    reset_v2()
    local s1 = mod.sanitize_settings("not_a_table")
    assert_eq(s1.auto_reset_minutes, 15, "non-table falls back to default")

    local nan = 0 / 0
    local s2 = mod.sanitize_settings({
        auto_reset_enabled = "yes",
        auto_reset_minutes = -50,
        custom_game_cooldown_minutes = 99999,
        reset_loot_flags = 123,
        hotkeys_enabled = false,
        silent_mode = true,
    })
    assert_eq(s2.auto_reset_enabled, false, "wrong bool type falls back to default")
    assert_eq(s2.auto_reset_minutes, 1, "negative minutes clamped to 1")
    assert_eq(s2.custom_game_cooldown_minutes, 1440, "huge minutes clamped to 1440")
    assert_eq(s2.reset_loot_flags, true, "wrong bool type falls back to default")
    assert_eq(s2.hotkeys_enabled, false, "valid false preserved")
    assert_eq(s2.silent_mode, true, "valid true preserved")

    local s3 = mod.sanitize_settings({
        auto_reset_minutes = nan,
        custom_game_cooldown_minutes = 12.6,
    })
    assert_eq(s3.auto_reset_minutes, 15, "NaN falls back to default")
    assert_eq(s3.custom_game_cooldown_minutes, 13, "fractional minutes rounded")
end)

test("settings: cycle_preset and adjust_minutes bounds", function()
    assert_eq(mod.cycle_preset(5, mod.AUTO_RESET_PRESETS), 10, "5 -> 10")
    assert_eq(mod.cycle_preset(15, mod.AUTO_RESET_PRESETS), 30, "15 -> 30")
    assert_eq(mod.cycle_preset(120, mod.AUTO_RESET_PRESETS), 5, "wraps from max to first")
    assert_eq(mod.cycle_preset(1440, mod.GAME_COOLDOWN_PRESETS), 5, "game cd wraps to 5")
    assert_eq(mod.adjust_minutes(3, -5), 1, "clamps at 1")
    assert_eq(mod.adjust_minutes(1438, 5), 1440, "clamps at 1440")
    assert_eq(mod.fmt_minutes(1440), "24h (1d)", "formats 1440m")
    assert_eq(mod.fmt_minutes(90), "1h 30m", "formats 90m")
    assert_eq(mod.fmt_minutes(60), "1h", "formats 60m")
    assert_eq(mod.fmt_minutes(15), "15m", "formats 15m")
end)

test("reset_one_compound: reset_loot_flags=false skips _SET_LOOTED_FLAGS_OF_COMPOUND", function()
    reset_v2()
    add_compound(0xBEEF0001, {
        bit10 = true,
        rec = state.base + 3600,
        rst = state.base + 3600,
        looted = true,
        cd_found = true,
        cd_exp = state.gt + 600000,
        site_hash = 0,
    })
    mod.update_setting("reset_loot_flags", false)
    local clk = mod.read_clock()
    local res = mod.reset_one_compound(0xBEEF0001, clk)
    assert_eq(res.reactivated, true, "gang still reactivated")
    assert_eq(res.reset_loot_flags, false, "reported reset_loot_flags=false")
    assert_eq(res.calls.loot, "skip(gang_only)", "loot step skipped")
    assert_eq(count_calls("MISC::_SET_LOOTED_FLAGS_OF_COMPOUND"), 0, "zero loot-flag native calls")
    assert_eq(state.compounds[0xBEEF0001].looted, true, "looted flag preserved")
    assert_eq(state.compounds[0xBEEF0001].bit10, false, "bit10 cleared")
end)

test("set_cooldown_one_compound: rewrites RT, IG rec, and rst timers accurately", function()
    reset_v2()
    add_compound(0xC0010001, {
        bit10 = true,
        rec = state.base + 86400,
        rst = state.base + 86400,
        looted = true,
        cd_found = true,
        cd_exp = state.gt + 14400000,
        site_hash = 0,
    })
    add_compound(0xC0010002, {
        bit10 = true,
        rec = state.base + 7200,
        rst = 0,
        looted = false,
        cd_found = false,
        cd_exp = 0,
        site_hash = 0,
    })

    local clk = mod.read_clock()
    local r1 = mod.set_cooldown_one_compound(0xC0010001, clk, 15)
    assert_eq(r1.updated, true, "updated compound 1")
    assert_eq(r1.minutes, 15, "15m recorded")
    assert_eq(state.compounds[0xC0010001].cd_exp, state.gt + 15 * 60 * 1000, "RT cooldown set to +15m")
    assert_eq(state.compounds[0xC0010001].rec, state.base + 15 * 60, "IG rec set to +15m")
    assert_eq(state.compounds[0xC0010001].rst, state.base + 15 * 60, "IG rst set to +15m")
    assert_eq(state.compounds[0xC0010001].bit10, true, "bit10 stays set during cooldown")

    local r2 = mod.set_cooldown_one_compound(0xC0010002, clk, 30)
    assert_eq(r2.updated, true, "updated compound 2")
    assert_eq(r2.calls.rst, "skip", "rst skipped when previously 0")
    assert_eq(state.compounds[0xC0010002].rst, 0, "rst remains 0")
    assert_eq(state.compounds[0xC0010002].rec, state.base + 30 * 60, "IG rec set to +30m")
end)

test("set_cooldown_one_compound: clamps i32 overflow safely", function()
    assert_eq(mod.clamp_i32(2147483647 + 50000), 2147483647, "clamps above MAX_I32")
    assert_eq(mod.clamp_i32(-10), 0, "clamps below 0")
end)

test("set_cooldown_nearest & set_cooldown_all: updates only targeted hideouts", function()
    reset_v2()
    add_compound(0xA0000001, { bit10 = true, rec = state.base + 7200, rst = 0, looted = true, cd_found = true, cd_exp = state.gt + 7200000, site_hash = 0x55550001 })
    add_compound(0xA0000002, { bit10 = true, rec = state.base + 9000, rst = state.base + 9000, looted = true, cd_found = true, cd_exp = state.gt + 9000000, site_hash = 0x55550002 })
    add_compound(0xA0000003, { bit10 = false, rec = 0, rst = 0, looted = false, cd_found = false, cd_exp = 0, site_hash = 0 })
    state.nearest_site = 0x55550001

    mod.update_setting("custom_game_cooldown_minutes", 10)
    local rn = mod.set_cooldown_nearest("test_nearest")
    assert_true(rn ~= nil, "nearest cooldown report returned")
    assert_eq(state.compounds[0xA0000001].rec, state.base + 600, "nearest updated to 10m")
    assert_eq(state.compounds[0xA0000002].rec, state.base + 9000, "other compound untouched")

    local ra = mod.set_cooldown_all("test_all", 60)
    assert_eq(ra.targeted, 2, "2 disbanded targeted")
    assert_eq(ra.updated, 2, "2 updated")
    assert_eq(state.compounds[0xA0000001].rec, state.base + 3600, "compound 1 set to 60m")
    assert_eq(state.compounds[0xA0000002].rec, state.base + 3600, "compound 2 set to 60m")
    assert_eq(state.compounds[0xA0000003].rec, 0, "active compound untouched")
end)

test("tick_auto_reset: disabled state makes zero native calls", function()
    reset_v2()
    add_compound(0xD0000001, { bit10 = true, rec = state.base + 3600, rst = 0, looted = true, cd_found = false, cd_exp = 0, site_hash = 0 })
    mod.update_setting("auto_reset_enabled", false)
    state.native_calls = {}

    local rep = mod.tick_auto_reset("test_disabled")
    assert_eq(rep, nil, "returns nil when disabled")
    assert_eq(#state.native_calls, 0, "zero native calls when disabled")
end)

test("tick_auto_reset: tracks newly disbanded compound, waits for delay, then auto-resets", function()
    reset_v2()
    add_compound(0xD0000002, { bit10 = true, rec = state.base + 7200, rst = state.base + 7200, looted = true, cd_found = true, cd_exp = state.gt + 7200000, site_hash = 0 })
    mod.update_setting("auto_reset_enabled", true)
    mod.update_setting("auto_reset_minutes", 5) -- 300s = 300,000 ms

    -- Tick 1: first seen at state.gt
    local r1 = mod.tick_auto_reset("test_auto")
    assert_eq(r1, nil, "not yet due on first detection")
    assert_eq(mod.get_auto_timers()["0xD0000002"], state.gt, "first_seen_gt recorded")
    assert_eq(state.compounds[0xD0000002].bit10, true, "still disbanded")

    -- Tick 2: +299s (1 second short of 5m)
    state.gt += 299000
    local r2 = mod.tick_auto_reset("test_auto")
    assert_eq(r2, nil, "not yet due at 299s")
    assert_eq(state.compounds[0xD0000002].bit10, true, "still disbanded at 299s")

    -- Tick 3: +1s (now 300s elapsed -> due!)
    state.gt += 1000
    local r3 = mod.tick_auto_reset("test_auto")
    assert_true(r3 ~= nil, "auto-reset fired at 300s")
    assert_eq(r3.reactivated, 1, "1 compound reactivated")
    assert_eq(state.compounds[0xD0000002].bit10, false, "bit10 cleared by auto-reset")
    assert_eq(mod.get_auto_timers()["0xD0000002"], nil, "timer entry cleaned up after reset")
    assert_true(state.storage.last_auto_reset ~= nil, "last_auto_reset saved")
end)

test("tick_auto_reset: re-anchors on game restart (clock wrap) and persists across reload", function()
    reset_v2()
    add_compound(0xD0000003, { bit10 = true, rec = state.base + 3600, rst = 0, looted = false, cd_found = false, cd_exp = 0, site_hash = 0 })
    mod.update_setting("auto_reset_enabled", true)
    mod.update_setting("auto_reset_minutes", 10)

    mod.tick_auto_reset("test_anchor")
    assert_eq(mod.get_auto_timers()["0xD0000003"], 1000000, "anchored at 1000000")

    -- Simulate script hot-reload: clear in-memory table, reload from storage
    mod.clear_auto_timers(false)
    mod.load_auto_timers()
    assert_eq(mod.get_auto_timers()["0xD0000003"], 1000000, "persisted across reload")

    -- Simulate full game restart: GET_GAME_TIMER drops below first_seen_gt
    state.gt = 50000
    local r = mod.tick_auto_reset("test_restart")
    assert_eq(r, nil, "does not falsely fire on restart")
    assert_eq(mod.get_auto_timers()["0xD0000003"], 50000, "re-anchored to new game timer")

    -- Simulate compound cleared externally -> entry pruned
    state.compounds[0xD0000003].bit10 = false
    state.compounds[0xD0000003].rec = 0
    mod.tick_auto_reset("test_prune")
    assert_eq(mod.get_auto_timers()["0xD0000003"], nil, "cleared compound pruned from auto_timers")
end)

test("reset_compound_by_hash & get_disbanded_list: single reset and sorted slots", function()
    reset_v2()
    add_compound(0xE0000001, { bit10 = true, rec = state.base + 1800, rst = 0, looted = true, cd_found = true, cd_exp = state.gt + 1800000, site_hash = 0x77770001 })
    add_compound(0xE0000002, { bit10 = true, rec = state.base + 7200, rst = 0, looted = true, cd_found = true, cd_exp = state.gt + 7200000, site_hash = 0x77770002 })
    add_compound(0xE0000003, { bit10 = false, rec = 0, rst = 0, looted = false, cd_found = false, cd_exp = 0, site_hash = 0 })
    state.nearest_site = 0x77770001
    mod.update_setting("auto_reset_enabled", true)
    mod.update_setting("auto_reset_minutes", 15)
    mod.tick_auto_reset("seed_timers")

    local list, err = mod.get_disbanded_list()
    assert_eq(err, nil, "no list error")
    assert_eq(#list, 2, "2 disbanded hideouts listed")
    assert_eq(list[1].hash, "0xE0000001", "nearest hideout sorted first")
    assert_eq(list[1].is_nearest, true, "marked nearest")
    assert_eq(list[2].hash, "0xE0000002", "second disbanded hideout")

    local lbl1 = mod.format_slot_label(1, list[1])
    assert_true(string.find(lbl1, "0xE0000001") ~= nil, "slot label has hash")
    assert_true(string.find(lbl1, "%[NEAR%]") ~= nil, "slot label has [NEAR]")
    assert_true(string.find(lbl1, "Auto") ~= nil, "slot label has Auto countdown")
    assert_true(#lbl1 <= 80, "slot label fits within menu_bridge 80-char cap")
    assert_eq(mod.format_slot_label(3, nil), "#3 (Empty slot)", "empty slot label")

    -- Reset ONLY 0xE0000002
    local rs = mod.reset_compound_by_hash(0xE0000002, "test_single")
    assert_eq(rs.result.reactivated, true, "0xE0000002 reactivated")
    assert_eq(state.compounds[0xE0000002].bit10, false, "target cleared")
    assert_eq(state.compounds[0xE0000001].bit10, true, "other compound untouched")
    assert_eq(mod.get_auto_timers()["0xE0000002"], nil, "single reset cleared its auto_timer")
end)

test("poll_hotkeys: respects hotkeys_enabled ON vs OFF and debounce", function()
    reset_v2()
    add_compound(0xF0000001, { bit10 = true, rec = state.base + 3600, rst = 0, looted = true, cd_found = false, cd_exp = 0, site_hash = 0 })

    -- Disabled: pressing PageDown does nothing
    mod.update_setting("hotkeys_enabled", false)
    state.keys_down[mod.CONFIG.reset_all_key] = true
    assert_eq(mod.poll_hotkeys(2000), nil, "hotkey ignored when disabled")
    assert_eq(state.compounds[0xF0000001].bit10, true, "compound untouched when hotkeys disabled")

    -- Re-enable: rising edge triggers reset_all
    state.keys_down[mod.CONFIG.reset_all_key] = false
    mod.update_setting("hotkeys_enabled", true)
    mod.poll_hotkeys(2500)
    state.keys_down[mod.CONFIG.reset_all_key] = true
    assert_eq(mod.poll_hotkeys(3000), "reset_all", "PageDown fires reset_all when enabled")
    assert_eq(state.compounds[0xF0000001].bit10, false, "compound reset by hotkey")
end)

test("silent_mode: suppresses normal notices while keeping logs and error notices", function()
    reset_v2()
    add_compound(0xF0000002, { bit10 = true, rec = state.base + 3600, rst = 0, looted = true, cd_found = false, cd_exp = 0, site_hash = 0 })
    mod.update_setting("silent_mode", true)
    state.notices = {}
    state.logs = {}

    mod.inspect("test_silent")
    assert_eq(#state.notices, 0, "normal inspect notice suppressed in silent mode")
    assert_true(#state.logs > 0, "vise.log still written in silent mode")

    -- Error notice still displays
    state.territory_ptr = "0x0"
    mod.inspect("test_silent_err")
    assert_eq(#state.notices, 1, "error notice still shown in silent mode")
end)

print(string.format("\nSummary: %d passed, %d failed", passed, failed))
if failed > 0 then
    error("Test suite failed")
end
