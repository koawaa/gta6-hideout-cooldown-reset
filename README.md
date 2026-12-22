# GTA VI — Hideout Cooldown Reset (VISE)

A standalone **VISE (Luau)** mod for **GTA VI PC (Vodka)** that lets you inspect and reset gang hideouts stuck in the **"Gang temporarily disbanded"** cooldown state on demand.

---

## What Problem Does This Solve?

When you clear a gang hideout (Stash House / Compound) in GTA VI, it switches to **"Gang temporarily disbanded"** with a gray clock icon on the map.  
Simply advancing the in-game clock does not reactivate it because the game enforces **three separate locks at once**:

1. A **real-time cooldown** tied to `GET_GAME_TIMER` (up to several real-world hours).
2. **In-game timers** for compound recovery and scheduled reset.
3. A **persistent state flag** (compound State Flag bit 10) stored directly in your save file.

**Hideout Cooldown Reset** runs the verified Rockstar reactivation sequence across all disbanded hideouts—or just the nearest one—with a single hotkey or from the VISE menu.

---

## Requirements

- **GTA VI PC** running via **Vodka**
- **VISE 0.9+** with the Luau runtime enabled (`plugins\vise-luau.asi`)

---

## Installation

### Option 1 — 1-Click Automatic Install (Recommended)

1. Download the latest `GTA6-Hideout-Cooldown-Reset-v*.zip` archive from [**Releases**](https://github.com/koawaa/gta6-hideout-cooldown-reset/releases).
2. Extract the archive to a temporary folder.
3. Double-click **`Install.cmd`**.
   - Automatically detects your Vodka folder (running process, common paths, desktop shortcuts), verifies `plugins\vise-luau.asi`, and copies only `scripts\hideout_cooldown_reset.luau`.
   - **No existing files** (`xinput1_4.dll`, `ViceHook.dll`, `Kerosene.asi`, `modmee.asi`, `vise.ini`) are modified.

### Option 2 — Manual Install (Drag & Drop)

Copy the single script file:

```text
scripts/hideout_cooldown_reset.luau
```

into your Vodka `scripts\` folder (for example, `D:\VODKA\scripts\hideout_cooldown_reset.luau`).  
If the game is already running with `enable_luau_watch = true`, VISE hot-reloads the script automatically.

---

## In-Game Usage

### Default Hotkeys

| Key | Action |
| :--- | :--- |
| **`PageUp`** | **Inspect** disbanded / active cooldown hideouts (read-only; shows count plus remaining real-time & in-game timers) |
| **`PageDown`** | **Reset all** disbanded / cooling-down hideouts |

> `PageUp` and `PageDown` are used by default to avoid conflicts with Vodka (`F9` / `F10`), Kerosene, and VISE.

### VISE Menu (`Insert`)

Open the VISE overlay with **`Insert`** → **Extensions & Custom Menus** → **Hideout Cooldown Reset**:

1. **Inspect Hideout Cooldowns (PageUp)** — Read-only scan plus nearest hideout detection.
2. **Reset Nearest Hideout** — Resets **only** the closest hideout (default search radius: 500 m).
3. **Reset All Disbanded Hideouts (PageDown)** — Resets every disbanded / cooling-down hideout on the map.

### Important Respawn Tip

After resetting a hideout, its map icon becomes available again right away. However, if you are standing directly next to the hideout, the game's streaming engine waits for the area to reload before spawning enemies:

> **Move roughly 1–3 km away (drive or teleport) and come back—the gang will respawn cleanly.**

---

## Changing Hotkeys

Open `scripts\hideout_cooldown_reset.luau` in any text editor and edit the `CONFIG` table near the top of the file:

```lua
local CONFIG = {
    inspect_key = 0x21,        -- PageUp (e.g. 0x24 = Home, 0x77 = F8)
    inspect_key_name = "PageUp",

    reset_all_key = 0x22,      -- PageDown (e.g. 0x23 = End)
    reset_all_key_name = "PageDown",

    debounce_ms = 1000,
    nearest_radius_m = 500.0,
}
```

Full list of Windows virtual-key codes: [Microsoft Virtual-Key Codes](https://learn.microsoft.com/windows/win32/inputdev/virtual-key-codes).

---

## Save Safety & Backups

- Before installing or testing any mod that modifies world state, always back up your save folder:
  ```text
  %APPDATA%\app.skuza.vodka\data\<your_id>\saves\
  ```
- The script **never** calls destructive natives (`_RESET_COMPOUND_SYSTEM`, `_GET_ALL_FACTION_TERRITORIES`).
- Every native call is wrapped in `pcall`, and a compact before/after report is written to `scripts\.data\hideout_cooldown_reset.json` and `vise.log`.

---

## Uninstallation

- Double-click **`Uninstall.cmd`**, **or**
- Delete `scripts\hideout_cooldown_reset.luau` (and optionally `scripts\.data\hideout_cooldown_reset.json`).

---

## Technical Overview

- **Dynamic discovery**: Reads the RAGE array returned by `MISC::_GET_ALL_TERRITORY_DATA` (all 69 compounds in the game—**zero hardcoded hashes**).
- **Nearest hideout resolution**: Matches `SCRIPT::_GET_NEAREST_ROBBERY_SITE` against offset `+0x28` in `MISC::_GET_METADATA_OF_COMPOUND` (cached per session).
- **Verified 5-step reactivation sequence**:
  1. `MISC::_SET_COOLDOWN_EXPIRY_TIME(compound, GET_GAME_TIMER)` (when a real-time cooldown is active)
  2. `MISC::_SET_RECOVERY_TIME_OF_COMPOUND(compound, 0)`
  3. `MISC::_SET_SCHEDULED_RESET_TIME_OF_COMPOUND(compound, 0)`
  4. `MISC::_SET_LOOTED_FLAGS_OF_COMPOUND(compound, 0)`
  5. `MISC::_SET_STATE_FLAG_OF_COMPOUND(compound, 10, false, 0x77E1632D)`

---

## License

Released under the **MIT License** — see [`LICENSE`](LICENSE).
