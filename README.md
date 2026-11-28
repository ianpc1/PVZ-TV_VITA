# PVZTV-Vita

> **Idioma / Language:** [Español](#español) | [English](#english)

---

## Español

Port de **Plants vs. Zombies TV Touch (v1.1.5 + Homura)** para **PlayStation Vita** (`PVZTV0001`), basado en `pvz_touch_nx` y adaptado a VitaSDK, `vitaGL` y `kubridge`.

### Características
- **60 FPS bloqueados** a resolución nativa de PS Vita (`960×544`), sin OOMs.
- **Controles nativos de PS Vita:** D-pad casilla por casilla + stick analógico + pantalla táctil + preview semitransparente de plantas al plantar.
- **Interfaz PS Vita:** burbuja `icon0.png`, LiveArea (`bg.png`, `startup.png`, `pic0.png`), logo *Plants vs. Zombies Touch* con PS Vita, iconos de botones PlayStation (`✕ ○ △ □ L1 R1 START SELECT`), teclado nativo (`SceImeDialog`) y suspensión/reanudación limpia.
- **Carga acelerada (~34 s en 2.º arranque):** caché secuencial `texcache.bin`, decodificador PNG con ARM NEON (`libpng16`), caché negativo de rutas inexistentes y SFX PCM `.wav`.

### Requisitos
- `kubridge.skprx` y `fd_fix.skprx` (o `rePatch` compatible).
- `libshacccg.suprx` (para shaders de `vitaGL`).
- Tu propio APK (`PvZ-TV-v1.1.5-261124-release.apk`, disponible en [PlantsVsZombies-AndroidTV](https://github.com/ZombieYetis/PlantsVsZombies-AndroidTV)) optimizado en `ux0:data/pvztv/PvZ-TV-v1.1.5-vita-opt.apk`.
- *(Opcional, para texturas y fuentes traducidas)* Un APK de PvZ Android TV en tu idioma de preferencia (**preferentemente versión 4.0.5**).

### Compilación (Linux + VitaSDK)
```bash
export VITASDK=/path/to/vitasdk
export PATH=$VITASDK/bin:$PATH
cmake -B build -DCMAKE_TOOLCHAIN_FILE=$VITASDK/share/vita.toolchain.cmake
cmake --build build -j4
```
Esto genera `build/eboot.bin` y `build/pvztv_vita.vpk`.

### Preparación del APK optimizado (PC)
Descarga `PvZ-TV-v1.1.5-261124-release.apk` desde [PlantsVsZombies-AndroidTV](https://github.com/ZombieYetis/PlantsVsZombies-AndroidTV) y colócalo en `APK/`. Si quieres las texturas y fuentes en inglés, español u otro idioma, puedes usar **cualquier APK de PvZ Android TV en tu idioma de preferencia** (preferentemente 4.0.5) pasándolo como argumento a `inject_en_menu.py`:
```bash
python3 tools/shrink_fonts_apk.py
python3 tools/shrink_reanim_apk.py
python3 tools/inject_en_menu.py APK/tu_apk_idioma.apk   # opcional: inyecta texturas/fuentes de tu idioma
python3 tools/shrink_sfx_apk.py                         # convierte SFX .ogg -> .wav PCM
```
Copia `ux0_data/pvztv/PvZ-TV-v1.1.5-vita-opt.apk` a `ux0:data/pvztv/` e instala `build/pvztv_vita.vpk` con VitaShell.

### Controles en PS Vita
- **D-Pad / Stick izquierdo:** mover cursor (casilla por casilla con D-Pad).
- **✕:** plantar / recoger / confirmar.
- **○:** pala / volver.
- **L1 / R1:** cambiar de semilla.
- **△:** imán de soles / acción secundaria.
- **□:** cámara rápida.
- **START:** pausa.
- **SELECT:** barra de objetos especiales.
- **Pantalla táctil:** soporte táctil directo.

### Créditos
- **pvz_touch_nx:** wrapper original ARM32 Android para Nintendo Switch sobre el que se construye este port.
- **Homura / PvZ TV Touch Team:** mod y soporte de mando ([PlantsVsZombies-AndroidTV](https://github.com/ZombieYetis/PlantsVsZombies-AndroidTV)).
- **Rinnegatamante:** `vitaGL`.
- **TheOfficialFloW / Bythos:** `kubridge`, `fd_fix` y la base de carga de binarios Android en PS Vita.
- **Equipo de VitaSDK:** toolchain, `libpng16` NEON y librerías del sistema.
- **PopCap Games / Electronic Arts / Transmension:** creadores de *Plants vs. Zombies* y su versión Android TV.
- **PVZTV-Vita:** port, optimizaciones y adaptación a PS Vita por `ianpc1`.

> *Proyecto fan no oficial. No incluye archivos con derechos de autor del juego; necesitas tu propia copia del APK.*

---

## English

**Plants vs. Zombies TV Touch (v1.1.5 + Homura)** port for **PlayStation Vita** (`PVZTV0001`), based on `pvz_touch_nx` and adapted to VitaSDK, `vitaGL`, and `kubridge`.

### Features
- **Locked 60 FPS** at native PS Vita resolution (`960×544`), zero OOMs.
- **Native PS Vita controls:** tile-by-tile D-pad + analog stick + touchscreen + translucent planting preview.
- **Native PS Vita UI:** LiveArea bubble (`icon0.png`), background & splash (`bg.png`, `startup.png`, `pic0.png`), custom *Plants vs. Zombies Touch* PS Vita logo, PlayStation button prompts (`✕ ○ △ □ L1 R1 START SELECT`), native system keyboard (`SceImeDialog`), and clean suspend/resume handling.
- **Fast loading (~34 s on 2nd boot):** single-file sequential `texcache.bin`, ARM NEON `libpng16` PNG decoder, negative lookup cache, and uncompressed PCM `.wav` SFX.

### Requirements
- `kubridge.skprx` and `fd_fix.skprx` (or compatible `rePatch`).
- `libshacccg.suprx` (required for `vitaGL` shaders).
- Your own `PvZ-TV-v1.1.5-261124-release.apk` (available at [PlantsVsZombies-AndroidTV](https://github.com/ZombieYetis/PlantsVsZombies-AndroidTV)) optimized to `ux0:data/pvztv/PvZ-TV-v1.1.5-vita-opt.apk`.
- *(Optional, for translated textures & fonts)* Any PvZ Android TV APK in your preferred language (**preferably version 4.0.5**).

### Building (Linux + VitaSDK)
```bash
export VITASDK=/path/to/vitasdk
export PATH=$VITASDK/bin:$PATH
cmake -B build -DCMAKE_TOOLCHAIN_FILE=$VITASDK/share/vita.toolchain.cmake
cmake --build build -j4
```
Outputs `build/eboot.bin` and `build/pvztv_vita.vpk`.

### Preparing the Optimized APK (PC)
Download `PvZ-TV-v1.1.5-261124-release.apk` from [PlantsVsZombies-AndroidTV](https://github.com/ZombieYetis/PlantsVsZombies-AndroidTV) and place it in `APK/`. To inject English, Spanish, or another language's textures and fonts, pass **any PvZ Android TV APK in your preferred language** (preferably 4.0.5) to `inject_en_menu.py`:
```bash
python3 tools/shrink_fonts_apk.py
python3 tools/shrink_reanim_apk.py
python3 tools/inject_en_menu.py APK/your_language.apk   # optional: inject translated textures & fonts
python3 tools/shrink_sfx_apk.py                         # convert SFX .ogg -> PCM .wav
```
Copy `ux0_data/pvztv/PvZ-TV-v1.1.5-vita-opt.apk` to `ux0:data/pvztv/` and install `build/pvztv_vita.vpk` via VitaShell.

### PS Vita Controls
- **D-Pad / Left Stick:** move cursor (tile-by-tile with D-Pad).
- **✕:** plant / collect / confirm.
- **○:** shovel / back.
- **L1 / R1:** cycle seed packets.
- **△:** sun magnet / secondary action.
- **□:** fast-forward.
- **START:** pause.
- **SELECT:** special item bar.
- **Touchscreen:** direct touch input.

### Credits
- **pvz_touch_nx:** original ARM32 Android wrapper for Nintendo Switch that this port builds upon.
- **Homura / PvZ TV Touch Team:** mod and gamepad enhancements ([PlantsVsZombies-AndroidTV](https://github.com/ZombieYetis/PlantsVsZombies-AndroidTV)).
- **Rinnegatamante:** `vitaGL`.
- **TheOfficialFloW / Bythos:** `kubridge`, `fd_fix`, and PS Vita Android loader groundwork.
- **VitaSDK Team:** toolchain, NEON `libpng16`, and system libraries.
- **PopCap Games / Electronic Arts / Transmension:** original *Plants vs. Zombies* and Android TV edition.
- **PVZTV-Vita:** PS Vita port, optimizations, and native Vita integration by `ianpc1`.

> *Unofficial fan project. No copyrighted game files are included in this repository; you must provide your own APK.*
