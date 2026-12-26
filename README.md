# GTA VI — Cooldown Manager v3.0 (VISE)

An all-in-one native **VISE (`.asi`)** mod for **GTA VI (PC — 1.0.2.1)** with a standalone **Vice City DX12 overlay menu** to reset cooldowns for **Gang Hideouts**, **Stores / Banks / Jewelry**, **Tabletop & Container Loot**, and **Gym / Fitness** — all from one plugin.

---

## What's New in v3.0

- **All-in-One Native Plugin (`.asi`)**: Replaces the old Luau script (`hideout_cooldown_reset.luau`) and standalone `no_gym_cooldown.asi` with a single `plugins\cooldown_manager_v3.asi`.
- **Real Loot Respawn (Fixed from v2.0.0)**: In v2.0.0, clearing compound loot flags alone only reactivated the gang without respawning cash registers, safes, pills, or tabletop drugs/cash. **v3.0 fixes this** with a dedicated surgical `CEntityPersistence` clear so container & tabletop loot actually respawns.
- **Stores, Banks & Jewelry Support**: Reset robbery lockdowns and cooldowns on nearby stores, banks, jewelry shops, and robbery sites.
- **Standalone DX12 Overlay Menu**: Clean Vice City-styled overlay opened with **`PageUp`** (default), plus full fallback inside the VISE menu (`Insert`).
- **Integrated No Gym Cooldown**: Optional (**OFF by default**) — removes 12h/16h gym cooldowns while keeping natural stat decay.
- **Automatic Installer / Uninstaller**: `CooldownManager-Setup.cmd` works with any VISE launcher and cleans up files from previous versions.

---

## Features

### 1. Hideouts (69 Compounds / Stash Houses)
- Clears all three game locks at once (real-time cooldown, in-game recovery/scheduled timers, and persistent save flag bit 10) for **"Gang temporarily disbanded"** hideouts.
- Reset **all hideouts at once** (`RESET ALL HIDEOUTS`) or pick an individual hideout from the distance-sorted list.

### 2. Stores, Banks & Jewelry
- Resets robbery sites, content locations, and forced lockdown events on nearby stores, banks, and jewelry locations.
- Built-in interior safety check: if you are standing inside a store interior, step outside first before running the reset.

### 3. Tabletop & Container Loot Respawn
- Surgically clears looted persistence entries (`CEntityPersistence`) within your chosen radius (**`25m`**, **`45m` default**, or **`75m`**).
- Respawns **cash registers, safes, pills, narcotics, and tabletop cash** when the area reloads.
- Runs automatically on reset when enabled, or on demand via **`LOOT` → `Clear Tabletop Loot Now`**.
- *Note: Requires GTA VI **1.0.2.1** — automatically disables safely if run on an unsupported game build.*

### 4. No Gym Cooldown *(OFF by default)*
- Clears the 12h/16h Scarlett VM fitness cooldowns so you can train again immediately while preserving natural stat decay.
- Disabled by default; toggle it ON/OFF anytime under **`GYM`**.

---

## Requirements

- **GTA VI (PC)** — tested on build **`1.0.2.1`**
- **VISE `1.0.1+`** (required for the standalone DX12 overlay)

---

## Installation & Uninstallation

### Option 1 — Automatic Installer / Uninstaller (Recommended)
Works with **any VISE launcher** (VODKA, Vodka Continued, LarpMoreBetter, etc.):

1. Download and extract `GTA6-Cooldown-Manager-v3.0.zip` from [**Releases**](https://github.com/koawaa/gta6-hideout-cooldown-reset/releases).
2. Double-click **`CooldownManager-Setup.cmd`**.
3. Select your **launcher / VISE folder** in the folder-selection window (the folder containing `ViceHook.dll` and `plugins\`). If the window is closed without a selection, you can paste the folder path manually.
4. Choose **`[1] Install / Update`** or **`[2] Uninstall`**:
   - **Install / Update** copies `plugins\cooldown_manager_v3.asi` and automatically removes outdated files from previous versions (`scripts\hideout_cooldown_reset.luau`, `scripts\.data\hideout_cooldown_reset.json` and standalone `plugins\no_gym_cooldown.asi` if present). It asks before removing `plugins\no_gym_cooldown.ini`.
   - **Uninstall** removes `plugins\cooldown_manager_v3.asi` and asks whether to also remove `plugins\cooldown_manager_v3.ini`.

### Option 2 — Manual Install / Uninstall
- **Install**: Copy `plugins\cooldown_manager_v3.asi` into your launcher's `plugins\` folder. If upgrading from v2.0.0, delete `scripts\hideout_cooldown_reset.luau` (and `plugins\no_gym_cooldown.asi` if installed).
- **Uninstall**: Delete `plugins\cooldown_manager_v3.asi` (and optionally `plugins\cooldown_manager_v3.ini`).

---

## Controls & Usage

### Standalone Overlay Menu
| Key | Action |
| :--- | :--- |
| **`PageUp`** | Open / close the **Cooldown Manager v3.0** overlay *(default)* |
| **`Up` / `Down`** | Navigate rows |
| **`Enter` / `Right`** | Open submenu or trigger action |
| **`Left` / `Right`** | Change option values (e.g. Loot Clear Radius `25m / 45m / 75m`) |
| **`Backspace` / `Esc`** | Go back / close overlay |

### Changing the Overlay Key
The overlay key is **not** changed from inside the overlay. Use one of these:
- **VISE menu**: **`Insert`** → **Extensions & Custom Menus** → **Cooldown Manager v3.0** → **Rebind Overlay Key**. The overlay opens and waits for the new key; press the key you want (saved automatically to `plugins\cooldown_manager_v3.ini`), or press **`Esc`** to cancel.
- **Config file**: edit `toggle_key` in `plugins\cooldown_manager_v3.ini`.

### VISE Menu Fallback
You can also access all actions through the standard VISE menu: **`Insert`** → **Extensions & Custom Menus** → **Cooldown Manager v3.0**.

### Configuration (`plugins\cooldown_manager_v3.ini`)
```ini
toggle_key=PGUP
ui_scale=1.00
```
- **`toggle_key`**: Any key name (`PGUP`, `PGDN`, `HOME`, `END`, `F6`, `F7`, `F8`, etc.) or hex VK code (`0x21`).
- **`ui_scale`**: Multiplier from `0.70` to `2.00` (default `1.00`, auto-scales cleanly for 1080p / 1440p / 4K).

---

## Important — How Respawning Works

> **Warning — The location MUST be marked as cleared (gray icon) first!**  
> If you just finished robbing a store or hideout and are still standing right next to it, its map icon stays **yellow** because the game has not marked the area as cleared yet. **Move a short distance away until the icon turns gray on the map**, then trigger the reset.

1. **Wait for the gray icon**: Make sure the hideout or robbery site is actually on cooldown (gray icon on the map), not still active/yellow.
2. **Be near the location for loot respawn**: Tabletop/container loot clearing targets persisted items within your configured radius (`45m` by default), so trigger the reset near the site (and outside the interior for stores).
3. **Move away and come back**: After a reset, the map icon unlocks right away, but the game only respawns NPCs, cash registers, and tabletop loot once the area streams back in. **Move about ~1 km (~1 mile) away and come back** — everything will respawn cleanly.

---

## Save Safety & Notes

- Always back up your GTA VI saves folder before testing mods that modify world state.
- Memory operations (`CEntityPersistence` and Scarlett VM fitness timers) use read-before-write validation (`VirtualQuery`, `ReadProcessMemory`, VEH guards) and never call destructive global reset natives.
- Location lists display verified place names where known (e.g. `247 - Emerald Springs`, `Gas Station Meth Front`) and clean `Store #n (0xHASH)` / `Hideout #n (0xHASH)` labels for the rest, sorted by distance.

---

## License

Released under the **MIT License** — see [`LICENSE`](LICENSE).
