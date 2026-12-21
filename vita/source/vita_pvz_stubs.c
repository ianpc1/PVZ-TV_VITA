/* vita/source/vita_pvz_stubs.c -- Build 1 Vita stubs + port_imports[] overlay */
#include <malloc.h>
#include <psp2/kernel/clib.h>
#include <psp2/kernel/sysmem.h>
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <switch.h>

#include "imports.h"
#include "pvz.h"
#include "pvz_net.h"
#include "util.h"

/* pvz_text.c is now compiled natively over PS Vita SceImeDialog (vita_swkbd.c) */

/* ---- pvz_video.c stubs (intro video skipped in Build 1) ---- */
int  pvz_video_open(const char *path) { (void)path; return 0; }
int  pvz_video_play(void) { return 0; }
int  pvz_video_playing(void) { return 0; }
void pvz_video_skip(void) {}
int  pvz_video_stop(void) { return 0; }
void pvz_video_draw(void) {}
void pvz_video_mix(int16_t *out, int frames, int out_rate) {
  (void)out; (void)frames; (void)out_rate;
}

/* ---- pvz_prof.c & pvz_pointer.c stubs ---- */
void pvz_prof_start(void) {}
void pvz_pointer_init(void) {}
void pvz_pointer_set(float x, float y, int shown, int pressed) {
  (void)x; (void)y; (void)shown; (void)pressed;
}
void pvz_pointer_draw(void) {}

/* ---- pvz_net.c stub (online VS deferred to Build 2) ---- */
DynLibFunction pvz_net_imports[1] = {{"", 0}};
int pvz_net_imports_count = 0;

/* ---- port_imports[] overlay: searched BEFORE dcr_imports[]! ---- */
extern int b_dladdr(const void *addr, void *info);

static struct { uintptr_t ra; uint64_t bytes; uint32_t cnt; } g_oom_top[128];
static uint64_t g_oom_total_alloc;
static uint64_t g_oom_small_alloc, g_oom_calloc_bytes, g_oom_realloc_bytes;

static void oom_track_alloc(uintptr_t ra, size_t sz) {
  if (sz < 4096u) g_oom_small_alloc += sz;
  else g_oom_total_alloc += sz;
  if (sz < 64u) return;
  for (int i = 0; i < 128; i++) {
    if (g_oom_top[i].ra == ra) { g_oom_top[i].bytes += sz; g_oom_top[i].cnt++; return; }
    if (g_oom_top[i].ra == 0)  { g_oom_top[i].ra = ra; g_oom_top[i].bytes = sz; g_oom_top[i].cnt = 1; return; }
  }
}

static void oom_dump_top(const char *tag) {
  debugPrintf("[%s] >=4KB=%llu MB <4KB=%llu MB calloc=%llu MB realloc=%llu MB (top >=2MB):\n",
              tag,
              (unsigned long long)(g_oom_total_alloc >> 20),
              (unsigned long long)(g_oom_small_alloc >> 20),
              (unsigned long long)(g_oom_calloc_bytes >> 20),
              (unsigned long long)(g_oom_realloc_bytes >> 20));
  for (int i = 0; i < 128 && g_oom_top[i].ra; i++) {
    if (g_oom_top[i].bytes >= 2u * 1024u * 1024u)
      debugPrintf("[%s]   ra=0x%08x  %4llu MB  (%u calls)\n", tag,
                  (unsigned)g_oom_top[i].ra,
                  (unsigned long long)(g_oom_top[i].bytes >> 20), g_oom_top[i].cnt);
  }
}

static void oom_log_fail(const char *fn, size_t sz, void *ra) {
  static int dumped;
  int n = __sync_fetch_and_add(&dumped, 1);
  if (n >= 16)
    return;
  struct mallinfo mi = mallinfo();
  debugPrintf("[oom] %s(%u) FAILED from %p (arena=%u KB used=%u KB free=%u KB)\n",
              fn, (unsigned)sz, ra,
              (unsigned)(mi.arena >> 10), (unsigned)(mi.uordblks >> 10),
              (unsigned)(mi.fordblks >> 10));
  if (n == 0)
    oom_dump_top("oom");
  log_flush_ring();
}

/* 20 MB overflow/large-alloc heap in unused PHYCONT RAM (26 MB free at boot),
 * keeping newlib's 333 MB heap from hitting 0 KB free for native/JNI allocations. */
static SceClibMspace g_phy_ms;
static uintptr_t g_phy_base, g_phy_end;
static volatile int g_phy_inited;
static Mutex g_phy_lock;

static SceClibMspace phy_get(void) {
  if (__atomic_load_n(&g_phy_inited, __ATOMIC_ACQUIRE))
    return g_phy_ms;
  mutexLock(&g_phy_lock);
  if (!g_phy_inited) {
    static const SceSize sizes[3] = { 25u * 1024u * 1024u, 24u * 1024u * 1024u, 20u * 1024u * 1024u };
    for (int i = 0; i < 3; i++) {
      SceUID uid = sceKernelAllocMemBlock("pvz_phy_heap",
                                          SCE_KERNEL_MEMBLOCK_TYPE_USER_MAIN_PHYCONT_RW,
                                          sizes[i], NULL);
      if (uid >= 0) {
        void *base = NULL;
        if (sceKernelGetMemBlockBase(uid, &base) == 0 && base) {
          SceClibMspace ms = sceClibMspaceCreate(base, sizes[i]);
          if (ms) {
            g_phy_base = (uintptr_t)base;
            g_phy_end  = g_phy_base + sizes[i];
            g_phy_ms   = ms;
            debugPrintf("[mem] PHYCONT extra heap ready: %u MB at %p\n",
                        (unsigned)(sizes[i] >> 20), base);
            break;
          }
        }
        sceKernelFreeMemBlock(uid);
      }
    }
    __atomic_store_n(&g_phy_inited, 1, __ATOMIC_RELEASE);
  }
  mutexUnlock(&g_phy_lock);
  return g_phy_ms;
}

static inline int in_phy(const void *p) {
  uintptr_t a = (uintptr_t)p;
  return g_phy_ms && a >= g_phy_base && a < g_phy_end;
}

static void *vita_malloc_impl(size_t sz, uintptr_t ra, uintptr_t caller_sp) __attribute__((used));
static void *vita_malloc_impl(size_t sz, uintptr_t ra, uintptr_t caller_sp) {
  /* Unwrap libGameMain.so's operator new (_Znwj: push {r4,r5,r6,lr}; bl malloc@plt) */
  if ((ra & 0xfffu) == 0x410u && caller_sp >= 0x80000000u)
    ra = *(const uintptr_t *)(caller_sp + 12u);
  void *p = NULL;
  if (sz >= 16384u) {
    SceClibMspace ms = phy_get();
    if (ms) p = sceClibMspaceMalloc(ms, sz);
  }
  if (!p) p = malloc(sz);
  if (!p && sz) {
    SceClibMspace ms = phy_get();
    if (ms) p = sceClibMspaceMalloc(ms, sz);
  }
  if (p)
    oom_track_alloc(ra, sz);
  else if (sz)
    oom_log_fail("malloc", sz, (void *)ra);
  return p;
}
__attribute__((naked)) static void *vita_malloc(size_t sz) {
  (void)sz;
  __asm__ volatile(
    "mov r1, lr\n"
    "mov r2, sp\n"
    "b vita_malloc_impl\n"
  );
}
static void *vita_calloc(size_t n, size_t sz) {
  void *p = calloc(n, sz);
  if (!p && n && sz) {
    SceClibMspace ms = phy_get();
    if (ms) p = sceClibMspaceCalloc(ms, n, sz);
  }
  if (p) {
    g_oom_calloc_bytes += (uint64_t)n * sz;
  } else if (n && sz) {
    debugPrintf("[oom] calloc(%u, %u) FAILED from %p\n", (unsigned)n, (unsigned)sz, __builtin_return_address(0));
    log_flush_ring();
  }
  return p;
}
static void vita_free(void *ptr) {
  if (!ptr) return;
  if (in_phy(ptr)) {
    sceClibMspaceFree(g_phy_ms, ptr);
    return;
  }
  free(ptr);
}
static void *vita_realloc(void *ptr, size_t sz) {
  if (!ptr) return vita_malloc(sz);
  if (sz == 0) { vita_free(ptr); return NULL; }
  void *p = NULL;
  if (in_phy(ptr)) {
    p = sceClibMspaceRealloc(g_phy_ms, ptr, sz);
    if (!p) {
      p = malloc(sz);
      if (p) {
        size_t old = sceClibMspaceMallocUsableSize(ptr);
        memcpy(p, ptr, old < sz ? old : sz);
        sceClibMspaceFree(g_phy_ms, ptr);
      }
    }
  } else {
    p = realloc(ptr, sz);
    if (!p) {
      SceClibMspace ms = phy_get();
      if (ms) {
        p = sceClibMspaceMalloc(ms, sz);
        if (p) {
          size_t old = malloc_usable_size(ptr);
          memcpy(p, ptr, old < sz ? old : sz);
          free(ptr);
        }
      }
    }
  }
  if (p) {
    g_oom_realloc_bytes += sz;
  } else {
    debugPrintf("[oom] realloc(%p, %u) FAILED from %p\n", ptr, (unsigned)sz, __builtin_return_address(0));
    log_flush_ring();
  }
  return p;
}
static void *vita_memalign(size_t align, size_t sz) {
  void *p = memalign(align, sz);
  if (!p && sz) {
    SceClibMspace ms = phy_get();
    if (ms) p = sceClibMspaceMemalign(ms, align, sz);
  }
  return p;
}

extern const char sym_sfp_acosf[] __asm__("sfp_acosf");
extern const char sym_sfp_atan2[] __asm__("sfp_atan2");
extern const char sym_sfp_atan2f[] __asm__("sfp_atan2f");
extern const char sym_sfp_cos[] __asm__("sfp_cos");
extern const char sym_sfp_cosf[] __asm__("sfp_cosf");
extern const char sym_sfp_exp[] __asm__("sfp_exp");
extern const char sym_sfp_frexp[] __asm__("sfp_frexp");
extern const char sym_sfp_log[] __asm__("sfp_log");
extern const char sym_sfp_log10[] __asm__("sfp_log10");
extern const char sym_sfp_lrintf[] __asm__("sfp_lrintf");
extern const char sym_sfp_pow[] __asm__("sfp_pow");
extern const char sym_sfp_powf[] __asm__("sfp_powf");
extern const char sym_sfp_sin[] __asm__("sfp_sin");
extern const char sym_sfp_sinf[] __asm__("sfp_sinf");
extern const char sym_sfp_tan[] __asm__("sfp_tan");
extern const char sym_sfp_strtod[] __asm__("sfp_strtod");
extern const char sym_sfp_strtof[] __asm__("sfp_strtof");
extern const char sym_sfp_strtold[] __asm__("sfp_strtold");
extern const char sym_sfp_wcstod[] __asm__("sfp_wcstod");
extern const char sym_sfp_wcstof[] __asm__("sfp_wcstof");
extern const char sym_sfp_wcstold[] __asm__("sfp_wcstold");

const DynLibFunction port_imports[] = {
  {"malloc",   (uintptr_t)&vita_malloc},
  {"calloc",   (uintptr_t)&vita_calloc},
  {"realloc",  (uintptr_t)&vita_realloc},
  {"free",     (uintptr_t)&vita_free},
  {"memalign", (uintptr_t)&vita_memalign},
  {"dladdr",  (uintptr_t)&b_dladdr},
  {"acosf",   (uintptr_t)sym_sfp_acosf},
  {"atan2",   (uintptr_t)sym_sfp_atan2},
  {"atan2f",  (uintptr_t)sym_sfp_atan2f},
  {"cos",     (uintptr_t)sym_sfp_cos},
  {"cosf",    (uintptr_t)sym_sfp_cosf},
  {"exp",     (uintptr_t)sym_sfp_exp},
  {"frexp",   (uintptr_t)sym_sfp_frexp},
  {"log",     (uintptr_t)sym_sfp_log},
  {"log10",   (uintptr_t)sym_sfp_log10},
  {"lrintf",  (uintptr_t)sym_sfp_lrintf},
  {"pow",     (uintptr_t)sym_sfp_pow},
  {"powf",    (uintptr_t)sym_sfp_powf},
  {"sin",     (uintptr_t)sym_sfp_sin},
  {"sinf",    (uintptr_t)sym_sfp_sinf},
  {"tan",     (uintptr_t)sym_sfp_tan},
  {"strtod",  (uintptr_t)sym_sfp_strtod},
  {"strtof",  (uintptr_t)sym_sfp_strtof},
  {"strtold", (uintptr_t)sym_sfp_strtold},
  {"wcstod",  (uintptr_t)sym_sfp_wcstod},
  {"wcstof",  (uintptr_t)sym_sfp_wcstof},
  {"wcstold", (uintptr_t)sym_sfp_wcstold},
};
const int port_imports_count = (int)(sizeof(port_imports) / sizeof(port_imports[0]));
