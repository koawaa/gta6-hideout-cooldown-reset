# GTA VI — Hideout Cooldown Reset (VISE)

Un mod **100 % natif VISE (Luau)** pour **GTA VI PC (Vodka)** qui permet d'inspecter et de réinitialiser à la demande le cooldown des planques de gangs bloquées en état **« Gang temporarily disbanded »**.

---

## Quel problème ce mod résout-il ?

Dans GTA VI, lorsqu'une planque de gang (Stash House / Hideout) est nettoyée, elle passe en état **« Gang temporarily disbanded »** avec une icône d'horloge grise sur la carte.  
Avancer l'horloge en jeu ne suffit pas à la réactiver, car le jeu combine **trois verrous simultanés** :

1. Un **cooldown temps réel** indexé sur `GET_GAME_TIMER` (plusieurs heures réelles).
2. Des **timers en jeu** de récupération et de reset planifié.
3. Un **drapeau d'état persistant** (bit 10 du compound), sauvegardé directement dans votre partie.

**Hideout Cooldown Reset** exécute la séquence complète de réactivation Rockstar sur les planques concernées (ou uniquement sur la plus proche) en un seul raccourci clavier ou depuis le menu VISE.

---

## Prérequis

- **GTA VI PC** lancé via **Vodka**
- **VISE 0.9+** installé avec le moteur Luau actif (`plugins\vise-luau.asi`)

---

## Installation

### Méthode 1 — Automatique en 1 clic (recommandée)

1. Téléchargez la dernière archive `GTA6-Hideout-Cooldown-Reset-v1.0.0.zip` depuis l'onglet [**Releases**](https://github.com/koawaa/gta6-hideout-cooldown-reset/releases).
2. Extrayez l'archive dans un dossier temporaire.
3. Double-cliquez sur **`Install.cmd`**.
   - L'installateur détecte automatiquement votre dossier Vodka (processus en cours, chemins courants, raccourcis), vérifie la présence de `plugins\vise-luau.asi`, et copie uniquement `scripts\hideout_cooldown_reset.luau`.
   - **Aucun fichier existant** (`xinput1_4.dll`, `ViceHook.dll`, `Kerosene.asi`, `modmee.asi`, `vise.ini`) n'est modifié.

### Méthode 2 — Installation manuelle (glisser-déposer)

Copiez simplement le fichier unique :

```text
scripts/hideout_cooldown_reset.luau
```

dans le dossier `scripts\` de votre installation Vodka (par exemple `D:\VODKA\scripts\hideout_cooldown_reset.luau`).  
Si le jeu est déjà lancé avec `enable_luau_watch = true`, VISE recharge le script automatiquement à chaud.

---

## Utilisation en jeu

### Raccourcis clavier (par défaut)

| Touche | Action |
| :--- | :--- |
| **`PageUp`** | **Inspecter** les planques dissoutes / en cooldown (lecture seule, affiche le nombre et le temps restant temps réel + en jeu) |
| **`PageDown`** | **Réinitialiser toutes** les planques dissoutes / en cooldown |

> Les touches `PageUp` / `PageDown` ont été choisies pour éviter tout conflit avec Vodka (`F9` / `F10`), Kerosene et VISE.

### Menu VISE (`Insert`)

Ouvrez le menu VISE avec **`Insert`** → **Extensions & Custom Menus** → **Hideout Cooldown Reset** :

1. **Inspect Hideout Cooldowns (PageUp)** — Scan lecture seule + détection de la planque la plus proche.
2. **Reset Nearest Hideout** — Réinitialise **uniquement** la planque la plus proche (rayon par défaut : 500 m).
3. **Reset All Disbanded Hideouts (PageDown)** — Réinitialise toutes les planques dissoutes / en cooldown.

### Astuce importante pour le respawn du gang

Après avoir réinitialisé une planque, le badge sur la carte redevient disponible, mais si vous êtes juste devant la zone, le moteur de streaming attend un rafraîchissement de zone pour faire réapparaître les PNJ :

> **Éloignez-vous d'environ 1 à 3 km (en conduisant ou par téléportation), puis revenez sur place : le gang et les ennemis réapparaîtront proprement.**

---

## Personnaliser les raccourcis

Ouvrez `scripts\hideout_cooldown_reset.luau` dans un éditeur de texte et modifiez le bloc `CONFIG` tout en haut du fichier :

```lua
local CONFIG = {
    inspect_key = 0x21,        -- PageUp (ex: 0x24 = Home, 0x77 = F8)
    inspect_key_name = "PageUp",

    reset_all_key = 0x22,      -- PageDown (ex: 0x23 = End)
    reset_all_key_name = "PageDown",

    debounce_ms = 1000,
    nearest_radius_m = 500.0,
}
```

Liste complète des codes de touches virtuelles Windows : [Microsoft Virtual-Key Codes](https://learn.microsoft.com/windows/win32/inputdev/virtual-key-codes).

---

## Sécurité & sauvegardes

- Avant d'installer ou tester tout mod modifiant l'état du monde, il est toujours recommandé de faire une copie de secours de vos sauvegardes :
  ```text
  %APPDATA%\app.skuza.vodka\data\<votre_id>\saves\
  ```
- Le script n'appelle **jamais** les natives destructrices (`_RESET_COMPOUND_SYSTEM`, `_GET_ALL_FACTION_TERRITORIES`).
- Tous les appels natifs sont protégés par `pcall`, et un rapport compact avant/après est enregistré dans `scripts\.data\hideout_cooldown_reset.json` ainsi que dans `vise.log`.

---

## Désinstallation

- Double-cliquez sur **`Uninstall.cmd`**, **ou**
- Supprimez simplement le fichier `scripts\hideout_cooldown_reset.luau` (et optionnellement `scripts\.data\hideout_cooldown_reset.json`).

---

## Fonctionnement technique

- **Découverte dynamique** : lit la table RAGE renvoyée par `MISC::_GET_ALL_TERRITORY_DATA` (les 69 compounds du jeu, **zéro hash codé en dur**).
- **Planque la plus proche** : croise `SCRIPT::_GET_NEAREST_ROBBERY_SITE` avec le champ `+0x28` de `MISC::_GET_METADATA_OF_COMPOUND` (mis en cache pour la session).
- **Séquence de réactivation vérifiée (5 étapes)** :
  1. `MISC::_SET_COOLDOWN_EXPIRY_TIME(compound, GET_GAME_TIMER)` (si cooldown temps réel actif)
  2. `MISC::_SET_RECOVERY_TIME_OF_COMPOUND(compound, 0)`
  3. `MISC::_SET_SCHEDULED_RESET_TIME_OF_COMPOUND(compound, 0)`
  4. `MISC::_SET_LOOTED_FLAGS_OF_COMPOUND(compound, 0)`
  5. `MISC::_SET_STATE_FLAG_OF_COMPOUND(compound, 10, false, 0x77E1632D)`

---

## English TL;DR

**GTA VI Hideout Cooldown Reset** is a standalone VISE 0.9+ Luau mod for GTA VI PC (Vodka) that inspects and resets *"Gang temporarily disbanded"* hideout cooldowns on demand (real-time cooldown, in-game recovery/reset timers, looted flags, and persistent disbanded state flag bit 10).

- **Install**: Run `Install.cmd` or drop `scripts/hideout_cooldown_reset.luau` into your Vodka `scripts\` folder.
- **Controls**: `PageUp` = Inspect, `PageDown` = Reset all disbanded hideouts, `Insert` → *Extensions & Custom Menus* → *Hideout Cooldown Reset* (Inspect / Reset Nearest / Reset All).
- **Respawn tip**: After resetting, move **~1–3 km away** and come back so the gang respawns cleanly.

---

## Licence

Distribué sous licence **MIT** — voir [`LICENSE`](LICENSE).
