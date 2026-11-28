# PVZTV-Vita

Port de **Plants vs. Zombies TV Touch (v1.1.5 + Homura)** para **PlayStation Vita** (`PVZTV0001`), basado en [pvz_touch_nx](https://github.com/) y adaptado a VitaSDK, `vitaGL` y `kubridge`.

## Características
- **60 FPS bloqueados** a resolución nativa de PS Vita (`960×544`), 0 OOMs.
- **Controles nativos de PS Vita:** D-pad casilla por casilla + stick analógico + pantalla táctil + preview semitransparente de plantas al plantar.
- **Interfaz PS Vita:** burbuja `icon0.png`, LiveArea (`bg.png`, `startup.png`, `pic0.png`), logo *Plants vs. Zombies Touch* con PS Vita, iconos de botones PlayStation (`✕ ○ △ □ L1 R1 START SELECT`), teclado nativo (`SceImeDialog`) y suspensión/reanudación limpia.
- **Carga acelerada (~34 s en 2.º arranque):** caché secuencial `texcache.bin`, decodificador PNG con ARM NEON (`libpng16`), caché negativo de rutas inexistentes y SFX PCM `.wav`.

## Requisitos en PS Vita
- `kubridge.skprx` y `fd_fix.skprx` (o `rePatch` compatible).
- `libshacccg.suprx` (para shaders de `vitaGL`).
- Tu propio APK (`PvZ-TV-v1.1.5-261124-release.apk`, disponible en [PlantsVsZombies-AndroidTV](https://github.com/ZombieYetis/PlantsVsZombies-AndroidTV)) optimizado en `ux0:data/pvztv/PvZ-TV-v1.1.5-vita-opt.apk`.
- *(Opcional, para texturas y fuentes traducidas)* Un APK de PvZ Android TV en tu idioma de preferencia (**preferentemente versión 4.0.5**).

## Compilación (Linux + VitaSDK)
```bash
export VITASDK=/path/to/vitasdk
export PATH=$VITASDK/bin:$PATH
cmake -B build -DCMAKE_TOOLCHAIN_FILE=$VITASDK/share/vita.toolchain.cmake
cmake --build build -j4
```
Esto genera `build/eboot.bin` y `build/pvztv_vita.vpk`.

## Preparación del APK optimizado (PC)
Descarga `PvZ-TV-v1.1.5-261124-release.apk` desde [PlantsVsZombies-AndroidTV](https://github.com/ZombieYetis/PlantsVsZombies-AndroidTV) y colócalo en `APK/`. Si quieres las texturas y fuentes en inglés, español u otro idioma, puedes usar **cualquier APK de PvZ Android TV en tu idioma de preferencia** pasándolo como argumento a `inject_en_menu.py`:
```bash
python3 tools/shrink_fonts_apk.py
python3 tools/shrink_reanim_apk.py
python3 tools/inject_en_menu.py APK/tu_apk_idioma.apk   # opcional: inyecta texturas/fuentes de tu idioma
python3 tools/shrink_sfx_apk.py                         # convierte SFX .ogg -> .wav PCM
```
Copia `ux0_data/pvztv/PvZ-TV-v1.1.5-vita-opt.apk` a `ux0:data/pvztv/` e instala `build/pvztv_vita.vpk` con VitaShell.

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
