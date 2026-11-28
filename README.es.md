# PVZTV-Vita

> **Idioma:** [English](README.md) | **Español**

Port de **Plants vs. Zombies TV Touch (v1.1.5 + Homura)** para **PlayStation Vita** (`PVZTV0001`), basado en `pvz_touch_nx` y adaptado a VitaSDK, `vitaGL` y `kubridge`.

## Características
- **60 FPS bloqueados** a resolución nativa de PS Vita (`960×544`), sin OOMs.
- **Controles nativos de PS Vita:** D-pad casilla por casilla + stick analógico + pantalla táctil + preview semitransparente de plantas al plantar.
- **Interfaz PS Vita:** burbuja `icon0.png`, LiveArea (`bg.png`, `startup.png`, `pic0.png`), logo *Plants vs. Zombies Touch* con PS Vita, iconos de botones PlayStation (`✕ ○ △ □ L1 R1 START SELECT`), teclado nativo (`SceImeDialog`) y suspensión/reanudación limpia.
- **Carga acelerada (~34 s en 2.º arranque):** caché secuencial `texcache.bin`, decodificador PNG con ARM NEON (`libpng16`), caché negativo de rutas inexistentes y SFX PCM `.wav`.

## Requisitos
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
Descarga `PvZ-TV-v1.1.5-261124-release.apk` desde [PlantsVsZombies-AndroidTV](https://github.com/ZombieYetis/PlantsVsZombies-AndroidTV) y ejecuta el script unificado (puedes añadir `--lang` con cualquier APK de PvZ Android TV en tu idioma de preferencia, preferentemente 4.0.5):
```bash
# Con idioma traducido (inglés / español / etc., preferentemente 4.0.5):
python3 tools/build_vita_apk.py APK/PvZ-TV-v1.1.5-261124-release.apk --lang APK/tu_apk_idioma.apk

# O solo con el APK base:
python3 tools/build_vita_apk.py APK/PvZ-TV-v1.1.5-261124-release.apk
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

## Créditos
- **pvz_touch_nx:** wrapper original ARM32 Android para Nintendo Switch sobre el que se construye este port.
- **Homura / PvZ TV Touch Team:** mod y soporte de mando ([PlantsVsZombies-AndroidTV](https://github.com/ZombieYetis/PlantsVsZombies-AndroidTV)).
- **Rinnegatamante:** `vitaGL`.
- **TheOfficialFloW / Bythos:** `kubridge`, `fd_fix` y la base de carga de binarios Android en PS Vita.
- **Equipo de VitaSDK:** toolchain, `libpng16` NEON y librerías del sistema.
- **PopCap Games / Electronic Arts / Transmension:** creadores de *Plants vs. Zombies* y su versión Android TV.
- **PVZTV-Vita:** port, optimizaciones y adaptación a PS Vita por `ianpc1`.

> *Proyecto fan no oficial. No incluye archivos con derechos de autor del juego; necesitas tu propia copia del APK.*
