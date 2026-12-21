/* vita/source/vita_main.c -- PS Vita entry point for Plants vs. Zombies TV Touch */
#include <psp2/apputil.h>
#include <psp2/common_dialog.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/power.h>
#include <psp2/sysmodule.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "config.h"
#include "dcr_apkcache.h"
#include "dcr_config.h"
#include "dcr_path.h"
#include "dcr_time.h"
#include "error.h"
#include "pvz.h"
#include "rt_apkfind.h"
#include "rt_applet.h"
#include "rt_settings.h"
#include "rt_window.h"
#include "util.h"

/* Extended heap size (requires ATTRIBUTE2=12 in param.sfo for high-mem mode on Vita).
 * 334 MB + 128 KB main stack + 64 KB hook pool leaves ~18.8 MB main RAM for kubridge + vitaGL + 320 KB thread stacks. */
int _newlib_heap_size_user = 334 * 1024 * 1024;
unsigned int sceUserMainThreadStackSize = 128 * 1024;
/* Keep segment 0 away from the end of a 64 KB page so vita-elf-create has room for SCE metadata. */
static const uint8_t k_velf_seg0_pad[4096] __attribute__((used)) = {1};

extern int port_load(const char *apk);
extern void port_run(void);
extern void vita_set_apk_role_path(int role, const char *path);
extern void vita_log_enable(int on);

static void mkdir_p(const char *path) {
  sceIoMkdir(path, 0777);
}

int main(int argc, char *argv[]) {
  (void)argc; (void)argv;

  /* Max Vita clocks for smooth loading and play */
  scePowerSetArmClockFrequency(444);
  scePowerSetBusClockFrequency(222);
  scePowerSetGpuClockFrequency(222);
  scePowerSetGpuXbarClockFrequency(166);

  sceSysmoduleLoadModule(SCE_SYSMODULE_NET);
  sceSysmoduleLoadModule(SCE_SYSMODULE_IME);

  /* Required once before SceImeDialog (native PS Vita keyboard) can open */
  SceAppUtilInitParam app_init;
  SceAppUtilBootParam app_boot;
  memset(&app_init, 0, sizeof app_init);
  memset(&app_boot, 0, sizeof app_boot);
  sceAppUtilInit(&app_init, &app_boot);
  SceCommonDialogConfigParam cd_cfg;
  sceCommonDialogConfigParamInit(&cd_cfg);
  sceCommonDialogSetConfigParam(&cd_cfg);

  const char *root = "ux0:data/pvztv";
  mkdir_p("ux0:data");
  mkdir_p(root);

  dcr_set_game_root(root);
  log_init(root);
  dcr_time_init();

  debugPrintf("==========================================================\n");
  debugPrintf("PVZTV-Vita Build 1 starting (root=%s)\n", root);
  SceKernelFreeMemorySizeInfo fmem;
  fmem.size = sizeof fmem;
  if (sceKernelGetFreeMemorySize(&fmem) == 0)
    debugPrintf("[vita] free mem: main=%u MB cdram=%u MB phycont=%u MB\n",
                (unsigned)(fmem.size_user >> 20), (unsigned)(fmem.size_cdram >> 20),
                (unsigned)(fmem.size_phycont >> 20));
  debugPrintf("==========================================================\n");

  dcr_path_prepare_dirs();
  dcr_config_load();
  vita_log_enable(dcr_config()->debug_log);
  /* Force PS Vita native 960x544 resolution for Build 1 */
  dcr_window_set_size(960, 544);

  /* Locate APK(s) in ux0:data/pvztv/ */
  const RtApkRole roles[] = {PORT_APK_ROLES};
  RtApkEnv env = {NULL, debugPrintf, 1};
  RtApkFound found;
  memset(&found, 0, sizeof found);
  int rc = rt_apk_find(root, roles, (int)(sizeof(roles) / sizeof(roles[0])), &env, &found);
  if (rc == 0 && found.path[0][0]) {
    dcr_set_apk_path(found.path[0]);
    dcr_apkcache_set_path(found.path[0]);
    vita_set_apk_role_path(0, found.path[0]);
    if (found.path[1][0])
      vita_set_apk_role_path(1, found.path[1]);
    debugPrintf("[vita] game APK: %s\n", found.path[0]);
  } else {
    debugPrintf("[vita] WARNING: no game APK found in %s (summary: %s)\n", root, found.summary);
    debugPrintf("[vita] attempting to load pre-extracted .so files directly\n");
  }

  if (found.path[0][0]) {
    debugPrintf("[timing] entering port_load (setup + so_load)\n");
    port_load(found.path[0]);
    debugPrintf("[timing] port_load done\n");
  } else {
    if (pvz_load_modules() != 0)
      fatal_error("No APK and could not load .so files from %s", root);
  }

  debugPrintf("[timing] entering port_run (constructors + activity + vitaGL)\n");
  rt_applet_start();
  port_run();
  rt_applet_stop();

  log_flush_ring();
  sceKernelExitProcess(0);
  return 0;
}
