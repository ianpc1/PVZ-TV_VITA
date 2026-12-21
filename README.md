# PVZTV-Vita

> **Language:** **English** | [Español](README.es.md)

**Plants vs. Zombies TV Touch (v1.1.5 + Homura)** port for **PlayStation Vita** (`PVZTV0001`), based on `pvz_touch_nx` and adapted to VitaSDK, `vitaGL`, and `kubridge`.

## Features
- **Locked 60 FPS** at native PS Vita resolution (`960×544`), zero OOMs.
- **Native PS Vita controls:** tile-by-tile D-pad + analog stick + touchscreen + translucent planting preview.
- **Native PS Vita UI:** LiveArea bubble (`icon0.png`), background & splash (`bg.png`, `startup.png`, `pic0.png`), custom *Plants vs. Zombies Touch* PS Vita logo, PlayStation button prompts (`✕ ○ △ □ L1 R1 START SELECT`), native system keyboard (`SceImeDialog`), and clean suspend/resume handling.
- **Fast loading (~16 s loading bar / ~22 s resource load on 2nd boot; ~77 s on 1st boot):** LZ4-compressed single-file `texcache.bin` (~91 MB), ARM NEON `libpng16` PNG decoder, negative lookup cache, and uncompressed PCM `.wav` SFX.

## Requirements
- `kubridge.skprx` and `fd_fix.skprx` (or compatible `rePatch`).
- `libshacccg.suprx` (required for `vitaGL` shaders).
- Your own PvZ-TV APK (available at [PlantsVsZombies-AndroidTV](https://github.com/ZombieYetis/PlantsVsZombies-AndroidTV)) optimized to `ux0:data/pvztv/PvZ-TV-vita-opt.apk`.
- *(Optional, for translated textures & fonts)* Any PvZ Android TV APK in your preferred language (**preferably version 4.0.5**).

## Building (Linux + VitaSDK)
Requires [VitaSDK](https://vitasdk.org/) and `vitaGL` built with `SOFTFP_ABI=1`:
```bash
cmake -B build
cmake --build build -j$(nproc)
```
Outputs `build/eboot.bin` and `build/pvztv_vita.vpk`.

## Preparing the Optimized APK (PC)
Download the latest PvZ-TV APK from [PlantsVsZombies-AndroidTV](https://github.com/ZombieYetis/PlantsVsZombies-AndroidTV) and run the all-in-one optimizer (optionally pass `--lang` with any PvZ Android TV APK in your preferred language, preferably 4.0.5):
```bash
# With translated textures & fonts (English / Spanish / etc., preferably 4.0.5):
python3 tools/build_vita_apk.py APK/PvZ-TV.apk --lang APK/your_language.apk

# Or base APK only:
python3 tools/build_vita_apk.py APK/PvZ-TV.apk
```
Copy `ux0_data/pvztv/PvZ-TV-vita-opt.apk` to `ux0:data/pvztv/` and install `build/pvztv_vita.vpk` via VitaShell.

## PS Vita Controls
- **D-Pad / Left Stick:** move cursor (tile-by-tile with D-Pad).
- **✕:** plant / collect / confirm.
- **○:** shovel / back.
- **L1 / R1:** cycle seed packets.
- **△:** sun magnet / secondary action.
- **□:** fast-forward.
- **START:** pause.
- **SELECT:** special item bar.
- **Touchscreen:** direct touch input.

## Configuration (`ux0:data/pvztv/config.ini`)
Generated automatically on first launch. Edit any key with the values below:

| Section | Key | Values (default first) | Effect |
|---|---|---|---|
| `[display]` | `fps_mode` | `unlocked`, `60`, `30` | `unlocked`: VSync off (max FPS); `60`: 60 Hz VSync; `30`: locked 30 FPS at normal speed |
| `[game]` | `language` | `english`, `chinese` | Game text language |
| `[game]` | `original_adventure_difficulty` | `true`, `false` | `true`: standard PvZ difficulty; `false`: uses `adventure_difficulty` |
| `[game]` | `adventure_difficulty` | `tv_touch`, `transmension`, `toumai`, `custom` | Difficulty preset (`custom` reads `data/files/properties/levels.xml`) |
| `[game]` | `xbox_pause_menu` | `true`, `false` | Xbox-style pause menu with extra options |
| `[game]` | `classic_shovel` | `true`, `false` | Shovel can dig up Pumpkins on their own |
| `[game]` | `show_seed_cooldown` | `false`, `true` | Show exact recharge timer on seed packets |
| `[game]` | `manual_collect` | `false`, `true` | Disable auto-collect of sun and coins |
| `[game]` | `advanced_pause` | `false`, `true` | Allow planting/digging while paused |
| `[game]` | `disable_item_bar` | `true`, `false` | Hide the TV special item bar |
| `[game]` | `xbox_music` | `false`, `true` | Use Xbox BGM instead of TV BGM |
| `[game]` | `dynamic_planting_preview` | `true`, `false` | Animated plant preview on hovered tile |
| `[game]` | `grey_imitater_plants` | `true`, `false` | Draw Imitater plants in grey |
| `[game]` | `show_house_on_main_menu` | `true`, `false` | Show the House / Leaderboards button |
| `[game]` | `mobile_cob_cannon_target` | `true`, `false` | Mobile-style Cob Cannon crosshair |
| `[game]` | `auto_center_cursor` | `false`, `true` | Snap cursor to tile center (for touch) |
| `[game]` | `seed_bank_on_top` | `true`, `false` | Keep seed bank drawn above everything |
| `[game]` | `hide_grass_and_poles` | `false`, `true` | Hide foreground grass and power poles |
| `[game]` | `no_trash_can_zombies` | `false`, `true` | Remove Trash Can Zombies in Survival |
| `[game]` | `skip_logo` / `touch_logo` / `button_pictures` | `false`/`true` | Skip PopCap intro, custom logo, button icons |
| `[controls]` | `swap_a_b` | `false`, `true` | Swap confirm/back buttons (`✕`/`○`) |
| `[controls]` | `scheme` | `xbox`, `tv` | Gamepad control scheme |
| `[touch]` | `second_finger_on_lawn` | `true`, `false` | Two-finger touch support |
| `[cheats]` | `game_speed` | `off`, `1.2`, `1.5`, `2`, `2.5`, `3`, `5`, `10` | Game speed multiplier |
| `[cheats]` | `show_plant_health` / `show_zombie_health` / `show_armor_health` | `false`, `true` | Show live HP numbers |
| `[cheats]` | `unlimited_sun` / `place_anywhere` / `seeds_no_recharge` / `plants_reload_instantly` / `mushrooms_awake` / `clear_fog` / `transparent_vases` / `zombies_cannot_enter_house` / `no_lawn_mowers` | `false`, `true` | Homura cheat toggles |
| `[debug]` | `debug_log` | `0`, `1`, `2`, `3` | `0`: off; `1`: basic (5s FPS + RAM usage + load time); `2`: deep FPS & hitch profiler (`>= 33 ms`); `3`: full verbose log (loading, I/O, texcache, FPS, OOM) |
| `[debug]` | `log_java_calls` | `false`, `true` | Log every JNI call (slow) |
| `[debug]` | `load_touch_mod` | `true`, `false` | `false`: launch vanilla PvZ TV without `libHomura.so` |
| `[debug]` | `mod_from_apk` | `false`, `true` | Load `libHomura.so` straight from the APK |

## Credits
- **pvz_touch_nx:** original ARM32 Android wrapper for Nintendo Switch that this port builds upon.
- **Homura / PvZ TV Touch Team:** mod and gamepad enhancements ([PlantsVsZombies-AndroidTV](https://github.com/ZombieYetis/PlantsVsZombies-AndroidTV)).
- **Rinnegatamante:** `vitaGL`.
- **TheOfficialFloW / Bythos:** `kubridge`, `fd_fix`, and PS Vita Android loader groundwork.
- **VitaSDK Team:** toolchain, NEON `libpng16`, and system libraries.
- **PopCap Games / Electronic Arts / Transmension:** original *Plants vs. Zombies* and Android TV edition.

> *Unofficial fan project. No copyrighted game files are included in this repository; you must provide your own APK.*
