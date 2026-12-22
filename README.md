# GTA VI — Hideout Cooldown Reset (VISE)

A standalone **VISE (Luau)** mod for **GTA VI (PC)** that lets you inspect, customize, and reset gang hideouts stuck in the **"Gang temporarily disbanded"** cooldown state—manually, per hideout, or automatically on your own timer.

---

## What Problem Does This Solve?

When you clear a gang hideout (Stash House / Compound) in GTA VI, it switches to **"Gang temporarily disbanded"** with a gray clock icon on the map.  
Simply advancing the in-game clock does not reactivate it because the game enforces **three separate locks at once**:

1. A **real-time cooldown** tied to `GET_GAME_TIMER` (up to several real-world hours).
2. **In-game timers** for compound recovery and scheduled reset.
3. A **persistent state flag** (compound State Flag bit 10) stored directly in your save file.

**Hideout Cooldown Reset** gives you full control over those timers: instant reactivation, custom shortened game cooldowns, a real-time auto-reset timer, per-hideout management, and persistent settings right inside the VISE menu.

---

## Features (v2.0.0)

- **Instant Reset**: Reactivate the nearest hideout, all disbanded hideouts, or a single hideout chosen from the active list.
- **Custom Real-Time Auto-Reset Timer**: Enable automatic reactivation after your own configurable delay (1 min to 24h; presets: `5m`, `10m`, `15m`, `30m`, `1h`, `2h` plus `-5m` / `+5m` adjustments). Tracks newly disbanded hideouts in the background (lightweight 5-second poll) and persists active countdowns across script reloads.
- **Custom Game Cooldown Rewrite**: Shorten or customize the game's native real-time and in-game cooldown timers (1 min to 24h / 1 in-game day; presets: `5m`, `15m`, `30m`, `1h`, `6h`, `24h`) on the nearest hideout or all disbanded hideouts without immediately clearing the disbanded state.
- **Active Disbanded Hideouts List**: Browse currently cooling-down hideouts directly in the VISE menu (with `[NEAR]` tag, remaining game cooldown, and auto-reset countdown) and reset any single hideout on demand.
- **Loot vs. Gang-Only Toggle**: Choose whether resets also clear compound loot flags (`_SET_LOOTED_FLAGS_OF_COMPOUND`) or reactivate only the gang and timers.
- **Persistent Settings & Silent Mode**: All preferences are saved automatically via `vise.storage` (zero manual file editing), including a hotkey toggle, a **Silent Mode** that hides non-error in-game popups while keeping full `vise.log` output, and a one-click **Reset Settings to Defaults** action.

---

## Requirements

- **GTA VI (PC)**
- **VISE 0.9+** with the Luau runtime enabled (`plugins\vise-luau.asi`)

---

## Installation

### Option 1 — 1-Click Automatic Install (Recommended)

1. Download the latest `GTA6-Hideout-Cooldown-Reset-v*.zip` archive from [**Releases**](https://github.com/koawaa/gta6-hideout-cooldown-reset/releases).
2. Extract the archive to a temporary folder.
3. Double-click **`Install.cmd`**.
   - Automatically searches for your GTA VI game directory (where VISE is installed) or prompts you for its path, verifies `plugins\vise-luau.asi`, and installs only `scripts\hideout_cooldown_reset.luau`.
   - Installation only adds its own script file and **does not modify any existing game or mod files**.

### Option 2 — Manual Install (Drag & Drop)

Copy the single script file:

```text
scripts/hideout_cooldown_reset.luau
```

into the `scripts\` folder of your GTA VI game directory (where VISE is installed).  
If the game is already running with `enable_luau_watch = true`, VISE hot-reloads the script automatically.

---

## In-Game Usage

### Default Hotkeys

| Key | Action |
| :--- | :--- |
| **`PageUp`** | **Inspect** disbanded / active cooldown hideouts (read-only; shows count plus remaining real-time & in-game timers) |
| **`PageDown`** | **Reset all** disbanded / cooling-down hideouts |

> `PageUp` and `PageDown` are used by default to avoid conflicts with common game/launcher hotkeys and the VISE overlay. You can toggle hotkeys on or off anytime in **Hideout Reset: Settings**.

### VISE Menu (`Insert`)

Open the VISE overlay with **`Insert`** → **Extensions & Custom Menus**. Three pages are available:

#### 1. `Hideout Cooldown Reset` (Main Actions)
- **Inspect Hideout Cooldowns (PageUp)** — Read-only scan plus nearest hideout detection.
- **Reset Nearest Hideout** — Instant reset of the closest hideout (default search radius: 500 m).
- **Reset All Disbanded Hideouts (PageDown)** — Instant reset of every disbanded / cooling-down hideout.
- **Set Nearest Cooldown: `<duration>`** — Rewrites the nearest hideout's native game cooldown to your configured duration.
- **Set All Disbanded Cooldown: `<duration>`** — Rewrites all currently disbanded hideouts' native game cooldowns.

#### 2. `Hideout Reset: Active Cooldowns` (Per-Hideout Management)
- **Refresh Active Hideouts** — Scans all compounds and populates up to 8 reset slots sorted with the nearest hideout first, then longest remaining cooldown.
- **Slots `#1`–`#8`** — Shows compound hash, `[NEAR]` tag, remaining game cooldown, and auto-reset countdown (when enabled). Select any populated slot to reset **only that hideout**.

#### 3. `Hideout Reset: Settings` (Persistent Preferences)
- **Auto-Reset Timer (Real-Time)** — Toggle ON/OFF (default: `OFF`).
- **Auto-Reset Delay** — Cycle presets (`5m`, `10m`, `15m`, `30m`, `1h`, `2h`) or fine-tune with `-5m` / `+5m` (default: `15m`).
- **Game Cooldown** — Cycle presets (`5m`, `15m`, `30m`, `1h`, `6h`, `24h (1d)`) or fine-tune with `-5m` / `+5m` (default: `30m`).
- **Reset Loot Flags (OFF = Gang Only)** — Toggle ON/OFF (default: `ON`).
- **Enable Hotkeys (PageUp / PageDown)** — Toggle ON/OFF (default: `ON`).
- **Silent Mode (Hide Popups)** — Suppresses non-error in-game notices while still logging everything to `vise.log` (default: `OFF`).
- **Reset Settings to Defaults** — Restores all settings to their factory defaults.

### Important Respawn Tip

After resetting a hideout, its map icon becomes available again right away. However, if you are standing directly next to the hideout, the game's streaming engine waits for the area to reload before spawning enemies:

> **Move roughly 1–3 km away (drive or teleport) and come back—the gang will respawn cleanly.**

---

## Changing Default Hotkeys

To change the hotkey bindings themselves, open `scripts\hideout_cooldown_reset.luau` in any text editor and edit the `CONFIG` table near the top of the file:

```lua
local CONFIG = {
    inspect_key = 0x21,        -- PageUp (e.g. 0x24 = Home, 0x77 = F8)
    inspect_key_name = "PageUp",

    reset_all_key = 0x22,      -- PageDown (e.g. 0x23 = End)
    reset_all_key_name = "PageDown",

    debounce_ms = 1000,
    auto_check_interval_ms = 5000,
    nearest_radius_m = 500.0,
}
```

Full list of Windows virtual-key codes: [Microsoft Virtual-Key Codes](https://learn.microsoft.com/windows/win32/inputdev/virtual-key-codes).

---

## Save Safety & Backups

- Before installing or testing any mod that modifies world state, always back up your GTA VI saves folder.
- The script **never** calls destructive natives (`_RESET_COMPOUND_SYSTEM`, `_GET_ALL_FACTION_TERRITORIES`).
- Every native call is wrapped in `pcall`, and compact before/after reports plus settings are stored in `scripts\.data\hideout_cooldown_reset.json` and logged to `vise.log`.

---

## Uninstallation

- Double-click **`Uninstall.cmd`**, **or**
- Delete `scripts\hideout_cooldown_reset.luau` (and optionally `scripts\.data\hideout_cooldown_reset.json`).

---

## Technical Overview

- **Dynamic discovery**: Reads the RAGE array returned by `MISC::_GET_ALL_TERRITORY_DATA` (**zero hardcoded compound hashes**).
- **Nearest hideout resolution**: Matches `SCRIPT::_GET_NEAREST_ROBBERY_SITE` against offset `+0x28` in `MISC::_GET_METADATA_OF_COMPOUND` (cached per session).
- **Verified 5-step reactivation sequence**:
  1. `MISC::_SET_COOLDOWN_EXPIRY_TIME(compound, GET_GAME_TIMER)` (when a real-time cooldown is active)
  2. `MISC::_SET_RECOVERY_TIME_OF_COMPOUND(compound, 0)`
  3. `MISC::_SET_SCHEDULED_RESET_TIME_OF_COMPOUND(compound, 0)`
  4. `MISC::_SET_LOOTED_FLAGS_OF_COMPOUND(compound, 0)` *(skipped when Reset Loot Flags is OFF)*
  5. `MISC::_SET_STATE_FLAG_OF_COMPOUND(compound, 10, false, 0x77E1632D)`
- **Custom game cooldown rewrite**: Updates `_SET_COOLDOWN_EXPIRY_TIME` (`GET_GAME_TIMER + sec * 1000`), `_SET_RECOVERY_TIME_OF_COMPOUND` (`base + sec`), and active `_SET_SCHEDULED_RESET_TIME_OF_COMPOUND` (`base + sec`) with signed 32-bit clamping.

---

## License

Released under the **MIT License** — see [`LICENSE`](LICENSE).
