/* vita/source/vita_platform.c -- PS Vita implementations of the remaining Switch runtime modules:
 * util (debug.log + ring buffer), error, rt_window, rt_applet, dcr_sched, dcr_boost,
 * watchdog, exc_handler, code_flush, selfproc, rt_boot, host_compat.
 */
#include <kubridge.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/power.h>
#include <stdarg.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <switch.h>
#include <time.h>

#include "code_flush.h"
#include "dcr_boost.h"
#include "dcr_path.h"
#include "dcr_sched.h"
#include "error.h"
#include "exc_handler.h"
#include "rt_applet.h"
#include "rt_boot.h"
#include "rt_window.h"
#include "selfproc.h"
#include "so_util.h"
#include "util.h"
#include "watchdog.h"

/* ================================================================ logging */
static char g_log_path[300] = "ux0:data/pvztv/debug.log";
static Mutex g_log_lock;
/* Buffer logs in 64 KB RAM ring by default (auto-flushes when full + on quit/crash)
 * instead of fopen/fwrite/fclose per line (~15 ms microSD stall per line during boot). */
static volatile int g_log_quiet = 1;
static volatile int g_log_enabled = 0;
static volatile int g_log_mode = 0; /* 0=off, 1=basic, 2=fps, 3=full */
static u64 g_boot_us;
void (*dcr_log_tap)(const char *line) = NULL;

#define RING_SZ (64 * 1024)
static char g_ring[RING_SZ];
static size_t g_ring_pos;

void log_init(const char *root) {
  g_boot_us = (u64)sceKernelGetProcessTimeWide();
  time_t now = time(NULL);
  struct tm tm;
  if (localtime_r(&now, &tm)) {
    snprintf(g_log_path, sizeof g_log_path, "%s/debug_%04d%02d%02d_%02d%02d%02d.log",
             root, tm.tm_year + 1900, tm.tm_mon + 1, tm.tm_mday,
             tm.tm_hour, tm.tm_min, tm.tm_sec);
  } else {
    snprintf(g_log_path, sizeof g_log_path, "%s/debug_%llu.log",
             root, (unsigned long long)now);
  }
}

static void log_write_raw(const void *data, size_t len, int trunc) {
  int flags = SCE_O_WRONLY | SCE_O_CREAT | (trunc ? SCE_O_TRUNC : SCE_O_APPEND);
  SceUID fd = sceIoOpen(g_log_path, flags, 0666);
  if (fd >= 0) {
    if (len > 0) sceIoWrite(fd, data, len);
    sceIoClose(fd);
  }
}

void vita_log_enable(int on) {
  g_log_mode = on;
  g_log_enabled = on > 0 ? 1 : 0;
  if (g_log_enabled) {
    log_write_raw("", 0, 1);
    log_flush_ring();
  } else {
    mutexLock(&g_log_lock);
    g_ring_pos = 0;
    mutexUnlock(&g_log_lock);
  }
}

void log_set_quiet(int quiet) { g_log_quiet = quiet; }

void log_flush_ring(void) {
  if (!g_log_enabled) {
    mutexLock(&g_log_lock);
    g_ring_pos = 0;
    mutexUnlock(&g_log_lock);
    return;
  }
  mutexLock(&g_log_lock);
  if (g_ring_pos > 0) {
    log_write_raw(g_ring, g_ring_pos, 0);
    g_ring_pos = 0;
  }
  mutexUnlock(&g_log_lock);
}

size_t log_ring_tail(char *dst, size_t cap) {
  if (!dst || !cap) return 0;
  mutexLock(&g_log_lock);
  size_t n = g_ring_pos < cap - 1 ? g_ring_pos : cap - 1;
  memcpy(dst, g_ring + (g_ring_pos - n), n);
  mutexUnlock(&g_log_lock);
  dst[n] = 0;
  return n;
}

uint32_t log_lock_word(void) { return 0; }

void debugPrintf(const char *fmt, ...) {
  char buf[1024];
  u64 now_us = (u64)sceKernelGetProcessTimeWide();
  unsigned long ms = g_boot_us && now_us >= g_boot_us ? (unsigned long)((now_us - g_boot_us) / 1000ull) : 0ul;
  int pre = snprintf(buf, sizeof buf, "[+%6lu ms] ", ms);
  if (pre < 0) pre = 0;
  va_list ap;
  va_start(ap, fmt);
  int n = vsnprintf(buf + pre, sizeof(buf) - (size_t)pre, fmt, ap);
  va_end(ap);
  if (n <= 0) return;
  n += pre;
  if (n >= (int)sizeof buf) n = (int)sizeof buf - 1;
  if (dcr_log_tap) dcr_log_tap(buf);

  if (g_log_enabled && g_log_mode != 3) {
    const char *msg = buf + pre;
    int keep = 0;
    if (g_log_mode == 1) { /* basic: 5s FPS + RAM + load summary + OOM */
      keep = !strncmp(msg, "[fps]", 5) || !strncmp(msg, "[boot]", 6) ||
             !strncmp(msg, "[vita]", 6) || !strncmp(msg, "[mem]", 5) ||
             !strncmp(msg, "[oom]", 5) || !strncmp(msg, "[config]", 8) ||
             !strncmp(msg, "[timing]", 8) || !strncmp(msg, "[texcache]", 10) ||
             strstr(msg, "Resource Loading Time") != NULL;
    } else if (g_log_mode == 2) { /* fps: deep FPS & hitch profiler */
      keep = !strncmp(msg, "[fps", 4) || !strncmp(msg, "[gl]", 4) ||
             !strncmp(msg, "[oom]", 5) || !strncmp(msg, "[vita]", 6) ||
             !strncmp(msg, "[mem]", 5) || !strncmp(msg, "[config]", 8) ||
             strstr(msg, "performance]") != NULL ||
             strstr(msg, "Resource Loading Time") != NULL;
    }
    if (!keep)
      return;
  }

  mutexLock(&g_log_lock);
  if (!g_log_enabled) {
    /* Before dcr_config_load(), buffer early boot lines in RAM in case debug_log=true;
     * once disabled, never touch the microSD. */
    if (g_ring_pos + (size_t)n < RING_SZ) {
      memcpy(g_ring + g_ring_pos, buf, (size_t)n);
      g_ring_pos += (size_t)n;
    }
    mutexUnlock(&g_log_lock);
    return;
  }
  if (!g_log_quiet) {
    log_write_raw(buf, (size_t)n, 0);
  } else {
    if (g_ring_pos + (size_t)n >= RING_SZ) {
      log_write_raw(g_ring, g_ring_pos, 0);
      g_ring_pos = 0;
    }
    memcpy(g_ring + g_ring_pos, buf, (size_t)n);
    g_ring_pos += (size_t)n;
  }
  mutexUnlock(&g_log_lock);
}

void log_console_open(void) {}
void log_console_show_text(void) {}
int  log_console_active(void) { return 0; }
void log_console_close(void) {}
void log_console_update(void) {}
void log_console_progress(const char *what, int permille) {
  debugPrintf("[setup] %3d.%d%% %s\n", permille / 10, permille % 10, what ? what : "");
}
void log_progress_set_renderer(rt_progress_fn fn) { (void)fn; }
int  dcr_is_emulator(void) { return 0; }

/* ================================================================ error */
void NORETURN fatal_error(const char *fmt, ...) {
  char buf[1024];
  va_list ap;
  va_start(ap, fmt);
  vsnprintf(buf, sizeof buf, fmt, ap);
  va_end(ap);
  log_set_quiet(0);
  debugPrintf("[FATAL] %s\n", buf);
  log_flush_ring();
  sceKernelDelayThread(2000000);
  sceKernelExitProcess(1);
  for (;;) sceKernelDelayThread(100000);
}

/* ================================================================ rt_window */
static int g_win_w = 960, g_win_h = 544;
void dcr_window_size(int *w, int *h) {
  if (w) *w = g_win_w;
  if (h) *h = g_win_h;
}
void dcr_window_set_size(int w, int h) {
  if (w > 0 && h > 0) { g_win_w = w; g_win_h = h; }
}
void dcr_window_prepare(void) {}
void rt_window_set_geom(NWindow *w, u32 width, u32 height) {
  if (w) { w->width = width; w->height = height; }
}

/* ================================================================ rt_applet */
static volatile int g_exit_req;
static volatile int g_applet_busy;
static volatile int g_focused = 1;
static volatile int g_pwr_flags; /* bit 0 = suspend, bit 1 = resume */
static int g_resume_delay;       /* polls to wait after synthetic pause before resuming */
static SceUID g_pwr_cb = -1;

__attribute__((weak)) void port_focus_lost(void) {}
__attribute__((weak)) void port_focus_gaining(void) {}
__attribute__((weak)) void port_focus_gained(void) {}
__attribute__((weak)) void port_process_frozen(unsigned count) { (void)count; }

static int vita_power_cb(int notifyId, int notifyCount, int powerInfo, void *common) {
  (void)notifyId; (void)notifyCount; (void)common;
  if (powerInfo & (SCE_POWER_CB_APP_SUSPEND | SCE_POWER_CB_SYSTEM_SUSPEND))
    g_pwr_flags |= 1;
  if (powerInfo & (SCE_POWER_CB_APP_RESUME | SCE_POWER_CB_SYSTEM_RESUME |
                   SCE_POWER_CB_SYSTEM_RESUMING | SCE_POWER_CB_AFTER_SYSTEM_RESUME))
    g_pwr_flags |= 2;
  return 0;
}

void rt_applet_start(void) {
  if (g_pwr_cb < 0) {
    g_pwr_cb = sceKernelCreateCallback("pvz_pwr_cb", 0, vita_power_cb, NULL);
    if (g_pwr_cb >= 0)
      scePowerRegisterCallback(g_pwr_cb);
  }
}

void rt_applet_poll(void) {
  sceKernelCheckCallback();
  int flags = g_pwr_flags;
  if (flags & 1) {
    g_pwr_flags &= ~1;
    g_resume_delay = 0;
    if (g_focused) {
      g_focused = 0;
      debugPrintf("[vita] power suspend -> pausing game & audio\n");
      log_flush_ring();
      port_focus_lost();
    }
    return;
  }
  if (flags & 2) {
    g_pwr_flags &= ~2;
    if (g_focused) {
      /* User apps on Vita do not receive SUSPEND (masked by SCE_POWER_CB_VALID_MASK_NON_SYSTEM),
       * only RESUME on wakeup: trigger onPause first so the game opens its Pause menu. */
      g_focused = 0;
      g_resume_delay = 3;
      debugPrintf("[vita] power wakeup -> pausing game before resume\n");
      log_flush_ring();
      port_focus_lost();
      return;
    }
    g_resume_delay = 0;
    debugPrintf("[vita] power resumed -> resuming game & audio\n");
    port_focus_gaining();
    g_focused = 1;
    port_focus_gained();
    log_flush_ring();
    return;
  }
  if (g_resume_delay > 0 && --g_resume_delay == 0 && !g_focused) {
    debugPrintf("[vita] wakeup pause processed -> resuming rendering & audio\n");
    port_focus_gaining();
    g_focused = 1;
    port_focus_gained();
    log_flush_ring();
  }
}

void rt_applet_stop(void) {
  if (g_pwr_cb >= 0) {
    scePowerUnregisterCallback(g_pwr_cb);
    sceKernelDeleteCallback(g_pwr_cb);
    g_pwr_cb = -1;
  }
}

int  rt_focused(void) { return g_focused; }
int  rt_exit_requested(void) { return g_exit_req; }
void rt_request_exit(void) { g_exit_req = 1; }
void dcr_applet_busy(int on) { g_applet_busy = on; }
int  dcr_applet_is_busy(void) { return g_applet_busy; }
int  dcr_boot_in_focus(void) { return !g_exit_req && !g_applet_busy && g_focused; }
__attribute__((weak)) int  port_watchdog_hold(void) { return 0; }

/* ================================================================ code_flush */
__attribute__((weak)) int port_code_flush(void *code, size_t size) { (void)code; (void)size; return 0; }
void dcr_icache_invalidate(void) {}
void dcr_code_flush(void *code, size_t size) {
  if (!port_code_flush(code, size) && code && size)
    kuKernelFlushCaches(code, size);
}

/* ================================================================ sched / boost / watchdog / exc */
void dcr_sched_init(void) {}
void dcr_sched_configure_thread(Handle h, int core) { (void)h; (void)core; }
int  dcr_sched_next_core(void) { return 0; }

void dcr_boost_init(void) {}
void dcr_boost_poll(void) {}
void dcr_boost_launch_end(void) {}
void dcr_boost_report(void) {}

void dcr_watchdog_start(void) {}
void rt_watchdog_add_counter(const char *name, uint32_t (*fn)(void)) { (void)name; (void)fn; }

Handle dcr_self_process(void) { return 0; }

void dcr_exc_init(void) {}
size_t dcr_readable(uint32_t addr, size_t max_len) {
  if (addr < 0x80000000u || addr >= 0xE0000000u || !max_len)
    return 0;
  SceKernelMemBlockInfo info;
  memset(&info, 0, sizeof info);
  info.size = sizeof info;
  if (sceKernelGetMemBlockInfoByAddr((void *)(uintptr_t)addr, &info) < 0)
    return 0;
  uintptr_t end = (uintptr_t)info.mappedBase + info.mappedSize;
  if (addr >= end)
    return 0;
  size_t rem = (size_t)(end - addr);
  return max_len < rem ? max_len : rem;
}
int dcr_is_code_addr(uint32_t addr) {
  return so_find_module_by_addr((const void *)(uintptr_t)addr) != NULL;
}
const char *dcr_addr_name(uint32_t addr, char *buf, size_t cap) {
  so_module *m = so_find_module_by_addr((const void *)(uintptr_t)addr);
  if (m)
    snprintf(buf, cap, "%s+0x%x", m->base_name, (unsigned)(addr - (uintptr_t)m->load_virtbase));
  else
    snprintf(buf, cap, "0x%08x", (unsigned)addr);
  return buf;
}

/* ================================================================ rt_boot */
static char g_role_paths[4][DCR_PATH_MAX];
const char *dcr_apk_role_path(int role) {
  return (role >= 0 && role < 4) ? g_role_paths[role] : "";
}
void vita_set_apk_role_path(int role, const char *path) {
  if (role >= 0 && role < 4)
    snprintf(g_role_paths[role], sizeof g_role_paths[role], "%s", path ? path : "");
}
int dup2(int oldfd, int newfd) { (void)oldfd; (void)newfd; return -1; }
