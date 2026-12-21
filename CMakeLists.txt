cmake_minimum_required(VERSION 3.14)
set(CMAKE_POLICY_VERSION_MINIMUM 3.5 CACHE STRING "Minimum policy version for legacy SDK scripts")

if (NOT DEFINED ENV{VITASDK} AND NOT DEFINED CMAKE_TOOLCHAIN_FILE)
  message(FATAL_ERROR "Define VITASDK (e.g. export VITASDK=$HOME/vitasdk).")
endif ()
set(CMAKE_TOOLCHAIN_FILE "$ENV{VITASDK}/share/vita.toolchain.cmake" CACHE PATH "Toolchain file")

project(pvztv_vita C ASM)
include("${VITASDK}/share/vita.cmake" REQUIRED)

set(VITA_APP_NAME "PvZ TV Touch")
set(VITA_TITLEID  "PVZTV0001")
set(VITA_VPKNAME  "pvztv_vita")
set(VITA_VERSION  "00.01")
# ATTRIBUTE2=12 enables extended RAM (high-mem mode) on PS Vita
set(VITA_MKSFOEX_FLAGS "-d ATTRIBUTE2=12")

# Use SOFTFP_ABI=1 vitaGL (checks VitaSDK default or sibling Rayman-Fiesta-Run-vita, or pass -DVITAGL_DIR=...)
set(VITAGL_DIR "${CMAKE_CURRENT_SOURCE_DIR}/../Rayman-Fiesta-Run-vita/vendor/vitaGL" CACHE PATH "Path containing SOFTFP_ABI=1 libvitaGL.a")
if (NOT EXISTS "${VITAGL_DIR}/libvitaGL.a" AND EXISTS "$ENV{VITASDK}/arm-vita-eabi/lib/libvitaGL.a")
  set(VITAGL_DIR "$ENV{VITASDK}/arm-vita-eabi/lib")
endif ()
if (NOT EXISTS "${VITAGL_DIR}/libvitaGL.a")
  message(FATAL_ERROR "SOFTFP_ABI=1 libvitaGL.a not found. Install vitaGL (SOFTFP_ABI=1) to VitaSDK or pass -DVITAGL_DIR=/path/to/vitaGL")
endif ()

set(PVZ_DIR "${CMAKE_CURRENT_SOURCE_DIR}/pvz_touch_nx")
set(PVZ_SRC "${PVZ_DIR}/source")
set(RT_SRC  "${PVZ_DIR}/runtime/source")

include_directories(
  "${CMAKE_CURRENT_SOURCE_DIR}/vita/include"
  "${PVZ_SRC}"
  "${RT_SRC}"
  "${PVZ_DIR}/tools/host"
  "${VITAGL_DIR}/source"
)

set(COMMON_FLAGS "-march=armv7-a -mfpu=neon -mfloat-abi=softfp -O2 -g -D_GNU_SOURCE -D__VITA__ -DDCR_GL_MESA=1 -DPORT_PAYLOAD_NAME=\\\"pvztv_vita\\\" -DRT_TIME_FREEZE_WATCH=0")
set(CMAKE_C_FLAGS   "${CMAKE_C_FLAGS} ${COMMON_FLAGS} -Wl,-q -Wl,--no-warn-mismatch -Wall -Wno-unused-parameter -Wno-unused-function -Wno-missing-field-initializers -Wno-pointer-sign -Wno-sign-compare")
set(CMAKE_ASM_FLAGS "${CMAKE_ASM_FLAGS} -march=armv7-a -mfpu=neon -mfloat-abi=softfp -I\"${PVZ_DIR}\"")

add_executable(${CMAKE_PROJECT_NAME}
  # --- PS Vita platform layer ---
  vita/source/vita_main.c
  vita/source/vita_platform.c
  vita/source/vita_so_util.c
  vita/source/vita_pvz_loader.c
  vita/source/vita_gl.c
  vita/source/vita_audout.c
  vita/source/vita_pad.c
  vita/source/vita_pthread.c
  vita/source/vita_bionic_math.c
  vita/source/vita_zlib.c
  vita/source/vita_pvz_stubs.c
  vita/source/vita_res.S
  vita/source/hardfp_bridge.c
  vita/source/vita_png_neon.c
  vita/source/vita_swkbd.c
  # --- Host miniz shim over real VitaSDK libz ---
  ${PVZ_DIR}/tools/host/miniz_host.c
  # --- Reused PvZ game layer (unchanged from pvz_touch_nx) ---
  ${PVZ_SRC}/pvz_main.c
  ${PVZ_SRC}/pvz_boot.c
  ${PVZ_SRC}/pvz_java.c
  ${PVZ_SRC}/pvz_input.c
  ${PVZ_SRC}/pvz_audio.c
  ${PVZ_SRC}/pvz_text.c
  ${PVZ_SRC}/pvz_ui.c
  ${PVZ_SRC}/pvz_strings.c
  ${PVZ_SRC}/pvz_english.c
  ${PVZ_SRC}/pvz_setup_plan.c
  ${PVZ_SRC}/dcr_config.c
  ${PVZ_SRC}/imports.c
  # --- Reused android32 runtime (unchanged from pvz_touch_nx/runtime) ---
  ${RT_SRC}/kuser.S
  ${RT_SRC}/bionic_setjmp.S
  ${RT_SRC}/jni_core.c
  ${RT_SRC}/android_ndk.c
  ${RT_SRC}/imports_lookup.c
  ${RT_SRC}/bionic_core.c
  ${RT_SRC}/bionic_cxx.c
  ${RT_SRC}/bionic_dl.c
  ${RT_SRC}/bionic_extra.c
  ${RT_SRC}/bionic_io.c
  ${RT_SRC}/bionic_mem.c
  ${RT_SRC}/bionic_net.c
  ${RT_SRC}/bionic_printf.c
  ${RT_SRC}/bionic_sha1.c
  ${RT_SRC}/bionic_signal.c
  ${RT_SRC}/bionic_stdio.c
  ${RT_SRC}/bionic_time.c
  ${RT_SRC}/bionic_wchar.c
  ${RT_SRC}/codespace.c
  ${RT_SRC}/dcr_path.c
  ${RT_SRC}/dcr_dircache.c
  vita/source/vita_apkcache.c
  ${RT_SRC}/dcr_manifest.c
  ${RT_SRC}/dcr_setup.c
  ${RT_SRC}/opensles.c
  ${RT_SRC}/rt_apkfind.c
  ${RT_SRC}/rt_cfg.c
  ${RT_SRC}/rt_migrate.c
)

# hardfp_bridge.c and vita_png_neon.c MUST be compiled with -mfloat-abi=hard to call VitaSDK libm/libc/libpng/mathneon
set_source_files_properties(vita/source/hardfp_bridge.c vita/source/vita_png_neon.c PROPERTIES COMPILE_FLAGS "-mfloat-abi=hard")
target_link_options(${CMAKE_PROJECT_NAME} PRIVATE
  "-Wl,-z,max-page-size=0x10000"
  "-Wl,--wrap=sincosf_c"
  "-Wl,--wrap=_svfprintf_r"
  "-Wl,--wrap=_vfprintf_r"
)

target_link_libraries(${CMAKE_PROJECT_NAME}
  -Wl,--whole-archive pthread -Wl,--no-whole-archive
  "${VITAGL_DIR}/libvitaGL.a"
  vitashark
  SceShaccCgExt
  taihen_stub
  stdc++
  supc++
  SceShaccCg_stub
  mathneon
  png
  z
  m
  kubridge_stub
  SceAppMgr_stub
  SceCtrl_stub
  SceTouch_stub
  SceDisplay_stub
  SceSysmodule_stub
  ScePower_stub
  SceKernelDmacMgr_stub
  SceGxm_stub
  SceCommonDialog_stub
  SceAppUtil_stub
  SceAudio_stub
  SceIofilemgr_stub
  SceIme_stub
  SceNet_stub
  SceNetCtl_stub
)

vita_create_self(eboot.bin ${CMAKE_PROJECT_NAME} UNSAFE NOASLR)
vita_create_vpk(${VITA_VPKNAME}.vpk ${VITA_TITLEID} eboot.bin
  VERSION ${VITA_VERSION}
  NAME ${VITA_APP_NAME}
  FILE vita/sce_sys/icon0.png sce_sys/icon0.png
  FILE vita/sce_sys/pic0.png sce_sys/pic0.png
  FILE vita/sce_sys/livearea/contents/bg.png sce_sys/livearea/contents/bg.png
  FILE vita/sce_sys/livearea/contents/startup.png sce_sys/livearea/contents/startup.png
  FILE vita/sce_sys/livearea/contents/template.xml sce_sys/livearea/contents/template.xml
)
