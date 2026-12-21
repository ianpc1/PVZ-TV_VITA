# PVZTV-Vita

> **Idioma:** [English](README.md) | **Español**

Port de **Plants vs. Zombies TV Touch (v1.1.5 + Homura)** para **PlayStation Vita** (`PVZTV0001`), basado en `pvz_touch_nx` y adaptado a VitaSDK, `vitaGL` y `kubridge`.

## Características
- **60 FPS bloqueados** a resolución nativa de PS Vita (`960×544`), sin OOMs.
- **Controles nativos de PS Vita:** D-pad casilla por casilla + stick analógico + pantalla táctil + preview semitransparente de plantas al plantar.
- **Interfaz PS Vita:** burbuja `icon0.png`, LiveArea (`bg.png`, `startup.png`, `pic0.png`), logo *Plants vs. Zombies Touch* con PS Vita, iconos de botones PlayStation (`✕ ○ △ □ L1 R1 START SELECT`), teclado nativo (`SceImeDialog`) y suspensión/reanudación limpia.
- **Carga acelerada (~16 s en pantalla de Loading / ~22 s de carga de recursos en 2.º arranque; ~77 s en 1.º arranque):** caché secuencial `texcache.bin` comprimido con LZ4 (~91 MB), decodificador PNG con ARM NEON (`libpng16`), caché negativo de rutas inexistentes y SFX PCM `.wav`.

## Requisitos
- `kubridge.skprx` y `fd_fix.skprx` (o `rePatch` compatible).
- `libshacccg.suprx` (para shaders de `vitaGL`).
- Tu propio APK de PvZ-TV (disponible en [PlantsVsZombies-AndroidTV](https://github.com/ZombieYetis/PlantsVsZombies-AndroidTV)) optimizado en `ux0:data/pvztv/PvZ-TV-vita-opt.apk`.
- *(Opcional, para texturas y fuentes traducidas)* Un APK de PvZ Android TV en tu idioma de preferencia (**preferentemente versión 4.0.5**).

## Compilación (Linux + VitaSDK)
Requiere [VitaSDK](https://vitasdk.org/) y `vitaGL` compilado con `SOFTFP_ABI=1`:
```bash
cmake -B build
cmake --build build -j$(nproc)
```
Esto genera `build/eboot.bin` y `build/pvztv_vita.vpk`.

## Preparación del APK optimizado (PC)
Descarga la última versión del APK desde [PlantsVsZombies-AndroidTV](https://github.com/ZombieYetis/PlantsVsZombies-AndroidTV) y ejecuta el script unificado (puedes añadir `--lang` con cualquier APK de PvZ Android TV en tu idioma de preferencia, preferentemente 4.0.5):
```bash
# Con idioma traducido (inglés / español / etc., preferentemente 4.0.5):
python3 tools/build_vita_apk.py APK/PvZ-TV.apk --lang APK/tu_apk_idioma.apk

# O solo con el APK base:
python3 tools/build_vita_apk.py APK/PvZ-TV.apk
```
Copia `ux0_data/pvztv/PvZ-TV-vita-opt.apk` a `ux0:data/pvztv/` e instala `build/pvztv_vita.vpk` con VitaShell.

## Controles en PS Vita
- **D-Pad / Stick izquierdo:** mover cursor (casilla por casilla con D-Pad).
- **✕:** plantar / recoger / confirmar.
- **○:** pala / volver.
- **L1 / R1:** cambiar de semilla.
- **△:** imán de soles / acción secundaria.
- **□:** cámara rápida.
- **START:** pausa.
- **SELECT:** barra de objetos especiales.
- **Pantalla táctil:** soporte táctil directo.

## Configuración (`ux0:data/pvztv/config.ini`)
Se crea automáticamente en el primer arranque. Valores válidos por opción:

| Sección | Opción | Valores (primero = defecto) | Qué hace |
|---|---|---|---|
| `[display]` | `fps_mode` | `unlocked`, `60`, `30` | `unlocked`: sin VSync (máximos FPS); `60`: VSync 60 Hz; `30`: 30 FPS bloqueados a velocidad normal |
| `[game]` | `language` | `english`, `chinese` | Idioma de textos del juego |
| `[game]` | `original_adventure_difficulty` | `true`, `false` | `true`: dificultad clásica de PvZ; `false`: usa `adventure_difficulty` |
| `[game]` | `adventure_difficulty` | `tv_touch`, `transmension`, `toumai`, `custom` | Dificultad (`custom` lee `data/files/properties/levels.xml`) |
| `[game]` | `xbox_pause_menu` | `true`, `false` | Menú de pausa estilo Xbox con más opciones |
| `[game]` | `classic_shovel` | `true`, `false` | Permite desenterrar Calabazas con la pala |
| `[game]` | `show_seed_cooldown` | `false`, `true` | Muestra el tiempo exacto de recarga en las semillas |
| `[game]` | `manual_collect` | `false`, `true` | Desactiva la recogida automática de soles y monedas |
| `[game]` | `advanced_pause` | `false`, `true` | Permite plantar y cavar estando en pausa |
| `[game]` | `disable_item_bar` | `true`, `false` | Oculta la barra de objetos especiales de TV |
| `[game]` | `xbox_music` | `false`, `true` | Usa música de Xbox en lugar de la de TV |
| `[game]` | `dynamic_planting_preview` | `true`, `false` | Preview animada de la planta bajo el cursor |
| `[game]` | `grey_imitater_plants` | `true`, `false` | Dibuja las plantas imitadas en gris |
| `[game]` | `show_house_on_main_menu` | `true`, `false` | Muestra la Casa / Estadísticas en el menú principal |
| `[game]` | `mobile_cob_cannon_target` | `true`, `false` | Mira de Mazorcañón estilo móvil |
| `[game]` | `auto_center_cursor` | `false`, `true` | Centra el cursor en la casilla (para táctil) |
| `[game]` | `seed_bank_on_top` | `true`, `false` | Mantiene la barra de semillas siempre encima |
| `[game]` | `hide_grass_and_poles` | `false`, `true` | Oculta el césped y postes del primer plano |
| `[game]` | `no_trash_can_zombies` | `false`, `true` | Quita los Zombis Basurero en Supervivencia |
| `[game]` | `skip_logo` / `touch_logo` / `button_pictures` | `false`/`true` | Saltar logo PopCap, logo Touch e iconos de botones |
| `[controls]` | `swap_a_b` | `false`, `true` | Intercambia aceptar/volver (`✕`/`○`) |
| `[controls]` | `scheme` | `xbox`, `tv` | Esquema de controles del mando |
| `[touch]` | `second_finger_on_lawn` | `true`, `false` | Soporte de segundo dedo en el césped |
| `[cheats]` | `game_speed` | `off`, `1.2`, `1.5`, `2`, `2.5`, `3`, `5`, `10` | Multiplicador de velocidad de juego |
| `[cheats]` | `show_plant_health` / `show_zombie_health` / `show_armor_health` | `false`, `true` | Muestra la vida (HP) en pantalla |
| `[cheats]` | `unlimited_sun` / `place_anywhere` / `seeds_no_recharge` / `plants_reload_instantly` / `mushrooms_awake` / `clear_fog` / `transparent_vases` / `zombies_cannot_enter_house` / `no_lawn_mowers` | `false`, `true` | Trucos integrados de Homura |
| `[debug]` | `debug_log` | `0`, `1`, `2`, `3` | `0`: desactivado; `1`: básico (resumen cada 5 s de FPS + RAM + tiempo de carga); `2`: perfilador profundo de FPS y tirones (`>= 33 ms`); `3`: log completo (carga, I/O, texcache, FPS, OOM) |
| `[debug]` | `log_java_calls` | `false`, `true` | Registra cada llamada JNI (lento) |
| `[debug]` | `load_touch_mod` | `true`, `false` | `false`: arranca PvZ TV original sin `libHomura.so` |
| `[debug]` | `mod_from_apk` | `false`, `true` | Carga `libHomura.so` directamente desde el APK |

## Créditos
- **pvz_touch_nx:** wrapper original ARM32 Android para Nintendo Switch sobre el que se construye este port.
- **Homura / PvZ TV Touch Team:** mod y soporte de mando ([PlantsVsZombies-AndroidTV](https://github.com/ZombieYetis/PlantsVsZombies-AndroidTV)).
- **Rinnegatamante:** `vitaGL`.
- **TheOfficialFloW / Bythos:** `kubridge`, `fd_fix` y la base de carga de binarios Android en PS Vita.
- **Equipo de VitaSDK:** toolchain, `libpng16` NEON y librerías del sistema.
- **PopCap Games / Electronic Arts / Transmension:** creadores de *Plants vs. Zombies* y su versión Android TV.

> *Proyecto fan no oficial. No incluye archivos con derechos de autor del juego; necesitas tu propia copia del APK.*
