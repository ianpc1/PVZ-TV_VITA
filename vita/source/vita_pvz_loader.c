/* vita/source/vita_pvz_loader.c -- PvZ TV Touch module loader + Homura hook pool for PS Vita (kubridge). */
#include <malloc.h>
#include <kubridge.h>
#include <psp2/io/dirent.h>
#include <psp2/io/fcntl.h>
#include <psp2/io/stat.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/kernel/threadmgr.h>
#include <stdlib.h>
#include <stdio.h>
#include <string.h>
#include <switch.h>
#include <zlib.h>

#include "bionic.h"
#include "code_flush.h"
#include "codespace.h"
#include "config.h"
#include "dcr_apkcache.h"
#include "dcr_config.h"
#include "dcr_dircache.h"
#include "dcr_path.h"
#include "error.h"
#include "exc_handler.h"
#include "imports.h"
#include "pvz_net.h"
#include "rt_settings.h"
#include "so_util.h"
#include "util.h"
#include "vita_lz4.h"

#ifndef SCE_KERNEL_MEMBLOCK_TYPE_USER_RX
#define SCE_KERNEL_MEMBLOCK_TYPE_USER_RX 0x0C20D050
#endif

so_module g_mod_native, g_mod_game, g_mod_homura;

/* ================================================================ pool */
#define POOL_BYTES (64u * 1024)

static SceUID g_pool_uid = -1;
static uint8_t *g_pool;
static size_t g_pool_used;
static int g_hook_phase, g_pool_sealed;
static unsigned g_pool_allocs;
static Mutex g_cs_lock;

static int pool_init(void) {
  SceKernelAllocMemBlockKernelOpt opt;
  memset(&opt, 0, sizeof opt);
  opt.size = sizeof opt;
  g_pool_uid = kuKernelAllocMemBlock("pvz_trampoline", SCE_KERNEL_MEMBLOCK_TYPE_USER_RX,
                                     POOL_BYTES, &opt);
  if (g_pool_uid < 0) {
    debugPrintf("[hook] kuKernelAllocMemBlock(pool) failed: 0x%08x\n", g_pool_uid);
    return -1;
  }
  void *base = NULL;
  sceKernelGetMemBlockBase(g_pool_uid, &base);
  g_pool = (uint8_t *)base;
  int rc = kuKernelMemProtect(g_pool, POOL_BYTES, KU_KERNEL_PROT_READ | KU_KERNEL_PROT_WRITE);
  if (rc < 0)
    debugPrintf("[hook] kuKernelMemProtect(pool RW) rc=0x%08x\n", rc);
  memset(g_pool, 0, POOL_BYTES);
  return 0;
}

static void pool_seal(void) {
  if (g_pool_sealed || !g_pool)
    return;
  g_pool_sealed = 1;
  int rc = kuKernelMemProtect(g_pool, POOL_BYTES, KU_KERNEL_PROT_READ | KU_KERNEL_PROT_EXEC);
  if (rc < 0)
    debugPrintf("[hook] kuKernelMemProtect(pool RX) rc=0x%08x\n", rc);
  kuKernelFlushCaches(g_pool, POOL_BYTES);
}

static int in_pool(const void *p) {
  return g_pool && (const uint8_t *)p >= g_pool && (const uint8_t *)p < g_pool + POOL_BYTES;
}

const char *port_code_region(uint32_t a) {
  return in_pool((const void *)(uintptr_t)a) ? "hook trampoline" : NULL;
}

/* ============================================================ mm policy */
void *cs_mmap(size_t len, int prot, const void *caller) {
  (void)prot; (void)caller;
  if (!g_hook_phase || !len || len > 64 * 1024)
    return NULL;
  mutexLock(&g_cs_lock);
  size_t need = (len + 15) & ~(size_t)15;
  void *p = NULL;
  if (g_pool_used + need <= POOL_BYTES) {
    p = g_pool + g_pool_used;
    g_pool_used += need;
    g_pool_allocs++;
  }
  mutexUnlock(&g_cs_lock);
  if (!p)
    debugPrintf("[hook] trampoline pool full (%u bytes asked)\n", (unsigned)len);
  return p;
}

int cs_munmap(void *addr, size_t len) {
  (void)len;
  return in_pool(addr);
}

typedef struct { uintptr_t start, end; } Window;
#define MAX_WINDOWS 16
static Window g_win[MAX_WINDOWS];
volatile int g_cs_armed;

static int is_text(so_module *m, uintptr_t a) {
  const Elf32_Phdr *p = so_segment_of(m, a);
  return p && (p->p_flags & PF_X);
}

int cs_mprotect(void *addr, size_t len, int prot, const void *caller) {
  (void)caller;
  const uintptr_t a = (uintptr_t)addr;
  if (in_pool(addr))
    return 1;
  so_module *m = so_find_module_by_addr(addr);
  if (!m)
    return 0;
  if (m->state != SO_SEALED || !is_text(m, a))
    return 1;
  const uintptr_t s = a & ~0xFFFu, e = (a + len + 0xFFF) & ~0xFFFu;
  mutexLock(&g_cs_lock);
  if (prot & L_PROT_WRITE) {
    int slot = -1;
    for (int i = 0; i < MAX_WINDOWS; i++)
      if (g_win[i].start == s && g_win[i].end == e)
        slot = i;
    for (int i = 0; slot < 0 && i < MAX_WINDOWS; i++)
      if (!g_win[i].end)
        slot = i;
    if (slot >= 0) {
      g_win[slot] = (Window){s, e};
      g_cs_armed = 1;
    }
  } else {
    int any = 0;
    for (int i = 0; i < MAX_WINDOWS; i++) {
      if (g_win[i].end && g_win[i].start < e && s < g_win[i].end)
        g_win[i] = (Window){0, 0};
      any |= g_win[i].end != 0;
    }
    g_cs_armed = any;
  }
  mutexUnlock(&g_cs_lock);
  return 1;
}

int cs_write(void *dst, const void *src, size_t n, int c, int kind) {
  const uintptr_t d = (uintptr_t)dst;
  int hit = 0;
  mutexLock(&g_cs_lock);
  for (int i = 0; i < MAX_WINDOWS && !hit; i++)
    hit = g_win[i].end && d < g_win[i].end && d + n > g_win[i].start;
  mutexUnlock(&g_cs_lock);
  if (!hit || !n)
    return 0;
  uint8_t tmp[256];
  uint8_t *buf = n <= sizeof tmp ? tmp : malloc(n);
  if (!buf)
    return 0;
  if (kind == 2)
    memset(buf, c, n);
  else
    memcpy(buf, src, n);
  int rc = so_patch_code(dst, buf, n);
  if (buf != tmp)
    free(buf);
  static unsigned logged;
  if (logged++ < 32)
    debugPrintf("[hook] code write %p+%u (%s)\n", dst, (unsigned)n, rc ? "FAILED" : "patched");
  return 1;
}

/* ========================================================= fix-ups */
static int fix_linux_cacheflush(so_module *m) {
  int n = 0;
  for (int i = 0; i < m->phnum; i++) {
    const Elf32_Phdr *ph = &m->phdr[i];
    if (ph->p_type != PT_LOAD || !(ph->p_flags & PF_X))
      continue;
    uint8_t *seg = (uint8_t *)m->load_base + ph->p_vaddr;
    uint32_t *w = (uint32_t *)((uintptr_t)(seg + 3) & ~3u);
    size_t nw = ph->p_filesz / 4;
    for (size_t k = 4; k < nw; k++) {
      if (w[k] != 0xEF000000u)
        continue;
      int lo = 0, hi = 0;
      for (size_t j = k - 4; j < k; j++) {
        lo |= w[j] == 0xE3007002u;
        hi |= w[j] == 0xE340700Fu;
      }
      if (lo && hi) {
        w[k] = 0xE3A00000u;
        n++;
      }
    }
    uint16_t *h = (uint16_t *)((uintptr_t)(seg + 1) & ~1u);
    size_t nh = ph->p_filesz / 2;
    for (size_t k = 8; k < nh; k++) {
      if (h[k] != 0xDF00)
        continue;
      int lo = 0, hi = 0;
      for (size_t j = k - 8; j + 1 < k; j++) {
        lo |= h[j] == 0xF240 && h[j + 1] == 0x0702;
        hi |= h[j] == 0xF2C0 && h[j + 1] == 0x070F;
      }
      if (lo && hi) {
        h[k] = 0xBF00;
        n++;
      }
    }
  }
  return n;
}

/* Fix upstream Homura bug in GamepadControls::UpdateStates: its seed-bank
 * bounds check tests (mGamepadState - 6) <= 2 (states 6, 7, 8), mistakenly
 * including STATE_SHOVEL (8) and cancelling digging in levels without a seed
 * bank (e.g. Level 1-5 shovel tutorial). Scan executable segments by Thumb
 * pattern (register- and offset-independent) and narrow to <= 1 (states 6, 7). */
static int patch_homura_shovel_guard(so_module *m) {
  int patched = 0;
  for (int i = 0; i < m->phnum; i++) {
    const Elf32_Phdr *ph = &m->phdr[i];
    if (ph->p_type != PT_LOAD || !(ph->p_flags & PF_X) || ph->p_filesz < 32)
      continue;
    uint16_t *h = (uint16_t *)((uintptr_t)((uint8_t *)m->load_base + ph->p_vaddr + 1) & ~1u);
    size_t nh = ph->p_filesz / 2;
    for (size_t k = 0; k + 16 < nh; k++) {
      /* ldr rD, [rB, #0x60] : 0110 1110 00 rB[2:0] rD[2:0] (imm5=24 -> 0x6E00..0x6E3F) */
      if ((h[k] & 0xFFC0u) != 0x6E00u)
        continue;
      uint16_t rB = (h[k] >> 3) & 7u;
      uint16_t rD = h[k] & 7u;
      /* subs rT, rD, #6 : 0001 1111 10 rD[2:0] rT[2:0] (imm3=6 -> 0x1F80..0x1FBF) */
      if ((h[k + 1] & 0xFFF8u) != (uint16_t)(0x1F80u | (rD << 3)))
        continue;
      uint16_t rT = h[k + 1] & 7u;
      /* cmp rT, #2; bhi.n ... */
      if (h[k + 2] != (uint16_t)(0x2802u | (rT << 8)) || (h[k + 3] & 0xFF00u) != 0xD800u)
        continue;
      /* Confirm ldr.w rX, [rB, #0xb4] (mSelectedSeedIndex) within next 12 halfwords */
      int has_seed_idx = 0;
      for (size_t j = k + 4; j + 1 < k + 16; j++) {
        if (h[j] == (uint16_t)(0xF8D0u | rB) && (h[j + 1] & 0x0FFFu) == 0x00B4u) {
          has_seed_idx = 1;
          break;
        }
      }
      if (!has_seed_idx)
        continue;
      h[k + 2] = (uint16_t)(0x2801u | (rT << 8)); /* cmp rT, #1 */
      debugPrintf("[ui] patched Homura GamepadControls::UpdateStates shovel guard (+0x%x)\n",
                  (unsigned)(ph->p_vaddr + (k + 2) * 2));
      patched++;
      break;
    }
    if (patched)
      break;
  }
  return patched;
}

/* ============================================================= loading */
static int load_one(so_module *mod, const char *name) {
  char path[512];
  snprintf(path, sizeof path, "%s/%s", dcr_game_root(), name);
  int rc = so_load(mod, path, NULL, PORT_SO_REGION_BYTES);
  if (rc < 0) {
    debugPrintf("[boot] so_load(%s) failed rc=%d\n", path, rc);
    return -1;
  }
  so_relocate(mod);
  return 0;
}

static int with_mod(void) { return dcr_config()->load_mod; }

int pvz_load_modules(void) {
  if (load_one(&g_mod_native, PVZ_LIB_NATIVE) < 0 || load_one(&g_mod_game, PVZ_LIB_GAME) < 0 ||
      (with_mod() && load_one(&g_mod_homura, PVZ_LIB_HOMURA) < 0))
    return -1;
  so_module *mods[] = {&g_mod_native, &g_mod_game, &g_mod_homura};
  int nmods = with_mod() ? 3 : 2;
  for (int i = 0; i < nmods; i++) {
    const DynLibFunction *table = dcr_imports;
    int count = dcr_imports_count;
    if (mods[i] == &g_mod_homura && pvz_net_imports_count > 0) {
      table = pvz_net_imports;
      count = pvz_net_imports_count;
    }
    int missing = so_resolve(mods[i], table, count, 1);
    debugPrintf("[boot] %-18s %6u KB  staged %p -> %p  (%d unresolved imports)\n",
                mods[i]->base_name, (unsigned)(mods[i]->load_size >> 10), mods[i]->load_base,
                mods[i]->load_virtbase, missing);
  }
  so_fix_kuser_helpers(&g_mod_native);
  so_fix_kuser_helpers(&g_mod_game);
  if (!with_mod()) {
    so_finalize(&g_mod_native);
    so_finalize(&g_mod_game);
    so_flush_caches(&g_mod_native);
    so_flush_caches(&g_mod_game);
    return 0;
  }
  int ncf = fix_linux_cacheflush(&g_mod_homura);
  debugPrintf("[hook] patched %d Linux cacheflush syscalls in %s\n", ncf, PVZ_LIB_HOMURA);
  patch_homura_shovel_guard(&g_mod_homura);

  so_finalize(&g_mod_native);
  so_finalize(&g_mod_homura);
  so_flush_caches(&g_mod_native);
  so_flush_caches(&g_mod_homura);
  so_map_writable(&g_mod_game);
  if (pool_init() != 0)
    fatal_error("Could not allocate hook trampoline pool (is kubridge.skprx installed?).");
  debugPrintf("[boot] modules mapped: engine writable for hooks, pool at %p\n", g_pool);
  return 0;
}

/* ============================================= Post-upload CPU mBits purge */
/* Hook AndroidRenderDeviceES11::SetTexture and CreateImageRenderData via vtable.
 * BaseOpenGLRenderDevice::SetTexture calls CreateImageRenderData directly (non-virtual),
 * so hooking SetTexture catches 100% of textures uploaded on draw. Once a large image
 * (>= 128 KB) is in vitaGL VRAM, immediately free its CPU mBits copy. */
typedef int  (*create_ird_fn)(void *render_dev, void *mem_img);
typedef int  (*set_tex_fn)(void *render_dev, int stage, void *img);
typedef void (*op_delete_arr_fn)(void *ptr);

static create_ird_fn    g_orig_es11_create_ird;
static set_tex_fn       g_orig_es11_set_tex;
static op_delete_arr_fn g_op_delete_arr;
static void            *g_es11_render_dev;
static SceUID           g_gl_tid;
static uint32_t         g_purged_cnt;
static uint32_t         g_purged_kb;

typedef void (*devimg_set_bits_fn)(void *img, uint32_t *bits, int w, int h, int commit);
static devimg_set_bits_fn g_orig_devimg_set_bits;

/* Lock-protected queue of finished large MemoryImage* pushed by LoadingThread (Core 1)
 * via DeviceImage::TakeBits and uploaded to CDRAM + CPU-mBits-purged on the GL thread (Core 0).
 * Catches 100% of LoadingImages, reanim/, particles/, and libHomura addonFiles/ (~200+ MB). */
#define PREUP_CAP 4096u
#define PREUP_MAX_PURGE_KB (220u * 1024u) /* ~70-80 MB in 16-bit/downscaled CDRAM */
typedef struct {
  void    *img;
  uint32_t frame;
} PreupEnt;
static PreupEnt g_preup_q[PREUP_CAP];
static uint32_t g_preup_head, g_preup_tail;
static volatile uint32_t g_preup_cur_frame;
static Mutex    g_preup_lock;

static void hook_devimg_set_bits(void *img, uint32_t *bits, int w, int h, int commit) {
  g_orig_devimg_set_bits(img, bits, w, h, commit);
  if (!img || !g_gl_tid || sceKernelGetThreadId() == g_gl_tid)
    return;
  if (w > 0 && h > 0 && (int64_t)w * h >= 4096 && g_purged_kb < PREUP_MAX_PURGE_KB) {
    mutexLock(&g_preup_lock);
    if ((g_preup_head - g_preup_tail) < PREUP_CAP) {
      uint32_t idx = g_preup_head++ & (PREUP_CAP - 1u);
      g_preup_q[idx].img = img;
      g_preup_q[idx].frame = g_preup_cur_frame;
    }
    mutexUnlock(&g_preup_lock);
  }
}

static inline void maybe_purge_img_bits(void *img, int allow_empty_path) {
  if (!img || !g_op_delete_arr)
    return;
  void *bits = *(void **)((char *)img + 0x78);
  if (!bits)
    return;
  /* Never purge render targets, volatile images, or dynamically created images
   * with empty mFilePath (such as GamepadControls::mPreviewImage 512x512) on draw. */
  uint32_t flags = *(uint32_t *)((char *)img + 0x04);
  if (flags & 0x60u)
    return;
  if (*(uint8_t *)((char *)img + 0x94)) /* mVolatile */
    return;
  if (!allow_empty_path) {
    const char *fp = *(const char **)((char *)img + 0x18); /* COW std::string mFilePath */
    if (!fp || ((const int *)fp)[-3] <= 0)
      return;
  }
  void *rdata  = *(void **)((char *)img + 0x08);
  void *parent = *(void **)((char *)img + 0xa8);
  int w = *(int *)((char *)img + 0x24);
  int h = *(int *)((char *)img + 0x28);
  if (rdata && !parent && w > 0 && h > 0 && (int64_t)w * h >= 4096) {
    g_op_delete_arr(bits);
    *(void **)((char *)img + 0x78) = NULL;
    *(uint8_t *)((char *)img + 0x95) = 1; /* mPurgeBits */
    g_purged_cnt++;
    g_purged_kb += (uint32_t)(((int64_t)w * h * 4) >> 10);
    if (g_purged_cnt == 1 || (g_purged_cnt % 25) == 0)
      debugPrintf("[tex] freed CPU mBits for %u large textures (~%u MB reclaimed)\n",
                  g_purged_cnt, g_purged_kb >> 10);
  }
}

extern int g_vita_tex_keep_32bit;

static int has_substr_ci(const char *hay, const char *needle) {
  size_t nlen = strlen(needle);
  for (; *hay; hay++) {
    size_t i = 0;
    while (i < nlen && hay[i]) {
      char a = hay[i], b = needle[i];
      if (a >= 'A' && a <= 'Z') a += 32;
      if (b >= 'A' && b <= 'Z') b += 32;
      if (a != b) break;
      i++;
    }
    if (i == nlen) return 1;
  }
  return 0;
}

static int is_menu_or_load_bg(const void *img) {
  if (!img) return 0;
  const char *fp = *(const char **)((const char *)img + 0x18); /* COW std::string mFilePath */
  if (!fp || ((const int *)fp)[-3] <= 0)
    return 0;
  return has_substr_ci(fp, "titlescreen") || has_substr_ci(fp, "mainmenu3") ||
         has_substr_ci(fp, "awardscreen") || has_substr_ci(fp, "background1") ||
         has_substr_ci(fp, "background2") || has_substr_ci(fp, "sod1row") ||
         has_substr_ci(fp, "sod3row") || has_substr_ci(fp, "almanac_indexback") ||
         has_substr_ci(fp, "almanac_plantback") || has_substr_ci(fp, "almanac_zombieback") ||
         has_substr_ci(fp, "almanac_ground") || has_substr_ci(fp, "challenge_background");
}

static int hook_es11_create_ird(void *render_dev, void *img) {
  if (render_dev && !g_es11_render_dev) {
    g_es11_render_dev = render_dev;
    g_gl_tid = sceKernelGetThreadId();
  }
  int prev = g_vita_tex_keep_32bit;
  if (is_menu_or_load_bg(img))
    g_vita_tex_keep_32bit = 1;
  int ok = g_orig_es11_create_ird(render_dev, img);
  g_vita_tex_keep_32bit = prev;
  if (ok)
    maybe_purge_img_bits(img, 0);
  return ok;
}

static int hook_es11_set_tex(void *render_dev, int stage, void *img) {
  if (render_dev && !g_es11_render_dev) {
    g_es11_render_dev = render_dev;
    g_gl_tid = sceKernelGetThreadId();
  }
  int prev = g_vita_tex_keep_32bit;
  if (is_menu_or_load_bg(img))
    g_vita_tex_keep_32bit = 1;
  int ok = g_orig_es11_set_tex(render_dev, stage, img);
  g_vita_tex_keep_32bit = prev;
  if (ok && img)
    maybe_purge_img_bits(img, 0);
  return ok;
}

/* Called on the GL thread right after vglSwapBuffers() to upload queued large images to
 * CDRAM and immediately purge their CPU mBits while LoadingThread runs on Core 1. */
void port_gl_after_swap(uint32_t frame) {
  g_preup_cur_frame = frame;
  if (!g_gl_tid)
    g_gl_tid = sceKernelGetThreadId();
  if (!g_es11_render_dev || !g_orig_es11_create_ird || g_purged_kb >= PREUP_MAX_PURGE_KB)
    return;
  uint64_t t0 = (uint64_t)sceKernelGetProcessTimeWide();
  for (int batch = 0; batch < 32; batch++) {
    void *img = NULL;
    mutexLock(&g_preup_lock);
    if (g_preup_tail < g_preup_head) {
      PreupEnt *e = &g_preup_q[g_preup_tail & (PREUP_CAP - 1u)];
      /* Wait 1 frame so SexyAppBase::GetImage finishes assigning mFilePath after TakeBits */
      if (e->frame < frame) {
        img = e->img;
        g_preup_tail++;
      }
    }
    mutexUnlock(&g_preup_lock);
    if (!img)
      break;
    if (*(void **)((char *)img + 0x78) && !*(void **)((char *)img + 0x08) &&
        !*(void **)((char *)img + 0xa8) && !(*(uint32_t *)((char *)img + 0x04) & 0x60u) &&
        !*(uint8_t *)((char *)img + 0x94)) {
      if (hook_es11_create_ird(g_es11_render_dev, img))
        maybe_purge_img_bits(img, 1);
    }
    if ((uint64_t)sceKernelGetProcessTimeWide() - t0 >= 12000ull) /* <= 12 ms/frame */
      break;
  }
}

static void install_es11_purge_hook(void) {
  uintptr_t orig_ird = so_try_find_addr_rx(&g_mod_game,
      "_ZN4Sexy16BaseRenderDeviceINS_13AndroidVertexENS_11GLTexHolderENS_21GLExtraRenderDataInfoENS_23AndroidRenderDeviceES11EE21CreateImageRenderDataEPNS_11MemoryImageE");
  uintptr_t orig_tex = so_try_find_addr_rx(&g_mod_game,
      "_ZN4Sexy22BaseOpenGLRenderDeviceINS_13AndroidVertexENS_22BaseOpenGLStateManagerILNS_14OPENGL_VERSIONE1EEENS_23AndroidRenderDeviceES11EE10SetTextureEiPNS_5ImageE");
  uintptr_t ztv  = so_try_find_addr_rx(&g_mod_game, "_ZTVN4Sexy23AndroidRenderDeviceES11E");
  g_op_delete_arr = (op_delete_arr_fn)so_try_find_addr_rx(&g_mod_game, "_ZdaPv");
  if (!ztv || !g_op_delete_arr)
    return;
  uint32_t *vt = (uint32_t *)ztv;
  for (int i = 0; i < 80; i++) {
    if (orig_ird && vt[i] == (uint32_t)orig_ird) {
      g_orig_es11_create_ird = (create_ird_fn)orig_ird;
      vt[i] = (uint32_t)(uintptr_t)&hook_es11_create_ird;
      debugPrintf("[tex] hooked ES11::CreateImageRenderData at vtable[%d]\n", i);
    } else if (orig_tex && vt[i] == (uint32_t)orig_tex) {
      g_orig_es11_set_tex = (set_tex_fn)orig_tex;
      vt[i] = (uint32_t)(uintptr_t)&hook_es11_set_tex;
      debugPrintf("[tex] hooked ES11::SetTexture at vtable[%d]\n", i);
    }
  }

  /* Hook DeviceImage::TakeBits via _ZTVN4Sexy11DeviceImageE[60] (obj+0xe8) so EVERY large
   * image loaded on LoadingThread (LoadingImages, reanim/, particles/, AND libHomura
   * addonFiles/) is uploaded to CDRAM and its CPU mBits purged on Core 0. */
  uintptr_t di_ztv = so_try_find_addr_rx(&g_mod_game, "_ZTVN4Sexy11DeviceImageE");
  uintptr_t mi_tb  = so_try_find_addr_rx(&g_mod_game, "_ZN4Sexy11MemoryImage8TakeBitsEPjiib");
  if (di_ztv && mi_tb) {
    uint32_t *dvt = (uint32_t *)di_ztv;
    for (int i = 0; i < 80; i++) {
      if (dvt[i] == (uint32_t)mi_tb) {
        g_orig_devimg_set_bits = (devimg_set_bits_fn)mi_tb;
        dvt[i] = (uint32_t)(uintptr_t)&hook_devimg_set_bits;
        debugPrintf("[tex] hooked DeviceImage::TakeBits at vtable[%d] (universal GL pre-upload + purge)\n", i);
        break;
      }
    }
  }
}

/* ==================================== Disk texture cache (ImageLib::GetImage) */
/* Caches decoded RGBA32 pixels of >= 64x64 non-font images in ux0:data/pvztv/texcache/
 * keyed by FNV-1a(path, flags) + APK size. First boot populates the cache; subsequent
 * boots read raw pixels via sceIoRead, bypassing single-threaded software libpng. */
typedef void *(*get_image_fn)(const void *std_str, int look_alpha, int check_exts, int is_alpha);
typedef void *(*op_new_fn)(size_t n);
typedef void  (*imagelib_ctor_fn)(void *img);

extern int vita_png_decode_bgra(const uint8_t *buf, size_t len, void *(*alloc_fn)(size_t),
                                void (*free_fn)(void *), uint32_t **out_bits, int *out_w, int *out_h);

static get_image_fn     g_orig_get_image;
static op_new_fn        g_op_new;
static op_new_fn        g_op_new_arr;
static imagelib_ctor_fn g_imagelib_ctor;
static uint32_t         g_texcache_apk_sz;
static uint32_t         g_tc_hits, g_tc_misses, g_tc_saved, g_tc_neg_hits;
static uint32_t         g_neon_hits, g_pf_hits;

static size_t img_ext_len(const char *s, size_t len) {
  if (len > 4) {
    const char *e4 = s + len - 4;
    if (!strncasecmp(e4, ".png", 4) || !strncasecmp(e4, ".jpg", 4) ||
        !strncasecmp(e4, ".gif", 4) || !strncasecmp(e4, ".jp2", 4) ||
        !strncasecmp(e4, ".tga", 4) || !strncasecmp(e4, ".tex", 4))
      return 4;
  }
  if (len > 5 && !strncasecmp(s + len - 5, ".jpeg", 5))
    return 5;
  return 0;
}

/* --- O(1) index of ZIP_STORED PNGs inside the APK + 2nd-core NEON pre-decoder --- */
#define APK_PNG_CAP 16384u /* power of 2; ~4800 PNGs -> ~29% load factor */
typedef struct {
  uint64_t hash;     /* FNV-1a of lowercase rel path without ".png" */
  uint32_t data_off; /* byte offset in APK of raw PNG bytes (0 if unresolved) */
  uint32_t lhdr_off; /* local header offset in APK */
  uint32_t size;     /* PNG byte length */
  uint8_t  has_alpha_pair;
} ApkPngEnt;

static ApkPngEnt *g_apk_pngs;
static uint32_t   g_apk_png_cnt;

/* 4-slot bounded pre-decode ring populated on Core 2 by png_prefetch_thread */
#define PF_SLOTS 4
typedef struct {
  uint64_t  rel_hash;
  uint32_t *bits;
  int       w, h;
  int       ready;
} PfSlot;

static PfSlot   g_pf_slots[PF_SLOTS];
static Mutex    g_pf_lock;
static uint64_t *g_pf_queue;
static uint32_t  g_pf_qlen;
static volatile int g_pf_stop;
static int       g_pf_evict_rr;

/* Forward decls for single-file LZ4 texcache lookup */
static int tc_blob_has_rel(uint64_t rel_hash);
static uint32_t g_tc_blob_cnt;

static uint64_t fnv1a_path(const char *s, int len) {
  uint64_t h = 14695981039346656037ull;
  for (int i = 0; i < len; i++) {
    uint8_t ch = (uint8_t)s[i];
    if (ch == '\\') ch = '/';
    else if (ch >= 'A' && ch <= 'Z') ch += 32;
    h = (h ^ ch) * 1099511628211ull;
  }
  return h ? h : 1ull;
}

static ApkPngEnt *apk_png_find(uint64_t h) {
  if (!g_apk_pngs || !h) return NULL;
  uint32_t slot = (uint32_t)(h & (APK_PNG_CAP - 1u));
  for (uint32_t i = 0; i < APK_PNG_CAP; i++) {
    if (g_apk_pngs[slot].hash == h) return &g_apk_pngs[slot];
    if (g_apk_pngs[slot].hash == 0) return NULL;
    slot = (slot + 1u) & (APK_PNG_CAP - 1u);
  }
  return NULL;
}

static ApkPngEnt *apk_png_insert(uint64_t h) {
  if (!g_apk_pngs || !h) return NULL;
  uint32_t slot = (uint32_t)(h & (APK_PNG_CAP - 1u));
  for (uint32_t i = 0; i < APK_PNG_CAP; i++) {
    if (g_apk_pngs[slot].hash == h || g_apk_pngs[slot].hash == 0) {
      if (g_apk_pngs[slot].hash == 0) g_apk_png_cnt++;
      g_apk_pngs[slot].hash = h;
      return &g_apk_pngs[slot];
    }
    slot = (slot + 1u) & (APK_PNG_CAP - 1u);
  }
  return NULL;
}

static uint16_t rd16le(const uint8_t *p) { return (uint16_t)(p[0] | ((uint16_t)p[1] << 8)); }
static uint32_t rd32le(const uint8_t *p) {
  return (uint32_t)p[0] | ((uint32_t)p[1] << 8) | ((uint32_t)p[2] << 16) | ((uint32_t)p[3] << 24);
}

static int apk_png_decode_entry(ApkPngEnt *e, uint32_t **out_bits, int *out_w, int *out_h) {
  if (!e || e->size < 24 || e->size > 4u * 1024u * 1024u)
    return -1;
  uint32_t doff = e->data_off;
  if (!doff) {
    uint8_t lh[30];
    if (dcr_apkcache_read(e->lhdr_off, lh, 30) != 30 || rd32le(lh) != 0x04034b50u)
      return -1;
    doff = e->lhdr_off + 30u + rd16le(lh + 26) + rd16le(lh + 28);
    e->data_off = doff;
  }
  uint8_t *raw = (uint8_t *)malloc(e->size);
  if (!raw) return -1;
  ssize_t got = dcr_apkcache_read(doff, raw, e->size);
  int rc = (got == (ssize_t)e->size)
               ? vita_png_decode_bgra(raw, e->size, g_op_new_arr, g_op_delete_arr, out_bits, out_w, out_h)
               : -1;
  free(raw);
  return rc;
}

static int png_prefetch_thread(SceSize args, void *argp) {
  (void)args; (void)argp;
  /* Wait until LoadingThread starts decoding images so Core 2 doesn't churn/fragment
   * the heap while Core 1 is busy compiling the 12 cached fonts on a fresh install. */
  while (!g_pf_stop && g_neon_hits == 0 && g_tc_hits < 10)
    sceKernelDelayThread(50000);

  for (uint32_t qi = 0; qi < g_pf_qlen && !g_pf_stop; qi++) {
    uint64_t rh = g_pf_queue[qi];
    if (tc_blob_has_rel(rh)) continue; /* already in sequential texcache.bin */
    ApkPngEnt *e = apk_png_find(rh);
    if (!e || e->has_alpha_pair) continue;

    /* Wait up to 2 s for a free slot before evicting so Core 2 never thrashes dlmalloc */
    int free_idx = -1;
    for (int tries = 0; tries < 200 && !g_pf_stop; tries++) {
      mutexLock(&g_pf_lock);
      for (int i = 0; i < PF_SLOTS; i++) {
        if (!g_pf_slots[i].ready) { free_idx = i; break; }
      }
      mutexUnlock(&g_pf_lock);
      if (free_idx >= 0) break;
      sceKernelDelayThread(10000);
    }
    if (g_pf_stop) break;
    if (free_idx < 0) {
      uint32_t *old_bits = NULL;
      mutexLock(&g_pf_lock);
      free_idx = g_pf_evict_rr++ & (PF_SLOTS - 1);
      if (g_pf_slots[free_idx].ready) {
        old_bits = g_pf_slots[free_idx].bits;
        g_pf_slots[free_idx].bits = NULL;
        g_pf_slots[free_idx].ready = 0;
      }
      mutexUnlock(&g_pf_lock);
      if (old_bits && g_op_delete_arr) g_op_delete_arr(old_bits);
    }

    uint32_t *bits = NULL;
    int w = 0, h = 0;
    if (apk_png_decode_entry(e, &bits, &w, &h) == 0) {
      mutexLock(&g_pf_lock);
      if (!g_pf_slots[free_idx].ready) {
        g_pf_slots[free_idx].rel_hash = rh;
        g_pf_slots[free_idx].bits = bits;
        g_pf_slots[free_idx].w = w;
        g_pf_slots[free_idx].h = h;
        g_pf_slots[free_idx].ready = 1;
        bits = NULL;
      }
      mutexUnlock(&g_pf_lock);
      if (bits && g_op_delete_arr) g_op_delete_arr(bits);
    }
  }
  free(g_pf_queue);
  g_pf_queue = NULL;
  return 0;
}

static void apk_png_index_and_prefetch(void) {
  long long fsz = dcr_apkcache_size();
  if (fsz < 64) return;
  size_t tail_len = (size_t)(fsz > 65558 ? 65558 : fsz);
  uint8_t *tail = (uint8_t *)malloc(tail_len);
  if (!tail) return;
  if (dcr_apkcache_read((uint64_t)(fsz - (long long)tail_len), tail, tail_len) != (ssize_t)tail_len) {
    free(tail);
    return;
  }
  int eocd = -1;
  for (int i = (int)tail_len - 22; i >= 0; i--) {
    if (rd32le(tail + i) == 0x06054b50u) { eocd = i; break; }
  }
  if (eocd < 0) { free(tail); return; }
  uint32_t cd_sz  = rd32le(tail + eocd + 12);
  uint32_t cd_off = rd32le(tail + eocd + 16);
  free(tail);
  if (!cd_sz || cd_sz > 4u * 1024u * 1024u) return;

  uint8_t *cd = (uint8_t *)malloc(cd_sz);
  if (!cd) return;
  if (dcr_apkcache_read(cd_off, cd, cd_sz) != (ssize_t)cd_sz) { free(cd); return; }

  g_apk_pngs = (ApkPngEnt *)calloc(APK_PNG_CAP, sizeof(ApkPngEnt));
  if (!g_apk_pngs) { free(cd); return; }

  /* Also capture resources.xml entry to feed the 2nd-core pre-decoder */
  uint32_t rx_lhdr = 0, rx_csz = 0, rx_usz = 0;
  uint16_t rx_meth = 0;

  uint32_t pos = 0;
  const char pfx[] = "assets/files/";
  const size_t pfx_len = sizeof(pfx) - 1;
  while (pos + 46 <= cd_sz && rd32le(cd + pos) == 0x02014b50u) {
    uint16_t meth = rd16le(cd + pos + 10);
    uint32_t csz  = rd32le(cd + pos + 20);
    uint32_t usz  = rd32le(cd + pos + 24);
    uint16_t nlen = rd16le(cd + pos + 28);
    uint16_t elen = rd16le(cd + pos + 30);
    uint16_t clen = rd16le(cd + pos + 32);
    uint32_t lhdr = rd32le(cd + pos + 42);
    const char *nm = (const char *)(cd + pos + 46);
    if (pos + 46u + nlen <= cd_sz && nlen > pfx_len && !strncasecmp(nm, pfx, pfx_len)) {
      const char *rel = nm + pfx_len;
      size_t rlen = nlen - pfx_len;
      if (rlen == 24 && !strncasecmp(rel, "properties/resources.xml", 24)) {
        rx_lhdr = lhdr; rx_csz = csz; rx_usz = usz; rx_meth = meth;
      } else {
        size_t el = img_ext_len(rel, rlen);
        if (el > 0) {
          size_t stem_len = rlen - el;
          uint64_t h = fnv1a_path(rel, (int)stem_len);
          ApkPngEnt *e = apk_png_insert(h);
          if (e && meth == 0 && el == 4 && !strncasecmp(rel + stem_len, ".png", 4) &&
              strncasecmp(rel, "data/", 5) != 0) {
            e->lhdr_off = lhdr;
            e->size = usz;
          }
        }
      }
    }
    pos += 46u + nlen + elen + clen;
  }

  /* Second pass: mark any image that has a sibling "<stem>_.*" alpha sheet */
  pos = 0;
  while (pos + 46 <= cd_sz && rd32le(cd + pos) == 0x02014b50u) {
    uint16_t nlen = rd16le(cd + pos + 28);
    uint16_t elen = rd16le(cd + pos + 30);
    uint16_t clen = rd16le(cd + pos + 32);
    const char *nm = (const char *)(cd + pos + 46);
    if (pos + 46u + nlen <= cd_sz && nlen > pfx_len + 5 && !strncasecmp(nm, pfx, pfx_len)) {
      const char *rel = nm + pfx_len;
      size_t rlen = nlen - pfx_len;
      size_t el = img_ext_len(rel, rlen);
      if (el > 0 && rlen > el + 1 && rel[rlen - el - 1] == '_') {
        uint64_t base_h = fnv1a_path(rel, (int)(rlen - el - 1));
        /* Insert base_h even if no base image exists (alpha-only assets like images/blank_.gif) */
        ApkPngEnt *e = apk_png_insert(base_h);
        if (e) e->has_alpha_pair = 1;
      }
    }
    pos += 46u + nlen + elen + clen;
  }
  free(cd);
  debugPrintf("[neon-png] indexed %u APK image stems (all locales)\n", g_apk_png_cnt);

  /* On 2nd+ boot (PVZ3 cache already populated), skip 1st-boot PNG pre-decoder so Core 2
   * does not compete with Core 1's single-threaded LoadingThreadProc() on L2/memory bus. */
  if (g_tc_blob_cnt > 100)
    return;

  /* Parse LoadingImages from resources.xml and launch 2nd-core pre-decoder for uncached PNGs */
  if (rx_usz > 0 && rx_usz < 2u * 1024u * 1024u) {
    uint8_t lh[30];
    if (dcr_apkcache_read(rx_lhdr, lh, 30) == 30 && rd32le(lh) == 0x04034b50u) {
      uint32_t doff = rx_lhdr + 30u + rd16le(lh + 26) + rd16le(lh + 28);
      uint8_t *cbuf = (uint8_t *)malloc(rx_csz);
      char *xml = (char *)malloc(rx_usz + 1);
      if (cbuf && xml && dcr_apkcache_read(doff, cbuf, rx_csz) == (ssize_t)rx_csz) {
        int ok = 0;
        if (rx_meth == 0) {
          memcpy(xml, cbuf, rx_usz);
          ok = 1;
        } else if (rx_meth == 8) {
          z_stream zs;
          memset(&zs, 0, sizeof zs);
          if (inflateInit2(&zs, -MAX_WBITS) == Z_OK) {
            zs.next_in = cbuf; zs.avail_in = rx_csz;
            zs.next_out = (Bytef *)xml; zs.avail_out = rx_usz;
            if (inflate(&zs, Z_FINISH) == Z_STREAM_END) ok = 1;
            inflateEnd(&zs);
          }
        }
        if (ok) {
          xml[rx_usz] = 0;
          g_pf_queue = (uint64_t *)malloc(2048 * sizeof(uint64_t));
          if (g_pf_queue) {
            char cur_path[128] = "";
            int in_loading = 0;
            for (char *p = xml; *p && g_pf_qlen < 2048; ) {
              char *nl = strchr(p, '\n');
              if (nl) *nl = 0;
              if (strstr(p, "<Resources")) {
                in_loading = (strstr(p, "\"LoadingImages\"") != NULL);
                cur_path[0] = 0;
              } else if (in_loading && strstr(p, "<SetDefaults")) {
                char *pa = strstr(p, "path=\"");
                if (pa) {
                  pa += 6;
                  char *pe = strchr(pa, '"');
                  if (pe && (size_t)(pe - pa) < sizeof cur_path) {
                    memcpy(cur_path, pa, (size_t)(pe - pa));
                    cur_path[pe - pa] = 0;
                  }
                }
              } else if (in_loading && strstr(p, "<Image")) {
                char *pa = strstr(p, "path=\"");
                if (pa) {
                  pa += 6;
                  char *pe = strchr(pa, '"');
                  if (pe) {
                    char full[256];
                    int fl = cur_path[0]
                                 ? snprintf(full, sizeof full, "%s/%.*s", cur_path, (int)(pe - pa), pa)
                                 : snprintf(full, sizeof full, "%.*s", (int)(pe - pa), pa);
                    if (fl > 0 && fl < (int)sizeof full) {
                      uint64_t rh = fnv1a_path(full, fl);
                      ApkPngEnt *e = apk_png_find(rh);
                      if (e && !e->has_alpha_pair && e->size >= 24 && e->size <= 512u * 1024u)
                        g_pf_queue[g_pf_qlen++] = rh;
                    }
                  }
                }
              }
              if (!nl) break;
              p = nl + 1;
            }
            if (g_pf_qlen > 0) {
              SceUID tid = sceKernelCreateThread("pvz_png_pf", png_prefetch_thread, 0x10000108,
                                                 64 * 1024, 0, SCE_KERNEL_CPU_MASK_USER_ALL, NULL);
              if (tid >= 0) {
                sceKernelStartThread(tid, 0, NULL);
                debugPrintf("[neon-png] started 2nd-core pre-decoder (%u LoadingImages queued)\n", g_pf_qlen);
              }
            }
          }
        }
      }
      free(cbuf);
      free(xml);
    }
  }
}

/* --- Single-file sequential LZ4 texture cache (ux0:data/pvztv/texcache.bin + .idx) ---
 * Stores decoded RGBA32 images as LZ4-compressed blocks in one append-only file
 * in exact LoadingThreadProc() request order. Direct 512 KB sequential read-ahead +
 * zero-copy LZ4 decompress straight into mBits (no 2nd-core slab/bus contention). */
#define TEXCACHE3_MAGIC 0x50565A33u /* "PVZ3" (LZ4-compressed sequential blocks) */
#define TC_BLOB_CAP     8192u       /* power of 2; holds up to ~6000 cached textures */
#define TC_RA_SIZE      (128u * 1024u) /* 128 KB sequential read-ahead buffer */

typedef struct {
  uint32_t magic;
  uint32_t apk_sz;
} TcIdxHdr;

typedef struct {
  uint64_t hash;     /* FNV-1a(path, flags) */
  uint64_t rel_hash; /* FNV-1a(normalized rel path) for 1st-boot pre-decoder skip */
  uint32_t off;      /* byte offset in texcache.bin */
  uint32_t comp_sz;  /* LZ4 compressed size; 0 = raw RGBA32 (w*h*4 bytes) */
  uint16_t w;
  uint16_t h;
  uint32_t flags;    /* reserved (0), keeps struct 32 bytes packed */
} TcBlobEnt;

static TcBlobEnt *g_tc_blob;
static uint32_t   g_tc_blob_cnt;
static SceUID     g_tc_bin_fd = -1;
static SceUID     g_tc_idx_fd = -1;
static uint32_t   g_tc_bin_end;
static Mutex      g_tc_lock;
static Mutex      g_tc_io_lock;
static uint8_t   *g_tc_ra_buf;
static uint32_t   g_tc_ra_off;
static uint32_t   g_tc_ra_len;
static Mutex      g_tc_dec_lock;
static uint8_t   *g_tc_c1_scratch;
static size_t     g_tc_c1_cap;

static uint64_t   g_tc_io_us;
static uint32_t   g_tc_io_calls;
static uint64_t   g_tc_io_bytes;
static uint64_t   g_tc_lz4_us;
static uint64_t   g_tc_c1_us;
static uint64_t   g_tc_neon_us;

static uint64_t fnv1a_64(const char *s, int len, int a, int b, int c) {
  uint64_t h = 14695981039346656037ull;
  for (int i = 0; i < len; i++) {
    uint8_t ch = (uint8_t)s[i];
    if (ch == '\\') ch = '/';
    else if (ch >= 'A' && ch <= 'Z') ch += 32;
    h = (h ^ ch) * 1099511628211ull;
  }
  h = (h ^ (uint64_t)((a ? 1 : 0) | (b ? 2 : 0) | (c ? 4 : 0))) * 1099511628211ull;
  return h ? h : 1ull;
}

static int tc_blob_find_slot(uint64_t h) {
  if (!g_tc_blob || !h) return -1;
  uint32_t slot = (uint32_t)(h & (TC_BLOB_CAP - 1u));
  for (uint32_t i = 0; i < TC_BLOB_CAP; i++) {
    if (g_tc_blob[slot].hash == h) return (int)slot;
    if (g_tc_blob[slot].hash == 0) return -1;
    slot = (slot + 1u) & (TC_BLOB_CAP - 1u);
  }
  return -1;
}

static TcBlobEnt *tc_blob_find(uint64_t h) {
  int slot = tc_blob_find_slot(h);
  return slot >= 0 ? &g_tc_blob[slot] : NULL;
}

static void tc_blob_put(const TcBlobEnt *ent) {
  if (!g_tc_blob || !ent->hash || g_tc_blob_cnt >= (TC_BLOB_CAP * 3u) / 4u) return;
  uint32_t slot = (uint32_t)(ent->hash & (TC_BLOB_CAP - 1u));
  for (uint32_t i = 0; i < TC_BLOB_CAP; i++) {
    if (g_tc_blob[slot].hash == ent->hash || g_tc_blob[slot].hash == 0) {
      if (g_tc_blob[slot].hash == 0) g_tc_blob_cnt++;
      g_tc_blob[slot] = *ent;
      return;
    }
    slot = (slot + 1u) & (TC_BLOB_CAP - 1u);
  }
}

static int tc_blob_has_rel(uint64_t rel_hash) {
  if (!g_tc_blob || !rel_hash) return 0;
  /* Quick linear check only used by 1st-boot background Core 2 thread */
  for (uint32_t i = 0; i < TC_BLOB_CAP; i++) {
    if (g_tc_blob[i].hash && g_tc_blob[i].rel_hash == rel_hash)
      return 1;
  }
  return 0;
}

/* Sequential 1 MB read-ahead pread over texcache.bin (turns ~2600 syscalls into ~50). */
static int tc_bin_pread(uint32_t off, void *dst, uint32_t len) {
  if (g_tc_bin_fd < 0 || !dst || !len)
    return -1;
  mutexLock(&g_tc_io_lock);
  if (!g_tc_ra_buf)
    g_tc_ra_buf = (uint8_t *)malloc(TC_RA_SIZE);

  if (g_tc_ra_buf && len <= TC_RA_SIZE) {
    if (off >= g_tc_ra_off && (uint64_t)off + len <= (uint64_t)g_tc_ra_off + g_tc_ra_len) {
      memcpy(dst, g_tc_ra_buf + (off - g_tc_ra_off), len);
      mutexUnlock(&g_tc_io_lock);
      return (int)len;
    }
    uint64_t io_t0 = (uint64_t)sceKernelGetProcessTimeWide();
    int rd = sceIoPread(g_tc_bin_fd, g_tc_ra_buf, (SceSize)TC_RA_SIZE, (SceOff)off);
    g_tc_io_us += (uint64_t)sceKernelGetProcessTimeWide() - io_t0;
    g_tc_io_calls++;
    if (rd > 0) {
      g_tc_io_bytes += (uint64_t)rd;
      g_tc_ra_off = off;
      g_tc_ra_len = (uint32_t)rd;
      if ((uint32_t)rd >= len) {
        memcpy(dst, g_tc_ra_buf, len);
        mutexUnlock(&g_tc_io_lock);
        return (int)len;
      }
    }
    mutexUnlock(&g_tc_io_lock);
    return -1;
  }

  uint64_t io_t0 = (uint64_t)sceKernelGetProcessTimeWide();
  int got = sceIoPread(g_tc_bin_fd, dst, (SceSize)len, (SceOff)off);
  g_tc_io_us += (uint64_t)sceKernelGetProcessTimeWide() - io_t0;
  g_tc_io_calls++;
  if (got > 0) g_tc_io_bytes += (uint64_t)got;
  mutexUnlock(&g_tc_io_lock);
  return got == (int)len ? (int)len : -1;
}

static int tc_decode_into(const TcBlobEnt *e, uint8_t *dst,
                          uint8_t **scratch, size_t *scratch_cap) {
  if (!e || e->w == 0 || e->h == 0 || !dst)
    return -1;
  size_t nbytes = (size_t)e->w * (size_t)e->h * 4u;
  if (e->comp_sz == 0) {
    return tc_bin_pread(e->off, dst, (uint32_t)nbytes) == (int)nbytes ? 0 : -1;
  }
  if (*scratch_cap < e->comp_sz) {
    uint8_t *nb = (uint8_t *)realloc(*scratch, e->comp_sz);
    if (!nb)
      return -1;
    *scratch = nb;
    *scratch_cap = e->comp_sz;
  }
  if (tc_bin_pread(e->off, *scratch, e->comp_sz) != (int)e->comp_sz)
    return -1;
  uint64_t lz_t0 = (uint64_t)sceKernelGetProcessTimeWide();
  int dec_rc = vita_lz4_decompress(*scratch, (int)e->comp_sz, dst, (int)nbytes);
  __atomic_fetch_add(&g_tc_lz4_us, (uint64_t)sceKernelGetProcessTimeWide() - lz_t0, __ATOMIC_RELAXED);
  return dec_rc == (int)nbytes ? 0 : -1;
}

static int tc_decode_entry(const TcBlobEnt *e, uint32_t **out_bits,
                           uint8_t **scratch, size_t *scratch_cap) {
  if (!e || e->w == 0 || e->h == 0 || !g_op_new_arr)
    return -1;
  size_t nbytes = (size_t)e->w * (size_t)e->h * 4u;
  uint32_t *bits = (uint32_t *)g_op_new_arr(nbytes + 16u);
  if (!bits)
    return -1;
  memset((uint8_t *)bits + nbytes, 0, 16u);
  if (tc_decode_into(e, (uint8_t *)bits, scratch, scratch_cap) != 0) {
    if (g_op_delete_arr) g_op_delete_arr(bits);
    return -1;
  }
  *out_bits = bits;
  return 0;
}

static void texcache_init_dirs(void) {
  const char *apk = dcr_apk_path();
  SceIoStat st;
  if (apk && apk[0] && sceIoGetstat(apk, &st) == 0)
    g_texcache_apk_sz = (uint32_t)st.st_size;

  g_tc_blob = (TcBlobEnt *)calloc(TC_BLOB_CAP, sizeof(TcBlobEnt));
  if (!g_tc_blob) return;

  char bin_p[320], idx_p[320];
  snprintf(bin_p, sizeof bin_p, "%s/texcache.bin", dcr_game_root());
  snprintf(idx_p, sizeof idx_p, "%s/texcache.idx", dcr_game_root());

  int valid = 0;
  SceUID ifd = sceIoOpen(idx_p, SCE_O_RDONLY, 0);
  SceIoStat bst;
  if (ifd >= 0 && sceIoGetstat(bin_p, &bst) == 0) {
    TcIdxHdr hdr;
    if (sceIoRead(ifd, &hdr, sizeof hdr) == (int)sizeof hdr &&
        hdr.magic == TEXCACHE3_MAGIC && hdr.apk_sz == g_texcache_apk_sz) {
      valid = 1;
      g_tc_bin_end = (uint32_t)bst.st_size;
      TcBlobEnt batch[128];
      int r;
      while ((r = sceIoRead(ifd, batch, sizeof batch)) > 0) {
        int n = r / (int)sizeof(TcBlobEnt);
        for (int i = 0; i < n; i++) {
          uint64_t raw_sz = (uint64_t)batch[i].w * batch[i].h * 4ull;
          uint64_t disk_sz = batch[i].comp_sz ? (uint64_t)batch[i].comp_sz : raw_sz;
          uint64_t end = (uint64_t)batch[i].off + disk_sz;
          if (batch[i].w > 0 && batch[i].h > 0 && disk_sz > 0 && end <= g_tc_bin_end)
            tc_blob_put(&batch[i]);
        }
      }
    }
    sceIoClose(ifd);
  } else if (ifd >= 0) {
    sceIoClose(ifd);
  }

  if (valid) {
    g_tc_bin_fd = sceIoOpen(bin_p, SCE_O_RDWR, 0777);
    g_tc_idx_fd = sceIoOpen(idx_p, SCE_O_WRONLY | SCE_O_APPEND, 0777);
  } else {
    g_tc_bin_end = 0;
    g_tc_bin_fd = sceIoOpen(bin_p, SCE_O_RDWR | SCE_O_CREAT | SCE_O_TRUNC, 0777);
    g_tc_idx_fd = sceIoOpen(idx_p, SCE_O_WRONLY | SCE_O_CREAT | SCE_O_TRUNC, 0777);
    if (g_tc_idx_fd >= 0) {
      TcIdxHdr hdr = { TEXCACHE3_MAGIC, g_texcache_apk_sz };
      sceIoWrite(g_tc_idx_fd, &hdr, sizeof hdr);
    }
  }
  debugPrintf("[texcache] PVZ3 LZ4 blob ready: %u indexed (%u MB)\n",
              g_tc_blob_cnt, g_tc_bin_end >> 20);
}

static void *make_imagelib_image(int w, int h, uint32_t *bits) {
  void *img = g_op_new(1056);
  if (!img) {
    if (bits && g_op_delete_arr) g_op_delete_arr(bits);
    return NULL;
  }
  g_imagelib_ctor(img);
  *(int *)((char *)img + 0x04) = w;
  *(int *)((char *)img + 0x08) = h;
  *(void **)((char *)img + 0x0c) = bits;
  return img;
}

static void texcache_save_blob(uint64_t hash, uint64_t rel_hash, int w, int h, const void *bits) {
  if (!bits || w <= 0 || h <= 0 || w > 4096 || h > 4096)
    return;
  if (g_tc_bin_fd < 0 || g_tc_idx_fd < 0)
    return;
  size_t nbytes = (size_t)w * (size_t)h * 4u;

  /* Compress into reusable static buffers (<= 256 KB, 0 heap fragmentation, 0 stack htab);
   * store raw (comp_sz=0) if larger or LZ4 shrinks < 12.5%. */
  static uint8_t  s_comp_buf[256 * 1024];
  static uint32_t s_lz4_htab[4096];
  uint32_t comp_sz = 0;
  const void *wr_ptr = bits;
  size_t wr_len = nbytes;

  mutexLock(&g_tc_lock);
  if (!tc_blob_find(hash) && (uint64_t)g_tc_bin_end + wr_len < 320ull * 1024u * 1024u) {
    if (nbytes >= 64u && nbytes <= sizeof(s_comp_buf)) {
      size_t max_c = nbytes - (nbytes >> 3);
      int c = vita_lz4_compress((const uint8_t *)bits, (int)nbytes, s_comp_buf, (int)max_c, s_lz4_htab);
      if (c > 0) {
        comp_sz = (uint32_t)c;
        wr_ptr = s_comp_buf;
        wr_len = (size_t)c;
      }
    }
    uint32_t off = g_tc_bin_end;
    mutexLock(&g_tc_io_lock);
    int wr_ok = (sceIoPwrite(g_tc_bin_fd, wr_ptr, (SceSize)wr_len, (SceOff)off) == (int)wr_len);
    mutexUnlock(&g_tc_io_lock);
    if (wr_ok) {
      TcBlobEnt ent = { hash, rel_hash, off, comp_sz, (uint16_t)w, (uint16_t)h, 0 };
      if (sceIoWrite(g_tc_idx_fd, &ent, sizeof ent) == (int)sizeof ent) {
        g_tc_bin_end = off + (uint32_t)wr_len;
        tc_blob_put(&ent);
        g_tc_saved++;
        if (g_tc_saved == 1 || (g_tc_saved % 500) == 0)
          debugPrintf("[texcache] populated %u LZ4 textures (%u MB, hits=%u neon=%u)\n",
                      g_tc_saved, g_tc_bin_end >> 20, g_tc_hits, g_neon_hits);
      }
    }
  }
  mutexUnlock(&g_tc_lock);
}

static int normalize_rel_png(const char *s, int slen, char *out, size_t cap) {
  const char *p = s;
  int len = slen;
  const char *f = strstr(p, "/files/");
  if (f) { p = f + 7; len = slen - (int)(p - s); }
  else if (len > 0 && p[0] == '/') return 0; /* absolute path outside /files/ */
  if (strstr(p, "..")) return 0;
  while (len > 0 && (*p == '/' || *p == '\\' || (*p == '.' && len > 1 && (p[1] == '/' || p[1] == '\\')))) {
    p++; len--;
  }
  size_t el = img_ext_len(p, (size_t)len);
  if (el > 0)
    len -= (int)el;
  if (len <= 0 || (size_t)len >= cap) return 0;
  for (int i = 0; i < len; i++) {
    char c = p[i];
    if (c == '\\') c = '/';
    else if (c >= 'A' && c <= 'Z') c += 32;
    out[i] = c;
  }
  out[len] = 0;
  return len;
}

/* Returns 1 if `rel` has any override image on disk (data/files or external/files) */
static int img_exists_on_disk(const char *rel) {
  static const char *const roots[2] = { "data/files", "external/files" };
  static const char *const exts[3]  = { ".png", ".jpg", ".gif" };
  char disk[360];
  const char *gr = dcr_game_root();
  for (int r = 0; r < 2; r++) {
    for (int e = 0; e < 3; e++) {
      snprintf(disk, sizeof disk, "%s/%s/%s%s", gr, roots[r], rel, exts[e]);
      if (!dcr_dircache_missing(disk))
        return 1;
    }
  }
  return 0;
}

extern void vita_fps_prof_add_img(uint64_t us);

static void *hook_imagelib_get_image_impl(const void *std_str, int look_alpha, int check_exts, int is_alpha) {
  const char *s = std_str ? *(const char *const *)std_str : NULL;
  int slen = s ? ((const int *)s)[-3] : 0;
  /* Skip fonts (data/) and empty paths */
  if (!s || slen <= 0 || slen > 240 || has_substr_ci(s, "data/") || has_substr_ci(s, "data\\"))
    return g_orig_get_image(std_str, look_alpha, check_exts, is_alpha);

  uint64_t hash = fnv1a_64(s, slen, look_alpha, check_exts, is_alpha);
  char rel[240];
  int rlen = normalize_rel_png(s, slen, rel, sizeof rel);
  uint64_t rh = rlen > 0 ? fnv1a_path(rel, rlen) : 0;

  /* 1. Single-file sequential LZ4 texcache.bin hit (512 KB read-ahead, zero-copy LZ4);
   * skip cache when a loose override exists on disk (e.g. Vita logo / PS button sheets). */
  int on_disk_override = (rlen > 0 && img_exists_on_disk(rel));
  TcBlobEnt found = {0};
  int have_tc = 0;
  if (!on_disk_override) {
    mutexLock(&g_tc_lock);
    int slot = tc_blob_find_slot(hash);
    if (slot >= 0) {
      found = g_tc_blob[slot];
      have_tc = 1;
    }
    mutexUnlock(&g_tc_lock);
  }

  if (have_tc && g_tc_bin_fd >= 0) {
    uint64_t c1_t0 = (uint64_t)sceKernelGetProcessTimeWide();
    uint32_t *bits = NULL;
    mutexLock(&g_tc_dec_lock);
    int rc = tc_decode_entry(&found, &bits, &g_tc_c1_scratch, &g_tc_c1_cap);
    if (g_tc_c1_cap > 256u * 1024u) {
      free(g_tc_c1_scratch);
      g_tc_c1_scratch = NULL;
      g_tc_c1_cap = 0;
    }
    mutexUnlock(&g_tc_dec_lock);

    if (rc == 0 && bits) {
      void *img = make_imagelib_image(found.w, found.h, bits);
      g_tc_c1_us += (uint64_t)sceKernelGetProcessTimeWide() - c1_t0;
      if (img) {
        g_tc_hits++;
        if (g_tc_hits == 1 || (g_tc_hits % 500) == 0) {
          struct mallinfo mi = mallinfo();
          debugPrintf("[texcache] hits=%u neon=%u pf=%u neg=%u misses=%u | c1=%llu ms io=%llu ms (%u calls, %llu MB) lz4=%llu ms | heap=%u/%u MB\n",
                      g_tc_hits, g_neon_hits, g_pf_hits, g_tc_neg_hits, g_tc_misses,
                      (unsigned long long)(g_tc_c1_us / 1000ull),
                      (unsigned long long)(g_tc_io_us / 1000ull), g_tc_io_calls,
                      (unsigned long long)(g_tc_io_bytes >> 20),
                      (unsigned long long)(g_tc_lz4_us / 1000ull),
                      (unsigned)(mi.uordblks >> 20), (unsigned)(mi.arena >> 20));
        }
        return img;
      }
    }
  }

  /* 2. Negative cache + 2nd-core NEON pre-decoder + direct VitaSDK NEON libpng16 */
  if (g_apk_pngs && rlen > 0) {
    ApkPngEnt *e = apk_png_find(rh);
    int on_disk = on_disk_override;

    /* Fast negative hit: image stem is neither in the APK (any locale) nor on disk */
    if (!e && !on_disk) {
      g_tc_neg_hits++;
      return NULL;
    }

    if (!is_alpha && !on_disk && e && e->size >= 24) {
      /* 2a. Check 2nd-core pre-decoded ring buffer */
      uint32_t *pf_bits = NULL;
      int pf_w = 0, pf_h = 0;
      mutexLock(&g_pf_lock);
      for (int i = 0; i < PF_SLOTS; i++) {
        if (g_pf_slots[i].ready && g_pf_slots[i].rel_hash == rh) {
          pf_bits = g_pf_slots[i].bits;
          pf_w = g_pf_slots[i].w;
          pf_h = g_pf_slots[i].h;
          g_pf_slots[i].ready = 0;
          break;
        }
      }
      mutexUnlock(&g_pf_lock);
      if (pf_bits) {
        g_pf_hits++;
        texcache_save_blob(hash, rh, pf_w, pf_h, pf_bits);
        void *img = make_imagelib_image(pf_w, pf_h, pf_bits);
        if (img) return img;
      }

      /* 2b. Decode directly with VitaSDK ARM NEON libpng16 */
      if (!(look_alpha && e->has_alpha_pair)) {
        uint32_t *bits = NULL;
        int w = 0, h = 0;
        uint64_t nt0 = (uint64_t)sceKernelGetProcessTimeWide();
        int nrc = apk_png_decode_entry(e, &bits, &w, &h);
        g_tc_neon_us += (uint64_t)sceKernelGetProcessTimeWide() - nt0;
        if (nrc == 0) {
          g_neon_hits++;
          texcache_save_blob(hash, rh, w, h, bits);
          void *img = make_imagelib_image(w, h, bits);
          if (img) return img;
        }
      }
    }
  }

  g_tc_misses++;
  static int s_miss_logged;
  if (s_miss_logged < 8) {
    debugPrintf("[tc-miss] path='%.*s' look_a=%d is_a=%d\n", slen, s, look_alpha, is_alpha);
    s_miss_logged++;
  }
  void *img = g_orig_get_image(std_str, look_alpha, check_exts, is_alpha);
  if (!img)
    return NULL;

  int w = *(int *)((char *)img + 0x04);
  int h = *(int *)((char *)img + 0x08);
  void *bits = *(void **)((char *)img + 0x0c);
  uint8_t is_pal = *(uint8_t *)((char *)img + 0x18);
  void *pal_idx = *(void **)((char *)img + 0x41c);
  if (bits && !is_pal && !pal_idx)
    texcache_save_blob(hash, rh, w, h, bits);
  return img;
}

static void *hook_imagelib_get_image(const void *std_str, int look_alpha, int check_exts, int is_alpha) {
  if (dcr_config()->debug_log != DCR_LOG_FPS || !g_gl_tid || sceKernelGetThreadId() != g_gl_tid)
    return hook_imagelib_get_image_impl(std_str, look_alpha, check_exts, is_alpha);
  uint64_t t0 = (uint64_t)sceKernelGetProcessTimeWide();
  void *r = hook_imagelib_get_image_impl(std_str, look_alpha, check_exts, is_alpha);
  vita_fps_prof_add_img((uint64_t)sceKernelGetProcessTimeWide() - t0);
  return r;
}

static void install_imagelib_texcache_hook(void) {
  uintptr_t fn_rx = so_try_find_addr_rx(&g_mod_game, "_ZN8ImageLib8GetImageERKSsbbb");
  g_op_new        = (op_new_fn)so_try_find_addr_rx(&g_mod_game, "_Znwj");
  g_op_new_arr    = (op_new_fn)so_try_find_addr_rx(&g_mod_game, "_Znaj");
  g_imagelib_ctor = (imagelib_ctor_fn)so_try_find_addr_rx(&g_mod_game, "_ZN8ImageLib5ImageC1Ev");
  if (!fn_rx || !g_op_new || !g_op_new_arr || !g_imagelib_ctor)
    return;
  uintptr_t fn_va = fn_rx & ~1u;
  uint16_t *code = (uint16_t *)fn_va;
  /* Verify exact Thumb-2 prologue before patching:
   * stmdb sp!, {r4-r11, lr}; sub sp, #116; ldr.w r7, [pc, #2092] */
  if (code[0] != 0xe92d || code[1] != 0x4ff0 || code[2] != 0xb09d ||
      code[3] != 0xf8df || code[4] != 0x782c) {
    debugPrintf("[texcache] unexpected GetImage prologue, hook skipped\n");
    return;
  }
  uint32_t r7_const = *(uint32_t *)(fn_va + 0x834); /* literal pool at +0x834 (0x40552c) */
  uint16_t *tramp = (uint16_t *)cs_mmap(32, 0, NULL);
  if (!tramp)
    return;
  /* Build 24-byte Thumb-2 trampoline in g_pool */
  tramp[0] = 0xe92d; tramp[1] = 0x4ff0;             /* stmdb sp!, {r4-r11, lr} */
  tramp[2] = 0xb09d;                                 /* sub sp, #116 */
  tramp[3] = 0xf8df; tramp[4] = 0x7008;             /* ldr.w r7, [pc, #8] -> tramp+16 */
  tramp[5] = 0xf8df; tramp[6] = 0xf008;             /* ldr.w pc, [pc, #8] -> tramp+20 */
  tramp[7] = 0xbf00;                                 /* nop */
  *(uint32_t *)(tramp + 8)  = r7_const;
  *(uint32_t *)(tramp + 10) = (uint32_t)((fn_va + 10) | 1u);
  g_orig_get_image = (get_image_fn)((uintptr_t)tramp | 1u);

  /* Patch ImageLib::GetImage entry (10 bytes) -> hook_imagelib_get_image */
  uint16_t patch[5];
  patch[0] = 0xf8df; patch[1] = 0xf000;             /* ldr.w pc, [pc, #0] */
  *(uint32_t *)(patch + 2) = (uint32_t)((uintptr_t)&hook_imagelib_get_image | 1u);
  patch[4] = 0xbf00;                                 /* nop */
  memcpy(code, patch, sizeof patch);
  /* Stop RenderStateManager::Context ctors from pre-reserving 256 JournalEntries (11,264 B
   * each, ~80-120 MB wasted across thousands of empty contexts); vector still grows on demand. */
  {
    uintptr_t c1 = so_try_find_addr_rx(&g_mod_game, "_ZN4Sexy18RenderStateManager7ContextC1Ev");
    uintptr_t c2 = so_try_find_addr_rx(&g_mod_game, "_ZN4Sexy18RenderStateManager7ContextC1ERKS1_");
    int patched = 0;
    if (c1) {
      uint16_t *p = (uint16_t *)((c1 & ~1u) + 4u);
      if (p[0] == 0xf44fu && p[1] == 0x7180u) { p[0] = 0xf04fu; p[1] = 0x0100u; patched++; }
    }
    if (c2) {
      uint16_t *p = (uint16_t *)((c2 & ~1u) + 8u);
      if (p[0] == 0xf44fu && p[1] == 0x7180u) { p[0] = 0xf04fu; p[1] = 0x0100u; patched++; }
    }
    if (patched)
      debugPrintf("[mem] patched %d RenderStateManager::Context::reserve(256 -> 0) sites\n", patched);
  }
  texcache_init_dirs();
  debugPrintf("[texcache] hooked ImageLib::GetImage (apk_sz=%u)\n", g_texcache_apk_sz);
}

typedef void (*plant_draw_seed_fn)(void *g, int seed_type, int imitater_type,
                                   int variation, uint32_t posx_bits, uint32_t posy_bits);
typedef int  (*board_can_plant_fn)(void *board, int gx, int gy, int seed_type);
typedef void *(*ctrl_get_seedbank_fn)(void *ctrl);

static plant_draw_seed_fn   g_plant_draw_seed;
static board_can_plant_fn   g_board_can_plant;
static ctrl_get_seedbank_fn g_ctrl_get_seedbank;

static void vita_draw_plant_preview(void *ctrl, void *g, int gx, int gy) {
  if (!ctrl || !g || !g_plant_draw_seed || !g_board_can_plant)
    return;
  if (*(uint8_t *)((char *)ctrl + 0xc8)) /* mIsCobCannonSelected */
    return;
  void *board = *(void **)((char *)ctrl + 0x38);
  int seed = *(int *)((char *)ctrl + 0xb8); /* mSelectedSeedType */
  if (!board || seed < 0 || seed >= 80)
    return;
  int imitater = -1; /* SEED_NONE */
  if (seed == 48 && g_ctrl_get_seedbank) { /* SEED_IMITATER */
    int idx = *(int *)((char *)ctrl + 0xb4);
    void *sb = g_ctrl_get_seedbank(ctrl);
    if (sb && idx >= 0 && idx < 10) {
      int im = *(int *)((char *)sb + 144 + idx * 116);
      if (im >= 0 && im < 48) {
        imitater = 48;
        seed = im;
      }
    }
  }
  if (g_board_can_plant(board, gx, gy, seed) != 0)
    return;
  /* Graphics state already has SetColorizeImages(true) + Color(255,255,255,125) and grid translate */
  g_plant_draw_seed(g, seed, imitater, 0, 0u, 0u);
}

typedef void (*helptext_draw_fn)(void *widget, void *g);
typedef void *(*imgfont_dup_fn)(void *font);
typedef void (*imgfont_scale_fn)(void *font, double scale);

static helptext_draw_fn g_orig_helptext_draw;
static imgfont_dup_fn   g_imgfont_dup;
static imgfont_scale_fn g_imgfont_scale;
static void           **g_font_bt32;

static void hook_helptext_draw(void *widget, void *g) {
  if (widget && g_font_bt32 && *g_font_bt32) {
    void **font_p = (void **)((char *)widget + 0x104);
    if (*font_p == *g_font_bt32) {
      static void *s_scaled;
      if (!s_scaled && g_imgfont_dup && g_imgfont_scale) {
        s_scaled = g_imgfont_dup(*g_font_bt32);
        if (s_scaled)
          g_imgfont_scale(s_scaled, 0.62);
      }
      if (s_scaled)
        *font_p = s_scaled;
    }
  }
  g_orig_helptext_draw(widget, g);
}

static void patch_vita_ui_tweaks(void) {
  uintptr_t fn_rx = so_try_find_addr_rx(&g_mod_game, "_ZN11TitleScreen4DrawEPN4Sexy8GraphicsE");
  if (fn_rx) {
    /* Shift LoadBar_grass x from 164 (0xa4) -> 174 (0xae) so it aligns with LoadBar_dirt (168+6=174) */
    uint8_t *base = (uint8_t *)(fn_rx & ~1u);
    uint16_t *p1 = (uint16_t *)(base + (0x1a6e26u - 0x1a6cf8u)); /* full grass DrawImage r2 */
    uint16_t *p2 = (uint16_t *)(base + (0x1a7214u - 0x1a6cf8u)); /* progress ClipRect r1 */
    uint16_t *p3 = (uint16_t *)(base + (0x1a7236u - 0x1a6cf8u)); /* progress DrawImage r2 */
    if (*p1 == 0x22a4u && *p2 == 0x21a4u && *p3 == 0x22a4u) {
      *p1 = 0x22aeu;
      *p2 = 0x21aeu;
      *p3 = 0x22aeu;
      debugPrintf("[ui] aligned TitleScreen LoadBar_grass x: 164 -> 174\n");
    }
  }
  /* Disable "Player 2, press + to join!" in MainMenu::GotFocus (LawnApp+2744: 2 -> 0) */
  uintptr_t mm_rx = so_try_find_addr_rx(&g_mod_game, "_ZN8MainMenu8GotFocusEv");
  if (mm_rx) {
    uint16_t *mov2 = (uint16_t *)((mm_rx & ~1u) + (0x19a1d4u - 0x19a0a0u));
    if (*mov2 == 0x2202u) {
      *mov2 = 0x2200u; /* movs r2, #0 */
      debugPrintf("[ui] disabled Player 2 join prompt (MainMenu::GotFocus)\n");
    }
  }
  /* Xbox 360-style translucent plant preview: replace offscreen mPreviewImage draw at
   * GamepadControls::DrawPreview+0x184 (0x1c00d0..0x1c00ea) with direct Plant::DrawSeedType */
  uintptr_t dp_rx = so_try_find_addr_rx(&g_mod_game, "_ZN15GamepadControls11DrawPreviewEPN4Sexy8GraphicsE");
  g_plant_draw_seed = (plant_draw_seed_fn)so_try_find_addr_rx(
      &g_mod_game, "_ZN5Plant12DrawSeedTypeEPN4Sexy8GraphicsE8SeedTypeS3_13DrawVariationff");
  g_board_can_plant = (board_can_plant_fn)so_try_find_addr_rx(
      &g_mod_game, "_ZN5Board10CanPlantAtEii8SeedType");
  g_ctrl_get_seedbank = (ctrl_get_seedbank_fn)so_try_find_addr_rx(
      &g_mod_game, "_ZN15GamepadControls11GetSeedBankEv");
  if (dp_rx && g_plant_draw_seed && g_board_can_plant) {
    uint16_t *site = (uint16_t *)((dp_rx & ~1u) + (0x1c00d0u - 0x1bff4cu));
    /* Verify exact original Thumb-2 opcodes: mvn.w r1, #255; mov r0, r4; mov r2, r1 */
    if (site[0] == 0xf06fu && site[1] == 0x01ffu && site[2] == 0x4620u && site[3] == 0x460au) {
      uint16_t stub[13];
      stub[0]  = 0x4648u; /* mov r0, r9 (GamepadControls *this) */
      stub[1]  = 0x4621u; /* mov r1, r4 (Graphics *g) */
      stub[2]  = 0x4632u; /* mov r2, r6 (gridX) */
      stub[3]  = 0x4643u; /* mov r3, r8 (gridY) */
      stub[4]  = 0xf8dfu; /* ldr.w ip, [pc, #8] -> site+20 (stub[10]) */
      stub[5]  = 0xc008u;
      stub[6]  = 0x47e0u; /* blx ip */
      stub[7]  = 0xe004u; /* b.n +8 -> 0x1c00ea */
      stub[8]  = 0xbf00u; /* nop */
      stub[9]  = 0xbf00u; /* nop */
      *(uint32_t *)(stub + 10) = (uint32_t)((uintptr_t)&vita_draw_plant_preview | 1u);
      stub[12] = 0xbf00u; /* nop */
      memcpy(site, stub, sizeof stub);
      /* NOP stale red-tint branch at 0x1c00c0 (beq.w 0x1c02dc) so moving off an occupied tile
       * onto a free tile does not flash red while mCanPickUp / reason is still stale. */
      uint16_t *red_br = (uint16_t *)((dp_rx & ~1u) + (0x1c00c0u - 0x1bff4cu));
      if (red_br[0] == 0xf000u && red_br[1] == 0x810cu) {
        red_br[0] = 0xbf00u;
        red_br[1] = 0xbf00u;
      }
      debugPrintf("[ui] enabled translucent plant preview in GamepadControls::DrawPreview\n");
    }
  }
  /* Scale HelpTextWidget Controls page (page 2) font BrianneTod32 to 62%, matching pvz_touch_nx */
  uintptr_t ht_ztv  = so_try_find_addr_rx(&g_mod_game, "_ZTV14HelpTextWidget");
  uintptr_t ht_draw = so_try_find_addr_rx(&g_mod_game, "_ZN14HelpTextWidget4DrawEPN4Sexy8GraphicsE");
  g_font_bt32       = (void **)so_try_find_addr_rx(&g_mod_game, "_ZN4Sexy17FONT_BRIANNETOD32E");
  g_imgfont_dup     = (imgfont_dup_fn)so_try_find_addr_rx(&g_mod_game, "_ZN4Sexy9ImageFont9DuplicateEv");
  g_imgfont_scale   = (imgfont_scale_fn)so_try_find_addr_rx(&g_mod_game, "_ZN4Sexy9ImageFont8SetScaleEd");
  if (ht_ztv && ht_draw && g_font_bt32 && g_imgfont_dup && g_imgfont_scale) {
    uintptr_t *vt = (uintptr_t *)(ht_ztv + 8);
    for (int i = 0; i < 64; i++) {
      if (vt[i] == ht_draw) {
        g_orig_helptext_draw = (helptext_draw_fn)vt[i];
        vt[i] = (uintptr_t)&hook_helptext_draw;
        debugPrintf("[ui] hooked HelpTextWidget::Draw (BrianneTod32 -> 62%%)\n");
        break;
      }
    }
  }
}

typedef int   (*lawnapp_process_msg_fn)(void *app, void *event);
typedef int   (*gamepad_get_idx_fn)(void *app, int dev_id, int sub_id);
typedef void *(*gamepad_get_fn)(void *app, int idx);
typedef void  (*gamepad_check_ev_fn)(void *gamepad, void *event);
typedef void  (*gamepad_update_fn)(void *self, uint32_t dt_bits);
typedef void  (*draw_dig_ind_fn)(void *self, void *g, uint32_t x_bits,
                                 uint32_t y_bits, uint32_t pct_bits);
typedef void  (*gfx_set_color_fn)(void *g, const int *rgba);
typedef void  (*gfx_set_colorize_fn)(void *g, int on);
typedef int   (*seedchooser_keydown_fn)(void *self, int keycode);
typedef void  (*seedchooser_gbd_fn)(void *self, int btn, int player, unsigned flags);
typedef int   (*seedchooser_cursor_fn)(void *self, int player);
typedef int   (*seedchooser_has_pkt_fn)(void *self, int seed_type, int is_zombie);
typedef void  (*plant_die_fn)(void *plant);
typedef void  (*seedchooser_draw_fn)(void *self, void *g);
typedef void  (*gfx_translate_fn)(void *g, int x, int y);
typedef void  (*gamebutton_draw_fn)(void *btn, void *g);
typedef int   (*seedchooser_nextdir_fn)(void *self, int seed, int dir);
typedef void  (*seedchooser_onstart_fn)(void *self);
typedef int   (*challenge_keydown_fn)(void *self, int keycode);
typedef void  (*challenge_update_fn)(void *self);

static lawnapp_process_msg_fn g_orig_lawnapp_process_msg;
static gamepad_get_idx_fn     g_gamepad_get_idx;
static gamepad_get_fn         g_gamepad_get;
static gamepad_check_ev_fn    g_gamepad_check_ev;
static gamepad_update_fn      g_orig_gamepad_update;
static draw_dig_ind_fn        g_orig_draw_dig_ind;
static gfx_set_color_fn       g_gfx_set_color;
static gfx_set_colorize_fn    g_gfx_set_colorize;
static seedchooser_keydown_fn g_orig_seedchooser_keydown;
static seedchooser_gbd_fn     g_seedchooser_gbd;
static seedchooser_cursor_fn  g_orig_should_display_cursor;
static seedchooser_has_pkt_fn g_seedchooser_has_packet;
static plant_die_fn           g_orig_plant_die;
static seedchooser_draw_fn    g_orig_seedchooser_draw;
static gfx_translate_fn       g_gfx_translate;
static gamebutton_draw_fn     g_gamebutton_draw;
static seedchooser_gbd_fn     g_orig_seedchooser_gbd;
static seedchooser_nextdir_fn g_seedchooser_nextdir;
static seedchooser_onstart_fn g_seedchooser_onstart;
static void                  *g_sc_start_self;
static int                    g_sc_start_focused;

static challenge_keydown_fn   g_orig_challenge_keydown;
static challenge_update_fn    g_orig_challenge_update;
static void                  *g_cs_anim_self;
static void                  *g_cs_anim_btn;
static int                    g_cs_anim_key;   /* 0x0d (Return) or 0x1b (Escape) */
static int                    g_cs_anim_ticks; /* countdown frames for touch-like press */
static int                    g_cs_anim_is_back;

static int sc_start_ready(void *self) {
  void *btn = *(void *const *)((const char *)self + 0xf00);
  return btn && *(const uint8_t *)((const char *)btn + 0x74) &&
         !*(const uint8_t *)((const char *)btn + 0x76) && /* !mDisabled */
         !*(const uint8_t *)((const char *)btn + 0x305);
}

/* Suppress Homura's flashing "[HELP_TEXT_2_START]" ("START START GAME") prompt
 * in gamepad mode and draw the styled mStartButton ("Let's Rock / Start") instead. */
static void hook_seedchooser_draw(void *self, void *g) {
  if (!self || !g) {
    g_orig_seedchooser_draw(self, g);
    return;
  }
  if (g_sc_start_self != self) {
    g_sc_start_self = self;
    g_sc_start_focused = 0;
  }
  uint8_t *show_help = (uint8_t *)((char *)self + 0x104);
  uint8_t saved_help = *show_help;
  *show_help = 0;
  g_orig_seedchooser_draw(self, g);
  *show_help = saved_help;

  void *btn = *(void *const *)((const char *)self + 0xf00);
  if (btn && g_gfx_translate && g_gamebutton_draw &&
      *(const uint8_t *)((const char *)btn + 0x74) &&   /* mVisible */
      !*(const uint8_t *)((const char *)btn + 0x305)) { /* !mBtnNoDraw */
    int ready = sc_start_ready(self);
    if (g_sc_start_focused && !ready)
      g_sc_start_focused = 0;
    /* Keep both COLOR_LABEL and COLOR_LABEL_HILITE visible when enabled, since
     * EnableStartButton(true) sets +0x79 (making GameButton::Draw use mColors[1]). */
    if (ready) {
      int *cols = *(int **)((char *)btn + 0x7c);
      int *cols_end = *(int **)((char *)btn + 0x80);
      if (cols && cols_end >= cols + 8) {
        int r = 255, gr = 255, b = g_sc_start_focused ? 80 : 255, a = 255;
        cols[0] = r; cols[1] = gr; cols[2] = b; cols[3] = a;
        cols[4] = r; cols[5] = gr; cols[6] = b; cols[7] = a;
      }
    }
    *(double *)((char *)btn + 0x310) = g_sc_start_focused ? 1.0 : 0.0; /* mOverAlpha */
    int bx = *(const int *)((const char *)btn + 0x34);
    int by = *(const int *)((const char *)btn + 0x38) - (g_sc_start_focused ? 2 : 0);
    g_gfx_translate(g, bx, by);
    g_gamebutton_draw(btn, g);
    g_gfx_translate(g, -bx, -by);
  }
}

static void hook_seedchooser_gbd(void *self, int btn, int player, unsigned flags) {
  if (self && player == 0 && g_seedchooser_nextdir && g_seedchooser_onstart) {
    if (g_sc_start_focused) {
      if (btn == 0 || btn == 16) { /* UP / DPAD_UP: back to bottom seed row */
        g_sc_start_focused = 0;
        return;
      }
      if (btn == 6 && sc_start_ready(self)) { /* A (Cross): press Start */
        g_sc_start_focused = 0;
        g_seedchooser_onstart(self);
        return;
      }
      if (btn == 2 || btn == 3 || btn == 18 || btn == 19) /* LEFT/RIGHT */
        return;
    } else if ((btn == 1 || btn == 17) && sc_start_ready(self)) { /* DOWN / DPAD_DOWN */
      int idx = *(const int *)((const char *)self + 0xed8); /* mSeedIndex1 */
      if (g_seedchooser_nextdir(self, idx, 1 /* SEED_DIR_DOWN */) == idx) {
        g_sc_start_focused = 1;
        return;
      }
    }
  }
  g_orig_seedchooser_gbd(self, btn, player, flags);
}

/* Homura's GameStats::ChangeMiscStat returns mMiscStats[i] + delta without
 * storing it back, so Plant::Die_Origin never increments PLANTS_KILLED. */
static void hook_plant_die(void *plant) {
  int was_dead = plant ? *(const uint8_t *)((const char *)plant + 337) : 1;
  g_orig_plant_die(plant);
  if (!was_dead && plant && *(const uint8_t *)((const char *)plant + 337)) {
    void *app = *(void *const *)((const char *)plant + 0x10);
    if (app) {
      void *pinfo = *(void *const *)((const char *)app + 0x92c);
      if (pinfo)
        (*(int *)((char *)pinfo + 0x780))++;
    }
  }
}

/* Sexy::GamepadApp::ProcessMessage only compares (event->mDeviceId << 16) against
 * mGamepads[i]->mDeviceId, ignoring mSubId (+12), so Gamepad::CheckEvent never runs
 * and IsButtonDown() always reads false (breaking hold-O shovel, Square butter, L/R). */
static int hook_lawnapp_process_message(void *app, void *event) {
  if (app && event && g_gamepad_get_idx && g_gamepad_get && g_gamepad_check_ev) {
    uint32_t ev_type = *(const uint32_t *)((const char *)event + 0);
    if (ev_type == 1u || ev_type == 2u) {
      int dev_id = *(const int *)((const char *)event + 8);
      int sub_id = *(const int *)((const char *)event + 12);
      int idx = g_gamepad_get_idx(app, dev_id, sub_id);
      if (idx >= 0) {
        void *gp = g_gamepad_get(app, idx);
        if (gp)
          g_gamepad_check_ev(gp, event);
      }
    }
  }
  return g_orig_lawnapp_process_msg(app, event);
}

/* Complete shovel dig as soon as the 1.3 s ring fills while O is still held. */
static void hook_gamepad_controls_update(void *self, uint32_t dt_bits) {
  if (self && *(const int *)((const char *)self + 0x60) == 8 &&
      *(const float *)((const char *)self + 0x68) > 1.3f) {
    typedef void (*goto_state_fn)(void *, int);
    void **vtbl = *(void ***)self;
    ((goto_state_fn)vtbl[13])(self, 1); /* vtable+0x34 = GotoState(NORMAL) */
  }
  g_orig_gamepad_update(self, dt_bits);
}

/* DrawPreview leaves SetColorizeImages(true) + dark recharging grey active on g,
 * turning the shovel dig indicator into a black circle on levels with a seed bank. */
static void hook_draw_dig_indicator(void *self, void *g, uint32_t x_bits,
                                    uint32_t y_bits, uint32_t pct_bits) {
  if (g && g_gfx_set_color && g_gfx_set_colorize) {
    static const int k_white[4] = {255, 255, 255, 255};
    g_gfx_set_color(g, k_white);
    g_gfx_set_colorize(g, 0);
  }
  g_orig_draw_dig_ind(self, g, x_bits, y_bits, pct_bits);
}

/* Android DPAD_UP..RIGHT arrive as Sexy KEYCODE_LEFT..DOWN (37..40), which
 * Gamepad::MapFromkeyCode() rejects (-1), so SeedChooserScreen::KeyDown drops
 * them when HasGamepad() is true. Forward them as GAMEPAD_BUTTON_DPAD_*. */
static int hook_seedchooser_keydown(void *self, int keycode) {
  if (self && g_seedchooser_gbd && *(void **)((const char *)self + 0xdc) == NULL) {
    int btn = -1;
    if (keycode == 38)      btn = 16; /* KEYCODE_UP    -> GAMEPAD_BUTTON_DPAD_UP */
    else if (keycode == 40) btn = 17; /* KEYCODE_DOWN  -> GAMEPAD_BUTTON_DPAD_DOWN */
    else if (keycode == 37) btn = 18; /* KEYCODE_LEFT  -> GAMEPAD_BUTTON_DPAD_LEFT */
    else if (keycode == 39) btn = 19; /* KEYCODE_RIGHT -> GAMEPAD_BUTTON_DPAD_RIGHT */
    if (btn >= 0) {
      g_seedchooser_gbd(self, btn, 0, 0);
      return 1;
    }
  }
  return g_orig_seedchooser_keydown(self, keycode);
}

/* Homura's SeedChooserScreen::Draw::DrawDraggingSeed omits HasPacket(), so hovering
 * a locked plant slot draws the locked plant card as if unlocked. */
static int hook_should_display_cursor(void *self, int player_idx) {
  if (player_idx == 0 && self == g_sc_start_self && g_sc_start_focused)
    return 0;
  int show = g_orig_should_display_cursor(self, player_idx);
  if (!show || !self || !g_seedchooser_has_packet)
    return show;
  if (*(const uint8_t *)((const char *)self + 0xee4)) /* mIsZombieChooser */
    return show;
  int seed = *(const int *)((const char *)self + (player_idx ? 0xedc : 0xed8));
  if (seed >= 0 && !g_seedchooser_has_packet(self, seed, 0))
    return 0;
  return show;
}

/* ChallengeScreen::KeyDown in libGameMain only accepts RETURN (0x0d) and ESCAPE (0x1b),
 * ignoring GAMEPAD_A (0x130 / Cross) and GAMEPAD_B (0x131 / Circle). Map X/O and hold
 * the target ButtonWidget's mIsDown/mIsOver for 8 ticks to mimic a touch press. */
static int hook_challenge_keydown(void *self, int keycode) {
  if (self && g_orig_challenge_keydown) {
    if (g_cs_anim_self == self && g_cs_anim_ticks > 0) {
      if (keycode == 0x130 || keycode == 0x131 || keycode == 0x08)
        return 1; /* ignore repeat while press animation is playing */
    }
    if (keycode == 0x130) { /* KEYCODE_GAMEPAD_A (Cross / X) */
      int sel = *(const int *)((const char *)self + 0x5e8); /* mSelectedChallengeIndex */
      void *btn = (sel >= 0 && sel < 94) ? *(void *const *)((const char *)self + 0x104 + sel * 4) : NULL;
      if (btn && !*(const uint8_t *)((const char *)btn + 0x76)) { /* unlocked (!mDisabled) */
        *(uint8_t *)((char *)btn + 0x78) = 1; /* mIsDown */
        *(uint8_t *)((char *)btn + 0x79) = 1; /* mIsOver */
        g_cs_anim_self = self;
        g_cs_anim_btn = btn;
        g_cs_anim_key = 0x0d; /* KEYCODE_RETURN */
        g_cs_anim_ticks = 8;
        g_cs_anim_is_back = 0;
        return 1;
      }
      return g_orig_challenge_keydown(self, 0x0d);
    }
    if (keycode == 0x131 || keycode == 0x08) { /* KEYCODE_GAMEPAD_B (Circle / O) or BACK */
      void *back = *(void *const *)((const char *)self + 0x5f0); /* Homura mBackButton */
      if (back && *(const uint8_t *)((const char *)back + 0x74) &&   /* mVisible */
          !*(const uint8_t *)((const char *)back + 0x76) &&          /* !mDisabled */
          !*(const uint8_t *)((const char *)back + 0x305)) {         /* !mBtnNoDraw */
        *(uint8_t *)((char *)back + 0x78) = 1;   /* mIsDown */
        *(uint8_t *)((char *)back + 0x79) = 1;   /* mIsOver */
        *(double *)((char *)back + 0x310) = 1.0; /* mOverAlpha */
        g_cs_anim_self = self;
        g_cs_anim_btn = back;
        g_cs_anim_key = 0x1b; /* KEYCODE_ESCAPE */
        g_cs_anim_ticks = 8;
        g_cs_anim_is_back = 1;
        return 1;
      }
      return g_orig_challenge_keydown(self, 0x1b);
    }
  }
  return g_orig_challenge_keydown(self, keycode);
}

static void hook_challenge_update(void *self) {
  g_orig_challenge_update(self);
  if (self && g_cs_anim_self == self && g_cs_anim_ticks > 0) {
    void *btn = g_cs_anim_btn;
    if (--g_cs_anim_ticks > 0) {
      if (btn) {
        *(uint8_t *)((char *)btn + 0x78) = 1;
        *(uint8_t *)((char *)btn + 0x79) = 1;
        if (g_cs_anim_is_back)
          *(double *)((char *)btn + 0x310) = 1.0;
      }
    } else {
      int key = g_cs_anim_key;
      if (btn) {
        *(uint8_t *)((char *)btn + 0x78) = 0;
        *(uint8_t *)((char *)btn + 0x79) = 0;
        if (g_cs_anim_is_back)
          *(double *)((char *)btn + 0x310) = 0.0;
      }
      g_cs_anim_self = NULL;
      g_cs_anim_btn = NULL;
      g_cs_anim_key = 0;
      if (g_orig_challenge_keydown && key)
        g_orig_challenge_keydown(self, key);
    }
  }
}

static void install_gamepad_hooks(void) {
  uintptr_t app_ztv = so_try_find_addr_rx(&g_mod_game, "_ZTV7LawnApp");
  uintptr_t app_pm  = so_try_find_addr_rx(&g_mod_game, "_ZN7LawnApp14ProcessMessageERN4Sexy5EventE");
  if (!app_pm)
    app_pm = so_try_find_addr_rx(&g_mod_game, "_ZN4Sexy10GamepadApp14ProcessMessageERNS_5EventE");
  g_gamepad_get_idx  = (gamepad_get_idx_fn)so_try_find_addr_rx(&g_mod_game, "_ZN4Sexy10GamepadApp15GetGamepadIndexEii");
  g_gamepad_get      = (gamepad_get_fn)so_try_find_addr_rx(&g_mod_game, "_ZN4Sexy10GamepadApp10GetGamepadEi");
  g_gamepad_check_ev = (gamepad_check_ev_fn)so_try_find_addr_rx(&g_mod_game, "_ZN4Sexy7Gamepad10CheckEventERKNS_5EventE");
  if (app_ztv && app_pm && g_gamepad_get_idx && g_gamepad_get && g_gamepad_check_ev) {
    uintptr_t *vt = (uintptr_t *)(app_ztv + 8);
    for (int i = 0; i < 256; i++) {
      if (vt[i] == app_pm) {
        g_orig_lawnapp_process_msg = (lawnapp_process_msg_fn)vt[i];
        vt[i] = (uintptr_t)&hook_lawnapp_process_message;
        debugPrintf("[input] hooked LawnApp::ProcessMessage at vtable[%d] (held buttons)\n", i);
        break;
      }
    }
  }

  uintptr_t gp_ztv = so_try_find_addr_rx(&g_mod_game, "_ZTV15GamepadControls");
  uintptr_t gp_upd = so_try_find_addr_rx(&g_mod_game, "_ZN15GamepadControls6UpdateEf");
  if (gp_ztv && gp_upd) {
    uintptr_t *vt = (uintptr_t *)(gp_ztv + 8);
    for (int i = 0; i < 32; i++) {
      if (vt[i] == gp_upd) {
        g_orig_gamepad_update = (gamepad_update_fn)vt[i];
        vt[i] = (uintptr_t)&hook_gamepad_controls_update;
        debugPrintf("[input] hooked GamepadControls::Update at vtable[%d] (auto-dig)\n", i);
        break;
      }
    }
  }

  /* Reset Graphics colorize state at DrawDigIndicator entry (requires writable code + pool) */
  if (g_pool) {
    uintptr_t dig_rx = so_try_find_addr_rx(&g_mod_game, "_ZN15GamepadControls16DrawDigIndicatorEPN4Sexy8GraphicsEfff");
    g_gfx_set_color    = (gfx_set_color_fn)so_try_find_addr_rx(&g_mod_game, "_ZN4Sexy8Graphics8SetColorERKNS_5ColorE");
    g_gfx_set_colorize = (gfx_set_colorize_fn)so_try_find_addr_rx(&g_mod_game, "_ZN4Sexy8Graphics17SetColorizeImagesEb");
    if (dig_rx && g_gfx_set_color && g_gfx_set_colorize) {
      uintptr_t dig_va = dig_rx & ~1u;
      uint16_t *code = (uint16_t *)dig_va;
      /* stmdb sp!, {r4-r11, lr}; vpush {d8-d13}; sub.w sp, sp, #9600 (12 bytes, no PC-rel) */
      if (code[0] == 0xe92d && code[1] == 0x4ff0 && code[2] == 0xed2d &&
          code[3] == 0x8b0c && code[4] == 0xf5ad && code[5] == 0x5d16) {
        uint16_t *tramp = (uint16_t *)cs_mmap(32, 0, NULL);
        if (tramp) {
          memcpy(tramp, code, 12);
          tramp[6] = 0xf8df; tramp[7] = 0xf000; /* ldr.w pc, [pc, #0] */
          *(uint32_t *)(tramp + 8) = (uint32_t)((dig_va + 12) | 1u);
          g_orig_draw_dig_ind = (draw_dig_ind_fn)((uintptr_t)tramp | 1u);
          uint16_t patch[6];
          patch[0] = 0xf8df; patch[1] = 0xf000; /* ldr.w pc, [pc, #0] */
          *(uint32_t *)(patch + 2) = (uint32_t)((uintptr_t)&hook_draw_dig_indicator | 1u);
          patch[4] = 0xbf00; patch[5] = 0xbf00; /* nop; nop */
          memcpy(code, patch, sizeof patch);
          debugPrintf("[ui] hooked GamepadControls::DrawDigIndicator (reset colorize)\n");
        }
      }
    }

    uintptr_t sdc_rx = so_try_find_addr_rx(&g_mod_game, "_ZN17SeedChooserScreen19ShouldDisplayCursorEi");
    g_seedchooser_has_packet = (seedchooser_has_pkt_fn)so_try_find_addr_rx(&g_mod_game, "_ZN17SeedChooserScreen9HasPacketEib");
    if (sdc_rx && g_seedchooser_has_packet) {
      uintptr_t sdc_va = sdc_rx & ~1u;
      uint16_t *code = (uint16_t *)sdc_va;
      /* ldr.w r3, [r0, #0xe90]; add.w r2, r1, #0x8c; ldr.w r3, [r3, r2, lsl #2] (12 bytes) */
      if (code[0] == 0xf8d0 && code[1] == 0x3e90 && code[2] == 0xf101 &&
          code[3] == 0x028c && code[4] == 0xf853 && code[5] == 0x3022) {
        uint16_t *tramp = (uint16_t *)cs_mmap(32, 0, NULL);
        if (tramp) {
          memcpy(tramp, code, 12);
          tramp[6] = 0xf8df; tramp[7] = 0xf000; /* ldr.w pc, [pc, #0] */
          *(uint32_t *)(tramp + 8) = (uint32_t)((sdc_va + 12) | 1u);
          g_orig_should_display_cursor = (seedchooser_cursor_fn)((uintptr_t)tramp | 1u);
          uint16_t patch[6];
          patch[0] = 0xf8df; patch[1] = 0xf000; /* ldr.w pc, [pc, #0] */
          *(uint32_t *)(patch + 2) = (uint32_t)((uintptr_t)&hook_should_display_cursor | 1u);
          patch[4] = 0xbf00; patch[5] = 0xbf00; /* nop; nop */
          memcpy(code, patch, sizeof patch);
          debugPrintf("[ui] hooked SeedChooserScreen::ShouldDisplayCursor (hide locked preview)\n");
        }
      }
    }
  }

  uintptr_t sc_ztv = so_try_find_addr_rx(&g_mod_game, "_ZTV17SeedChooserScreen");
  uintptr_t sc_kd  = so_try_find_addr_rx(&g_mod_game, "_ZN17SeedChooserScreen7KeyDownEN4Sexy7KeyCodeE");
  uintptr_t sc_drw = so_try_find_addr_rx(&g_mod_game, "_ZN17SeedChooserScreen4DrawEPN4Sexy8GraphicsE");
  uintptr_t sc_gbd = so_try_find_addr_rx(
      &g_mod_game, "_ZN17SeedChooserScreen14GameButtonDownEN4Sexy13GamepadButtonEij");
  g_seedchooser_gbd = (seedchooser_gbd_fn)sc_gbd;
  g_gfx_translate = (gfx_translate_fn)so_try_find_addr_rx(&g_mod_game, "_ZN4Sexy8Graphics9TranslateEii");
  g_gamebutton_draw = (gamebutton_draw_fn)so_try_find_addr_rx(&g_mod_game, "_ZN10GameButton4DrawEPN4Sexy8GraphicsE");
  g_seedchooser_nextdir = (seedchooser_nextdir_fn)so_try_find_addr_rx(
      &g_mod_game, "_ZN17SeedChooserScreen16GetNextSeedInDirEiNS_7SeedDirE");
  g_seedchooser_onstart = (seedchooser_onstart_fn)so_try_find_addr_rx(
      &g_mod_game, "_ZN17SeedChooserScreen13OnStartButtonEv");
  if (sc_ztv) {
    uintptr_t *vt = (uintptr_t *)(sc_ztv + 8);
    for (int i = 0; i < 160; i++) {
      if (sc_kd && g_seedchooser_gbd && vt[i] == sc_kd) {
        g_orig_seedchooser_keydown = (seedchooser_keydown_fn)vt[i];
        vt[i] = (uintptr_t)&hook_seedchooser_keydown;
        debugPrintf("[input] hooked SeedChooserScreen::KeyDown at vtable[%d] (D-pad)\n", i);
      } else if (sc_drw && g_gfx_translate && g_gamebutton_draw && vt[i] == sc_drw) {
        g_orig_seedchooser_draw = (seedchooser_draw_fn)vt[i];
        vt[i] = (uintptr_t)&hook_seedchooser_draw;
        debugPrintf("[ui] hooked SeedChooserScreen::Draw at vtable[%d] (start button)\n", i);
      } else if (sc_gbd && g_seedchooser_nextdir && g_seedchooser_onstart && vt[i] == sc_gbd) {
        g_orig_seedchooser_gbd = (seedchooser_gbd_fn)vt[i];
        vt[i] = (uintptr_t)&hook_seedchooser_gbd;
        g_seedchooser_gbd = &hook_seedchooser_gbd;
        debugPrintf("[input] hooked SeedChooserScreen::GameButtonDown at vtable[%d] (start focus)\n", i);
      }
    }
  }

  uintptr_t cs_ztv = so_try_find_addr_rx(&g_mod_game, "_ZTV15ChallengeScreen");
  uintptr_t cs_kd  = so_try_find_addr_rx(&g_mod_game, "_ZN15ChallengeScreen7KeyDownEN4Sexy7KeyCodeE");
  uintptr_t cs_upd = so_try_find_addr_rx(&g_mod_game, "_ZN15ChallengeScreen6UpdateEv");
  if (cs_ztv && cs_kd && cs_upd) {
    uintptr_t *vt = (uintptr_t *)(cs_ztv + 8);
    for (int i = 0; i < 137; i++) {
      if (vt[i] == cs_kd) {
        g_orig_challenge_keydown = (challenge_keydown_fn)vt[i];
        vt[i] = (uintptr_t)&hook_challenge_keydown;
        debugPrintf("[input] hooked ChallengeScreen::KeyDown at vtable[%d] (X/O + press anim)\n", i);
      } else if (vt[i] == cs_upd) {
        g_orig_challenge_update = (challenge_update_fn)vt[i];
        vt[i] = (uintptr_t)&hook_challenge_update;
        debugPrintf("[ui] hooked ChallengeScreen::Update at vtable[%d] (press anim)\n", i);
      }
    }
  }

  uintptr_t pd_rx = so_try_find_addr_rx(&g_mod_game, "_ZN5Plant3DieEv");
  if (pd_rx) {
    uint32_t *target_slot = NULL;
    if (pd_rx & 1u) {
      uint16_t *code = (uint16_t *)(pd_rx & ~1u);
      if (code[0] == 0xf8df && code[1] == 0xf000)
        target_slot = (uint32_t *)(code + 2);
      else if (code[0] == 0x46c0 && code[1] == 0xf8df && code[2] == 0xf000)
        target_slot = (uint32_t *)(code + 3);
    } else {
      uint32_t *code = (uint32_t *)pd_rx;
      if (code[0] == 0xe51ff004u)
        target_slot = &code[1];
    }
    if (target_slot) {
      g_orig_plant_die = (plant_die_fn)(uintptr_t)(*target_slot);
      *target_slot = (uint32_t)(uintptr_t)&hook_plant_die;
      debugPrintf("[ui] hooked Plant::Die (fix GameStats::PLANTS_KILLED)\n");
    }
  }
}

static void defer_game_constructors(void) {
  g_mod_game.init_on_dlopen = 1;
  debugPrintf("[boot] %s constructors deferred to dlopen\n", PVZ_LIB_GAME);
}

void pvz_run_constructors(void) {
  so_execute_init_array(&g_mod_native);
  debugPrintf("[boot] %s constructors done\n", PVZ_LIB_NATIVE);

  if (!with_mod()) {
    install_gamepad_hooks();
    defer_game_constructors();
    install_es11_purge_hook();
    return;
  }

  u64 t0 = armGetSystemTick();
  g_hook_phase = 1;
  so_execute_init_array(&g_mod_homura);
  install_imagelib_texcache_hook();
  patch_vita_ui_tweaks();
  install_gamepad_hooks();
  g_hook_phase = 0;
  u64 t1 = armGetSystemTick();
  dcr_stdio_flush_repeats();
  debugPrintf("[hook] %s constructors done in %llu ms: %u trampolines, %u bytes\n",
              PVZ_LIB_HOMURA, (unsigned long long)(armTicksToNs(t1 - t0) / 1000000ull),
              g_pool_allocs, (unsigned)g_pool_used);
  log_flush_ring();

  so_finalize(&g_mod_game);
  pool_seal();
  so_flush_caches(&g_mod_game);
  debugPrintf("[hook] sealed %s and trampolines as code\n", PVZ_LIB_GAME);
  log_flush_ring();
  defer_game_constructors();
  install_es11_purge_hook();
  apk_png_index_and_prefetch();
}
