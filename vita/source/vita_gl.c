/* vita/source/vita_gl.c -- EGL + OpenGL ES 1.x / 2.x backend over vitaGL (SOFTFP_ABI=1).
 * Implements gl_layer.h and all egl* entry points imported by libnative_code/libGameMain.
 */
#include <malloc.h>
#include <psp2/display.h>
#include <psp2/kernel/processmgr.h>
#include <psp2/kernel/sysmem.h>
#include <psp2/power.h>
#include <vitaGL.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>

#include "dcr_config.h"
#include "gl_layer.h"
#include "rt_window.h"
#include "util.h"

typedef void (*egl_proc_t)(void);

#define V_EGL_FALSE 0
#define V_EGL_TRUE  1
#define V_EGL_SUCCESS 0x3000
#define V_EGL_WIDTH  0x3057
#define V_EGL_HEIGHT 0x3056
#define V_EGL_VENDOR 0x3053
#define V_EGL_VERSION 0x3054

static int g_vgl_inited;
static uint32_t g_frames;
static int g_win_w = 960, g_win_h = 544;

void (*dcr_frame_hook)(void) = NULL;
void (*dcr_present_hook)(void) = NULL;

__attribute__((weak)) uintptr_t port_gl_wrap(const char *name, uintptr_t real) { (void)name; (void)real; return 0; }
__attribute__((weak)) void port_gl_before_swap(void) {}
__attribute__((weak)) void port_gl_after_swap(uint32_t frame) { (void)frame; }

uint32_t dcr_gl_frames(void) { return g_frames; }
int dcr_gl_selftest(void) { return 1; }
void dcr_gl_request_capture(void) {}
void dcr_gl_request_capture_named(const char *name) { (void)name; }
void dcr_gl_capture_now(void) {}
int rt_egl_start_glthread(void *display, void *context) { (void)display; (void)context; return 0; }

static void ensure_vgl(void) {
  if (g_vgl_inited)
    return;
  g_vgl_inited = 1;
  dcr_window_size(&g_win_w, &g_win_h);
  if (g_win_w <= 0 || g_win_h <= 0) {
    g_win_w = 960;
    g_win_h = 544;
  }
  /* Newlib heap (>200 MB) exceeds sceGxmMapMemory's limit; keep fallback strictly in GPU-mapped VGL_MEM_RAM. */
  vglUseExtraMem(GL_FALSE);
  vglInitExtended(0, g_win_w, g_win_h, 0x1000000, SCE_GXM_MULTISAMPLE_NONE);
  int fm = dcr_config()->fps_mode;
  vglWaitVblankStart(fm == DCR_FPS_60 ? GL_TRUE : GL_FALSE);
  debugPrintf("[gl] vitaGL initialized %dx%d (fps_mode=%s)\n", g_win_w, g_win_h,
              fm == DCR_FPS_30 ? "30" : (fm == DCR_FPS_60 ? "60" : "unlocked"));
}

/* ---- b_egl* shims (imports.c binds egl* to b_egl*, avoiding collision with vitaGL's egl.o) ---- */
EGLDisplay b_eglGetDisplay(NativeDisplayType display_id) {
  (void)display_id;
  return (EGLDisplay)1;
}
EGLBoolean b_eglInitialize(EGLDisplay dpy, EGLint *major, EGLint *minor) {
  (void)dpy;
  ensure_vgl();
  if (major) *major = 1;
  if (minor) *minor = 4;
  return V_EGL_TRUE;
}
EGLBoolean b_eglTerminate(EGLDisplay dpy) { (void)dpy; return V_EGL_TRUE; }
EGLint b_eglGetError(void) { return V_EGL_SUCCESS; }
const char *b_eglQueryString(EGLDisplay dpy, EGLint name) {
  (void)dpy;
  switch (name) {
    case V_EGL_VENDOR:  return "vitaGL";
    case V_EGL_VERSION: return "1.4 vitaGL";
    default:            return "";
  }
}
EGLBoolean b_eglGetConfigs(EGLDisplay dpy, EGLConfig *configs, EGLint config_size, EGLint *num_config) {
  (void)dpy;
  if (configs && config_size > 0) configs[0] = (EGLConfig)1;
  if (num_config) *num_config = 1;
  return V_EGL_TRUE;
}
EGLBoolean b_eglChooseConfig(EGLDisplay dpy, const EGLint *attrib_list, EGLConfig *configs,
                             EGLint config_size, EGLint *num_config) {
  (void)attrib_list;
  return b_eglGetConfigs(dpy, configs, config_size, num_config);
}
EGLBoolean b_eglGetConfigAttrib(EGLDisplay dpy, EGLConfig config, EGLint attribute, EGLint *value) {
  (void)dpy; (void)config;
  if (!value) return V_EGL_FALSE;
  switch (attribute) {
    case 0x3024: case 0x3023: case 0x3022: case 0x3021: *value = 8; break;
    case 0x3025: *value = 24; break;
    case 0x3026: *value = 8;  break;
    case 0x302E: *value = 1;  break;
    default:     *value = 0;  break;
  }
  return V_EGL_TRUE;
}
EGLSurface b_eglCreateWindowSurface(EGLDisplay dpy, EGLConfig config, void *win,
                                    const EGLint *attrib_list) {
  (void)dpy; (void)config; (void)win; (void)attrib_list;
  ensure_vgl();
  return (EGLSurface)1;
}
EGLSurface b_eglCreatePbufferSurface(EGLDisplay dpy, EGLConfig config, const EGLint *attrib_list) {
  (void)dpy; (void)config; (void)attrib_list;
  return (EGLSurface)2;
}
EGLBoolean b_eglDestroySurface(EGLDisplay dpy, EGLSurface surface) { (void)dpy; (void)surface; return V_EGL_TRUE; }
EGLContext b_eglCreateContext(EGLDisplay dpy, EGLConfig config, EGLContext share_context,
                              const EGLint *attrib_list) {
  (void)dpy; (void)config; (void)share_context; (void)attrib_list;
  ensure_vgl();
  return (EGLContext)1;
}
EGLBoolean b_eglDestroyContext(EGLDisplay dpy, EGLContext ctx) { (void)dpy; (void)ctx; return V_EGL_TRUE; }
EGLBoolean b_eglMakeCurrent(EGLDisplay dpy, EGLSurface draw, EGLSurface read, EGLContext ctx) {
  (void)dpy; (void)draw; (void)read; (void)ctx;
  return V_EGL_TRUE;
}
EGLContext b_eglGetCurrentContext(void) { return (EGLContext)1; }
EGLSurface b_eglGetCurrentSurface(EGLint readdraw) { (void)readdraw; return (EGLSurface)1; }
EGLDisplay b_eglGetCurrentDisplay(void) { return (EGLDisplay)1; }
EGLBoolean b_eglQueryContext(EGLDisplay dpy, EGLContext ctx, EGLint attribute, EGLint *value) {
  (void)dpy; (void)ctx; (void)attribute;
  if (value) *value = 1;
  return V_EGL_TRUE;
}
EGLBoolean b_eglQuerySurface(EGLDisplay dpy, EGLSurface surface, EGLint attribute, EGLint *value) {
  (void)dpy; (void)surface;
  if (!value) return V_EGL_FALSE;
  if (attribute == V_EGL_WIDTH)  { *value = g_win_w; return V_EGL_TRUE; }
  if (attribute == V_EGL_HEIGHT) { *value = g_win_h; return V_EGL_TRUE; }
  *value = 0;
  return V_EGL_TRUE;
}
EGLBoolean b_eglSwapInterval(EGLDisplay dpy, EGLint interval) {
  (void)dpy;
  int fm = dcr_config()->fps_mode;
  vglWaitVblankStart((fm == DCR_FPS_60 && interval > 0) ? GL_TRUE : GL_FALSE);
  return V_EGL_TRUE;
}
extern volatile int g_vita_ime_active;

/* Lightweight FPS-drop, frame-phase & GL bottleneck profiler (active when debug_log > 0;
 * deep GL/phase breakdown active in debug_log=2 / DCR_LOG_FPS). */
static uint32_t g_prof_frame_tex_cnt, g_prof_frame_tex_kb;
static uint64_t g_prof_frame_tex_us;
static uint32_t g_prof_win_tex_cnt, g_prof_win_tex_kb;
static uint64_t g_prof_win_tex_us;

/* Deep FPS-mode per-frame & 5s-window counters (zero overhead when debug_log != DCR_LOG_FPS) */
static uint32_t g_pf_draws, g_pf_verts, g_pf_binds, g_pf_tex_sw, g_pf_fbo;
static uint32_t g_pf_sync_cnt, g_pf_tdel_cnt, g_pf_img_cnt;
static uint64_t g_pf_sync_us, g_pf_tdel_us, g_pf_img_us;
static GLuint   g_pf_last_tex;

static uint64_t g_pw_draws, g_pw_verts, g_pw_binds, g_pw_tex_sw, g_pw_fbo;
static uint32_t g_pw_sync_cnt, g_pw_tdel_cnt, g_pw_img_cnt;
static uint64_t g_pw_sync_us, g_pw_tdel_us, g_pw_img_us;

void vita_fps_prof_add_img(uint64_t us) {
  g_pf_img_cnt++; g_pf_img_us += us;
  g_pw_img_cnt++; g_pw_img_us += us;
}

static void fps_prof_frame(uint64_t t_enter, uint64_t t_swap0, uint64_t t_swap1,
                           uint64_t t_preup1, uint64_t t_end) {
  static uint64_t s_prev_end_us, s_win_start_us, s_last_drop_log_us;
  static uint32_t s_win_frames, s_drops_55, s_drops_40, s_drops_25, s_worst_us;
  static uint64_t s_sum_game_us, s_sum_swap_us, s_sum_preup_us, s_sum_ui_us;
  static uint32_t s_max_game_us, s_max_swap_us, s_max_preup_us;
  int mode = dcr_config()->debug_log;

  uint32_t f_tex_cnt = g_prof_frame_tex_cnt, f_tex_kb = g_prof_frame_tex_kb;
  uint64_t f_tex_us  = g_prof_frame_tex_us;
  uint32_t f_draws = g_pf_draws, f_verts = g_pf_verts, f_binds = g_pf_binds;
  uint32_t f_tex_sw = g_pf_tex_sw, f_fbo = g_pf_fbo;
  uint32_t f_sync_cnt = g_pf_sync_cnt, f_tdel_cnt = g_pf_tdel_cnt, f_img_cnt = g_pf_img_cnt;
  uint64_t f_sync_us = g_pf_sync_us, f_tdel_us = g_pf_tdel_us, f_img_us = g_pf_img_us;

  g_prof_frame_tex_cnt = 0; g_prof_frame_tex_kb = 0; g_prof_frame_tex_us = 0;
  g_pf_draws = 0; g_pf_verts = 0; g_pf_binds = 0; g_pf_tex_sw = 0; g_pf_fbo = 0;
  g_pf_sync_cnt = 0; g_pf_sync_us = 0; g_pf_tdel_cnt = 0; g_pf_tdel_us = 0;
  g_pf_img_cnt = 0; g_pf_img_us = 0;

  if (!s_prev_end_us) {
    s_prev_end_us = t_end;
    s_win_start_us = t_end;
    return;
  }
  uint64_t dt       = t_end > s_prev_end_us ? (t_end - s_prev_end_us) : 0;
  uint64_t game_us  = t_enter > s_prev_end_us ? (t_enter - s_prev_end_us) : 0;
  uint64_t swap_us  = t_swap1 > t_swap0 ? (t_swap1 - t_swap0) : 0;
  uint64_t preup_us = t_preup1 > t_swap1 ? (t_preup1 - t_swap1) : 0;
  uint64_t ui_us    = t_end > t_preup1 ? (t_end - t_preup1) : 0;
  s_prev_end_us = t_end;

  /* Ignore >1 s gaps (sleep/resume or initial boot) */
  if (dt <= 1000000ull) {
    s_win_frames++;
    if (dt > s_worst_us) s_worst_us = (uint32_t)dt;
    if (dt > 18200ull) s_drops_55++; /* < 55 fps */
    if (dt > 25000ull) s_drops_40++; /* < 40 fps */
    if (dt > 40000ull) s_drops_25++; /* < 25 fps */
    s_sum_game_us  += game_us;
    s_sum_swap_us  += swap_us;
    s_sum_preup_us += preup_us;
    s_sum_ui_us    += ui_us;
    if (game_us  > s_max_game_us)  s_max_game_us  = (uint32_t)game_us;
    if (swap_us  > s_max_swap_us)  s_max_swap_us  = (uint32_t)swap_us;
    if (preup_us > s_max_preup_us) s_max_preup_us = (uint32_t)preup_us;

    /* Log individual hitches: >= 25 ms (< 40 fps, or >= 40 ms in 30fps mode) in fps mode,
     * >= 75 ms in full mode; skipped in basic. */
    uint64_t drop_us = (mode == DCR_LOG_FPS)
                           ? (dcr_config()->fps_mode == DCR_FPS_30 ? 40000ull : 25000ull)
                           : 75000ull;
    uint64_t throttle_us = (mode == DCR_LOG_FPS) ? 150000ull : 250000ull;
    if (mode != DCR_LOG_BASIC && dt >= drop_us && t_end - s_last_drop_log_us >= throttle_us) {
      s_last_drop_log_us = t_end;
      if (mode == DCR_LOG_FPS) {
        debugPrintf("[fps-drop] f=%u dt=%u.%ums(%.1ffps) | game=%u.%u swap=%u.%u preup=%u.%u ui=%u.%u | draw=%u(%uv) bind=%u(%usw) fbo=%u sync=%u(%u.%ums) | tex=%u(%uKB,%u.%ums) tdel=%u(%u.%ums) img=%u(%u.%ums)\n",
                    g_frames, (unsigned)(dt / 1000u), (unsigned)((dt % 1000u) / 100u),
                    1e6 / (double)dt,
                    (unsigned)(game_us / 1000u), (unsigned)((game_us % 1000u) / 100u),
                    (unsigned)(swap_us / 1000u), (unsigned)((swap_us % 1000u) / 100u),
                    (unsigned)(preup_us / 1000u), (unsigned)((preup_us % 1000u) / 100u),
                    (unsigned)(ui_us / 1000u), (unsigned)((ui_us % 1000u) / 100u),
                    f_draws, f_verts, f_binds, f_tex_sw, f_fbo,
                    f_sync_cnt, (unsigned)(f_sync_us / 1000u), (unsigned)((f_sync_us % 1000u) / 100u),
                    f_tex_cnt, f_tex_kb, (unsigned)(f_tex_us / 1000u), (unsigned)((f_tex_us % 1000u) / 100u),
                    f_tdel_cnt, (unsigned)(f_tdel_us / 1000u), (unsigned)((f_tdel_us % 1000u) / 100u),
                    f_img_cnt, (unsigned)(f_img_us / 1000u), (unsigned)((f_img_us % 1000u) / 100u));
      } else {
        debugPrintf("[fps-drop] frame=%u dt=%u.%u ms (%.1f fps) tex=%u (%u.%u ms)\n",
                    g_frames, (unsigned)(dt / 1000u), (unsigned)((dt % 1000u) / 100u),
                    1e6 / (double)dt, f_tex_cnt,
                    (unsigned)(f_tex_us / 1000u), (unsigned)((f_tex_us % 1000u) / 100u));
      }
    }
  }

  uint64_t win_dt = t_end - s_win_start_us;
  if (win_dt >= 5000000ull && s_win_frames > 0) {
    double avg = (double)s_win_frames * 1e6 / (double)win_dt;
    double min_fps = s_worst_us ? 1e6 / (double)s_worst_us : avg;
    struct mallinfo mi = mallinfo();
    if (mode == DCR_LOG_FPS) {
      uint32_t nf = s_win_frames;
      uint32_t avg_game  = (uint32_t)(s_sum_game_us  / nf);
      uint32_t avg_swap  = (uint32_t)(s_sum_swap_us  / nf);
      uint32_t avg_preup = (uint32_t)(s_sum_preup_us / nf);
      uint32_t avg_ui    = (uint32_t)(s_sum_ui_us    / nf);
      SceKernelFreeMemorySizeInfo fmem;
      memset(&fmem, 0, sizeof fmem);
      fmem.size = sizeof fmem;
      sceKernelGetFreeMemorySize(&fmem);
      size_t vram_free = vglMemFree(VGL_MEM_VRAM) >> 20;
      size_t vram_tot  = vglMemTotal(VGL_MEM_VRAM) >> 20;
      debugPrintf("[fps] 5s avg=%.1f min=%.1f (worst=%u.%ums) <55=%u <40=%u <25=%u | avg ms: game=%u.%u swap=%u.%u preup=%u.%u ui=%u.%u (max: game=%u.%u swap=%u.%u preup=%u.%u)\n",
                  avg, min_fps, s_worst_us / 1000u, (s_worst_us % 1000u) / 100u,
                  s_drops_55, s_drops_40, s_drops_25,
                  avg_game / 1000u, (avg_game % 1000u) / 100u,
                  avg_swap / 1000u, (avg_swap % 1000u) / 100u,
                  avg_preup / 1000u, (avg_preup % 1000u) / 100u,
                  avg_ui / 1000u, (avg_ui % 1000u) / 100u,
                  s_max_game_us / 1000u, (s_max_game_us % 1000u) / 100u,
                  s_max_swap_us / 1000u, (s_max_swap_us % 1000u) / 100u,
                  s_max_preup_us / 1000u, (s_max_preup_us % 1000u) / 100u);
      debugPrintf("[fps-gl] 5s avg/f: draw=%u(%uv) bind=%u(%usw) fbo=%u | tot: tex=%u(%uKB,%ums) tdel=%u(%ums) sync=%u(%ums) img=%u(%ums) | heap=%u/%uMB vram=%u/%uMB ram=%uMB clk=%d/%d\n",
                  (unsigned)(g_pw_draws / nf), (unsigned)(g_pw_verts / nf),
                  (unsigned)(g_pw_binds / nf), (unsigned)(g_pw_tex_sw / nf),
                  (unsigned)(g_pw_fbo / nf),
                  g_prof_win_tex_cnt, g_prof_win_tex_kb, (unsigned)(g_prof_win_tex_us / 1000ull),
                  g_pw_tdel_cnt, (unsigned)(g_pw_tdel_us / 1000ull),
                  g_pw_sync_cnt, (unsigned)(g_pw_sync_us / 1000ull),
                  g_pw_img_cnt, (unsigned)(g_pw_img_us / 1000ull),
                  (unsigned)(mi.uordblks >> 20), (unsigned)(mi.arena >> 20),
                  (unsigned)vram_free, (unsigned)vram_tot,
                  (unsigned)(fmem.size_user >> 20),
                  scePowerGetArmClockFrequency(), scePowerGetGpuClockFrequency());
    } else {
      debugPrintf("[fps] 5s avg=%.1f min=%.1f (worst=%u.%u ms) drops<40=%u drops<25=%u tex=%u (%u ms) | heap=%u/%u MB\n",
                  avg, min_fps, s_worst_us / 1000u, (s_worst_us % 1000u) / 100u,
                  s_drops_40, s_drops_25, g_prof_win_tex_cnt, (unsigned)(g_prof_win_tex_us / 1000ull),
                  (unsigned)(mi.uordblks >> 20), (unsigned)(mi.arena >> 20));
    }
    s_win_start_us = t_end;
    s_win_frames = 0;
    s_drops_55 = 0;
    s_drops_40 = 0;
    s_drops_25 = 0;
    s_worst_us = 0;
    s_sum_game_us = 0; s_sum_swap_us = 0; s_sum_preup_us = 0; s_sum_ui_us = 0;
    s_max_game_us = 0; s_max_swap_us = 0; s_max_preup_us = 0;
    g_prof_win_tex_cnt = 0; g_prof_win_tex_kb = 0; g_prof_win_tex_us = 0;
    g_pw_draws = 0; g_pw_verts = 0; g_pw_binds = 0; g_pw_tex_sw = 0; g_pw_fbo = 0;
    g_pw_sync_cnt = 0; g_pw_sync_us = 0; g_pw_tdel_cnt = 0; g_pw_tdel_us = 0;
    g_pw_img_cnt = 0; g_pw_img_us = 0;
  }
}

EGLBoolean b_eglSwapBuffers(EGLDisplay dpy, EGLSurface surface) {
  (void)dpy; (void)surface;
  int log_mode = dcr_config()->debug_log;
  uint64_t t_enter = log_mode ? (uint64_t)sceKernelGetProcessTimeWide() : 0;
  if (dcr_present_hook)
    dcr_present_hook();
  port_gl_before_swap();
  uint64_t t_swap0 = log_mode ? (uint64_t)sceKernelGetProcessTimeWide() : 0;
  if (dcr_config()->fps_mode == DCR_FPS_30)
    sceDisplayWaitVblankStartMulti(2);
  vglSwapBuffers(g_vita_ime_active ? GL_TRUE : GL_FALSE);
  g_frames++;
  uint64_t t_swap1 = log_mode ? (uint64_t)sceKernelGetProcessTimeWide() : 0;
  port_gl_after_swap(g_frames);
  uint64_t t_preup1 = log_mode ? (uint64_t)sceKernelGetProcessTimeWide() : 0;
  if (dcr_frame_hook)
    dcr_frame_hook();
  if (log_mode)
    fps_prof_frame(t_enter, t_swap0, t_swap1, t_preup1, (uint64_t)sceKernelGetProcessTimeWide());
  return V_EGL_TRUE;
}
EGLBoolean b_eglBindAPI(EGLenum api) { (void)api; return V_EGL_TRUE; }
egl_proc_t b_eglGetProcAddress(const char *procname) {
  return (egl_proc_t)dcr_gl_lookup(procname);
}

/* ---- GLES1 compatibility shims ---- */
static void shim_glDrawTexiOES(GLint x, GLint y, GLint z, GLint w, GLint h) {
  (void)x; (void)y; (void)z; (void)w; (void)h;
}
static void shim_glDrawTexfOES(GLfloat x, GLfloat y, GLfloat z, GLfloat w, GLfloat h) {
  (void)x; (void)y; (void)z; (void)w; (void)h;
}
static void shim_glClipPlanef(GLenum p, const GLfloat *eq) { (void)p; (void)eq; }
static void shim_glShadeModel(GLenum m) { (void)m; }
static void shim_glHint(GLenum t, GLenum m) { (void)t; (void)m; }
static void shim_glPixelStorei(GLenum p, GLint v) { (void)p; (void)v; }
static void shim_glCompressedTexSubImage2D(GLenum t, GLint l, GLint x, GLint y, GLsizei w,
                                           GLsizei h, GLenum f, GLsizei sz, const void *d) {
  (void)t; (void)l; (void)x; (void)y; (void)w; (void)h; (void)f; (void)sz; (void)d;
}
static GLboolean shim_glIsBuffer(GLuint b) { return b != 0; }
static GLboolean shim_glIsShader(GLuint s) { return s != 0; }
static void shim_glTexParameterfv(GLenum t, GLenum p, const GLfloat *v) {
  if (v) glTexParameterf(t, p, v[0]);
}
static void shim_glDetachShader(GLuint prog, GLuint sh) { (void)prog; (void)sh; }

/* When set by vita_pvz_loader.c around ES11 texture upload, keep full 32-bit
 * RGBA8888/RGB888 without 16-bit quantization or 2x2 downscale (e.g. loading
 * screen and main menu backgrounds to avoid sky gradient banding). */
int g_vita_tex_keep_32bit = 0;

/* Reduce VRAM usage on PS Vita (960x544):
 * - Textures >= 512x512 px: 2x2 box-filter downscale + 16-bit.
 * - Medium textures (>= 64x64): RGBA8888 -> RGBA4444, RGB888 -> RGB565 (2x less VRAM).
 * OpenGL uses normalized [0..1] UVs and libGameMain does not use glTexSubImage2D,
 * so logical sprite/atlas/font coordinates remain 100% intact. */
static void shim_glTexImage2D(GLenum target, GLint level, GLint internalformat,
                              GLsizei width, GLsizei height, GLint border,
                              GLenum format, GLenum type, const void *data) {
  uint64_t prof_t0 = dcr_config()->debug_log ? (uint64_t)sceKernelGetProcessTimeWide() : 0;
  if (g_vita_tex_keep_32bit && data && level == 0 && type == GL_UNSIGNED_BYTE &&
      width >= 4 && height >= 4 && (size_t)width * (size_t)height > 250000u &&
      (format == GL_RGBA || format == GL_RGB)) {
    /* Downscale large (>500x500 px) 32-bit textures to 0.75x (1280x720 -> 960x540 Vita native)
     * in 32-bit RGBA/RGB so gradients stay banding-free while saving ~44% VRAM. */
    GLsizei nw = (width * 3) >> 2;
    GLsizei nh = (height * 3) >> 2;
    size_t bpp = (format == GL_RGBA) ? 4u : 3u;
    uint8_t *tmp = malloc((size_t)nw * (size_t)nh * bpp);
    if (tmp) {
      const uint8_t *src = (const uint8_t *)data;
      size_t sstride = (size_t)width * bpp;
      uint32_t step_x = ((uint32_t)(width - 1) << 16) / (uint32_t)(nw - 1);
      uint32_t step_y = ((uint32_t)(height - 1) << 16) / (uint32_t)(nh - 1);
      for (GLsizei y = 0; y < nh; y++) {
        uint32_t sy = (uint32_t)y * step_y;
        GLsizei y0 = (GLsizei)(sy >> 16);
        GLsizei y1 = (y0 + 1 < height) ? (y0 + 1) : y0;
        uint32_t fy = (sy >> 8) & 0xffu, ify = 256u - fy;
        const uint8_t *r0 = src + (size_t)y0 * sstride;
        const uint8_t *r1 = src + (size_t)y1 * sstride;
        uint8_t *dst = tmp + (size_t)y * (size_t)nw * bpp;
        for (GLsizei x = 0; x < nw; x++) {
          uint32_t sx = (uint32_t)x * step_x;
          GLsizei x0 = (GLsizei)(sx >> 16);
          GLsizei x1 = (x0 + 1 < width) ? (x0 + 1) : x0;
          uint32_t fx = (sx >> 8) & 0xffu, ifx = 256u - fx;
          uint32_t w00 = ifx * ify, w10 = fx * ify, w01 = ifx * fy, w11 = fx * fy;
          const uint8_t *p00 = r0 + (size_t)x0 * bpp;
          const uint8_t *p10 = r0 + (size_t)x1 * bpp;
          const uint8_t *p01 = r1 + (size_t)x0 * bpp;
          const uint8_t *p11 = r1 + (size_t)x1 * bpp;
          uint8_t *d = dst + (size_t)x * bpp;
          for (size_t c = 0; c < bpp; c++)
            d[c] = (uint8_t)((p00[c] * w00 + p10[c] * w10 + p01[c] * w01 + p11[c] * w11 + 32768u) >> 16);
        }
      }
      glTexImage2D(target, level, internalformat, nw, nh, border, format, type, tmp);
      free(tmp);
      if (prof_t0) {
        uint64_t dt = (uint64_t)sceKernelGetProcessTimeWide() - prof_t0;
        uint32_t kb = (uint32_t)(((size_t)nw * (size_t)nh * bpp + 1023u) >> 10);
        g_prof_frame_tex_cnt++; g_prof_frame_tex_kb += kb; g_prof_frame_tex_us += dt;
        g_prof_win_tex_cnt++;   g_prof_win_tex_kb += kb;   g_prof_win_tex_us += dt;
      }
      return;
    }
  } else if (!g_vita_tex_keep_32bit && data && level == 0 && type == GL_UNSIGNED_BYTE &&
      width > 0 && height > 0 && (format == GL_RGBA || format == GL_RGB)) {
    /* Only 2x2 downscale very large textures (>= 512x512 pixels, >= 1 MB) in VRAM
     * so 100%-resolution repacked fonts (<= 512px) and UI stay razor-sharp. */
    if ((size_t)width * (size_t)height >= 262144u && width >= 4 && height >= 4) {
      GLsizei nw = width >> 1;
      GLsizei nh = height >> 1;
      uint16_t *tmp = malloc((size_t)nw * (size_t)nh * 2);
      if (tmp) {
        const uint8_t *src = (const uint8_t *)data;
        if (format == GL_RGBA) {
          size_t stride = (size_t)width * 4;
          for (GLsizei y = 0; y < nh; y++) {
            const uint8_t *r0 = src + (size_t)(y * 2) * stride;
            const uint8_t *r1 = r0 + stride;
            uint16_t *dst = tmp + (size_t)y * (size_t)nw;
            for (GLsizei x = 0; x < nw; x++) {
              size_t o = (size_t)x * 8;
              uint16_t r = (uint16_t)((r0[o + 0] + r0[o + 4] + r1[o + 0] + r1[o + 4]) >> 6);
              uint16_t g = (uint16_t)((r0[o + 1] + r0[o + 5] + r1[o + 1] + r1[o + 5]) >> 6);
              uint16_t b = (uint16_t)((r0[o + 2] + r0[o + 6] + r1[o + 2] + r1[o + 6]) >> 6);
              uint16_t a = (uint16_t)((r0[o + 3] + r0[o + 7] + r1[o + 3] + r1[o + 7]) >> 6);
              dst[x] = (uint16_t)((r << 12) | (g << 8) | (b << 4) | a);
            }
          }
          glTexImage2D(target, level, GL_RGBA, nw, nh, border,
                       GL_RGBA, GL_UNSIGNED_SHORT_4_4_4_4, tmp);
        } else {
          size_t stride = (size_t)width * 3;
          for (GLsizei y = 0; y < nh; y++) {
            const uint8_t *r0 = src + (size_t)(y * 2) * stride;
            const uint8_t *r1 = r0 + stride;
            uint16_t *dst = tmp + (size_t)y * (size_t)nw;
            for (GLsizei x = 0; x < nw; x++) {
              size_t o = (size_t)x * 6;
              uint16_t r = (uint16_t)((r0[o + 0] + r0[o + 3] + r1[o + 0] + r1[o + 3]) >> 5);
              uint16_t g = (uint16_t)((r0[o + 1] + r0[o + 4] + r1[o + 1] + r1[o + 4]) >> 4);
              uint16_t b = (uint16_t)((r0[o + 2] + r0[o + 5] + r1[o + 2] + r1[o + 5]) >> 5);
              dst[x] = (uint16_t)((r << 11) | (g << 5) | b);
            }
          }
          glTexImage2D(target, level, GL_RGB, nw, nh, border,
                       GL_RGB, GL_UNSIGNED_SHORT_5_6_5, tmp);
        }
        free(tmp);
        if (prof_t0) {
          uint64_t dt = (uint64_t)sceKernelGetProcessTimeWide() - prof_t0;
          uint32_t kb = (uint32_t)(((size_t)nw * (size_t)nh * 2u + 1023u) >> 10);
          g_prof_frame_tex_cnt++; g_prof_frame_tex_kb += kb; g_prof_frame_tex_us += dt;
          g_prof_win_tex_cnt++;   g_prof_win_tex_kb += kb;   g_prof_win_tex_us += dt;
        }
        return;
      }
    } else if ((size_t)width * (size_t)height >= 4096) {
      size_t npix = (size_t)width * (size_t)height;
      uint16_t *tmp = malloc(npix * 2);
      if (tmp) {
        const uint8_t *src = (const uint8_t *)data;
        if (format == GL_RGBA) {
          for (size_t i = 0; i < npix; i++) {
            uint16_t r = src[i * 4 + 0] >> 4;
            uint16_t g = src[i * 4 + 1] >> 4;
            uint16_t b = src[i * 4 + 2] >> 4;
            uint16_t a = src[i * 4 + 3] >> 4;
            tmp[i] = (uint16_t)((r << 12) | (g << 8) | (b << 4) | a);
          }
          glTexImage2D(target, level, GL_RGBA, width, height, border,
                       GL_RGBA, GL_UNSIGNED_SHORT_4_4_4_4, tmp);
        } else {
          for (size_t i = 0; i < npix; i++) {
            uint16_t r = src[i * 3 + 0] >> 3;
            uint16_t g = src[i * 3 + 1] >> 2;
            uint16_t b = src[i * 3 + 2] >> 3;
            tmp[i] = (uint16_t)((r << 11) | (g << 5) | b);
          }
          glTexImage2D(target, level, GL_RGB, width, height, border,
                       GL_RGB, GL_UNSIGNED_SHORT_5_6_5, tmp);
        }
        free(tmp);
        if (prof_t0) {
          uint64_t dt = (uint64_t)sceKernelGetProcessTimeWide() - prof_t0;
          uint32_t kb = (uint32_t)((npix * 2u + 1023u) >> 10);
          g_prof_frame_tex_cnt++; g_prof_frame_tex_kb += kb; g_prof_frame_tex_us += dt;
          g_prof_win_tex_cnt++;   g_prof_win_tex_kb += kb;   g_prof_win_tex_us += dt;
        }
        return;
      }
    }
  }
  glTexImage2D(target, level, internalformat, width, height, border, format, type, data);
  if (prof_t0) {
    uint64_t dt = (uint64_t)sceKernelGetProcessTimeWide() - prof_t0;
    size_t bpp = (type == GL_UNSIGNED_BYTE) ? (format == GL_RGB ? 3u : format == GL_RGBA ? 4u : 2u) : 2u;
    uint32_t kb = (width > 0 && height > 0) ? (uint32_t)(((size_t)width * (size_t)height * bpp + 1023u) >> 10) : 0u;
    g_prof_frame_tex_cnt++; g_prof_frame_tex_kb += kb; g_prof_frame_tex_us += dt;
    g_prof_win_tex_cnt++;   g_prof_win_tex_kb += kb;   g_prof_win_tex_us += dt;
  }
}

/* ---- Safe client vertex-array chunking (works around vitaGL's 32 KB bypass) ----
 * In libvitaGL.a (_glDrawArrays_*IMPL / _glDrawElements_*IMPL), client-side vertex
 * streams (VBO == 0) with count*stride > 32768 bypass vgl_reserve_data_pool and pass
 * the raw CPU pointer directly to sceGxmSetVertexStream. libGameMain.so uses zero VBOs
 * and allocates large vertex buffers in pvz_phy_heap/Newlib heap (not SGX-mapped),
 * causing an SGX543 BIF page fault (GPU crash) on large text/quad batches (e.g. Almanac).
 * Splitting oversized draws keeps every stream <= 32000 B so vitaGL always copies into
 * GPU-mapped circular_data_pool. */
#define VGL_CLIENT_CHUNK_BYTES 32000u
#define VGL_MAX_TEX_UNITS      4
#define VGL_MAX_ATTRIBS        16
#define VGL_DEIDX_BATCH        240 /* divisible by 2, 3, 4; batch-2=238 is even (strip winding) */
#define VGL_DEIDX_STREAMS      (3 + VGL_MAX_TEX_UNITS) /* 0:pos 1:col 2:norm 3..6:tc[0..3] */

typedef struct {
  uint8_t     enabled;
  GLint       size;
  GLenum      type;
  GLsizei     stride;
  const void *ptr;
  GLuint      vbo;
} ClientStream;

static GLuint       g_array_buf, g_elem_buf, g_cur_prog;
static int          g_client_tex_unit;
static ClientStream g_cs[VGL_DEIDX_STREAMS];
static ClientStream g_cs_attr[VGL_MAX_ATTRIBS];
static uint8_t      g_deidx_buf[VGL_DEIDX_STREAMS][VGL_DEIDX_BATCH * 16];

static uint32_t gl_type_size(GLenum type) {
  if (type == GL_BYTE || type == GL_UNSIGNED_BYTE)   return 1u;
  if (type == GL_SHORT || type == GL_UNSIGNED_SHORT) return 2u;
  return 4u;
}
static uint32_t stream_elem_bytes(const ClientStream *s) {
  uint32_t sz = (s->size > 0 && s->size <= 4) ? (uint32_t)s->size : 4u;
  return sz * gl_type_size(s->type);
}
static uint32_t stream_stride_bytes(const ClientStream *s) {
  return s->stride > 0 ? (uint32_t)s->stride : stream_elem_bytes(s);
}
static void set_stream(ClientStream *s, GLint size, GLenum type, GLsizei stride, const void *ptr) {
  s->size = size; s->type = type; s->stride = stride; s->ptr = ptr; s->vbo = g_array_buf;
}

static void shim_glBindBuffer(GLenum target, GLuint buffer) {
  if (target == GL_ARRAY_BUFFER) g_array_buf = buffer;
  else if (target == GL_ELEMENT_ARRAY_BUFFER) g_elem_buf = buffer;
  glBindBuffer(target, buffer);
}
static void shim_glUseProgram(GLuint program) { g_cur_prog = program; glUseProgram(program); }
static void shim_glClientActiveTexture(GLenum texture) {
  if (texture >= GL_TEXTURE0 && texture < (GLenum)(GL_TEXTURE0 + VGL_MAX_TEX_UNITS))
    g_client_tex_unit = (int)(texture - GL_TEXTURE0);
  glClientActiveTexture(texture);
}
static void set_client_state(GLenum array, uint8_t on) {
  if (array == GL_VERTEX_ARRAY)             g_cs[0].enabled = on;
  else if (array == GL_COLOR_ARRAY)         g_cs[1].enabled = on;
  else if (array == GL_NORMAL_ARRAY)        g_cs[2].enabled = on;
  else if (array == GL_TEXTURE_COORD_ARRAY) g_cs[3 + g_client_tex_unit].enabled = on;
}
static void shim_glEnableClientState(GLenum array)  { set_client_state(array, 1); glEnableClientState(array); }
static void shim_glDisableClientState(GLenum array) { set_client_state(array, 0); glDisableClientState(array); }
static void shim_glVertexPointer(GLint size, GLenum type, GLsizei stride, const void *ptr) {
  set_stream(&g_cs[0], size, type, stride, ptr); glVertexPointer(size, type, stride, ptr);
}
static void shim_glColorPointer(GLint size, GLenum type, GLsizei stride, const void *ptr) {
  set_stream(&g_cs[1], size, type, stride, ptr); glColorPointer(size, type, stride, ptr);
}
static void shim_glNormalPointer(GLenum type, GLsizei stride, const void *ptr) {
  set_stream(&g_cs[2], 3, type, stride, ptr); glNormalPointer(type, stride, ptr);
}
static void shim_glTexCoordPointer(GLint size, GLenum type, GLsizei stride, const void *ptr) {
  set_stream(&g_cs[3 + g_client_tex_unit], size, type, stride, ptr);
  glTexCoordPointer(size, type, stride, ptr);
}
static void shim_glEnableVertexAttribArray(GLuint idx) {
  if (idx < VGL_MAX_ATTRIBS) g_cs_attr[idx].enabled = 1;
  glEnableVertexAttribArray(idx);
}
static void shim_glDisableVertexAttribArray(GLuint idx) {
  if (idx < VGL_MAX_ATTRIBS) g_cs_attr[idx].enabled = 0;
  glDisableVertexAttribArray(idx);
}
static void shim_glVertexAttribPointer(GLuint idx, GLint size, GLenum type,
                                       GLboolean normalized, GLsizei stride, const void *ptr) {
  if (idx < VGL_MAX_ATTRIBS) set_stream(&g_cs_attr[idx], size, type, stride, ptr);
  glVertexAttribPointer(idx, size, type, normalized, stride, ptr);
}

static uint32_t safe_max_verts(int *has_client) {
  const ClientStream *arr = (g_cur_prog == 0) ? g_cs : g_cs_attr;
  int n = (g_cur_prog == 0) ? VGL_DEIDX_STREAMS : VGL_MAX_ATTRIBS;
  uint32_t max_stride = 0;
  int any = 0;
  for (int i = 0; i < n; i++) {
    if (arr[i].enabled && arr[i].vbo == 0 && arr[i].ptr) {
      any = 1;
      uint32_t st = stream_stride_bytes(&arr[i]);
      if (st > max_stride) max_stride = st;
    }
  }
  *has_client = any;
  if (!any) return UINT32_MAX;
  if (max_stride < 16u) max_stride = 16u;
  return VGL_CLIENT_CHUNK_BYTES / max_stride;
}

static int mode_chunk_params(GLenum mode, uint32_t max_v,
                             GLsizei *chunk, GLsizei *step, GLsizei *min_n, GLsizei *align) {
  switch (mode) {
    case GL_TRIANGLES:
      *chunk = (GLsizei)((max_v / 3u) * 3u); *step = *chunk; *min_n = 3; *align = 3;
      return *chunk >= 3;
    case GL_TRIANGLE_STRIP:
      *step = (max_v >= 4u) ? (GLsizei)((max_v - 2u) & ~1u) : 0; *chunk = *step + 2; *min_n = 3; *align = 1;
      return *step >= 2;
    case GL_LINES:
      *chunk = (GLsizei)(max_v & ~1u); *step = *chunk; *min_n = 2; *align = 2;
      return *chunk >= 2;
    case GL_LINE_STRIP:
    case GL_LINE_LOOP:
      *step = (max_v >= 2u) ? (GLsizei)(max_v - 1u) : 0; *chunk = *step + 1; *min_n = 2; *align = 1;
      return *step >= 1;
    case GL_POINTS:
      *chunk = (GLsizei)max_v; *step = *chunk; *min_n = 1; *align = 1;
      return *chunk >= 1;
    case 0x0007: /* GL_QUADS */
      *chunk = (GLsizei)(max_v & ~3u); *step = *chunk; *min_n = 4; *align = 4;
      return *chunk >= 4;
    default:
      return 0;
  }
}

static inline uint32_t read_elem_idx(const void *indices, GLenum type, GLint first, GLsizei i) {
  if (!indices) return (uint32_t)(first + i);
  if (type == GL_UNSIGNED_BYTE)  return ((const uint8_t *)indices)[i];
  if (type == GL_UNSIGNED_SHORT) return ((const uint16_t *)indices)[i];
  return ((const uint32_t *)indices)[i];
}

static void apply_ffp_streams(uint8_t active_mask, int use_scratch) {
  int saved_unit = g_client_tex_unit, touched_tc = 0;
  for (int k = 0; k < VGL_DEIDX_STREAMS; k++) {
    if (!(active_mask & (1u << k))) continue;
    const ClientStream *s = &g_cs[k];
    GLsizei stride = use_scratch ? 0 : s->stride;
    const void *ptr = use_scratch ? (const void *)g_deidx_buf[k] : s->ptr;
    if (k == 0)      glVertexPointer(s->size, s->type, stride, ptr);
    else if (k == 1) glColorPointer(s->size, s->type, stride, ptr);
    else if (k == 2) glNormalPointer(s->type, stride, ptr);
    else {
      glClientActiveTexture((GLenum)(GL_TEXTURE0 + (k - 3)));
      glTexCoordPointer(s->size, s->type, stride, ptr);
      touched_tc = 1;
    }
  }
  if (touched_tc) glClientActiveTexture((GLenum)(GL_TEXTURE0 + saved_unit));
}

static void emit_deidx_batch(GLenum mode, uint8_t active_mask, const uint32_t *idx_buf, GLsizei n) {
  for (int k = 0; k < VGL_DEIDX_STREAMS; k++) {
    if (!(active_mask & (1u << k))) continue;
    const ClientStream *s = &g_cs[k];
    const uint8_t *src = (const uint8_t *)s->ptr;
    uint8_t *dst = g_deidx_buf[k];
    uint32_t st = stream_stride_bytes(s), esz = stream_elem_bytes(s);
    if (esz > 16u) esz = 16u;
    for (GLsizei i = 0; i < n; i++)
      memcpy(dst + (size_t)i * esz, src + (size_t)idx_buf[i] * st, esz);
  }
  glDrawArrays(mode, 0, n);
}

static void draw_deindexed_ffp(GLenum mode, GLint first, GLsizei count,
                               GLenum idx_type, const void *indices) {
  if (g_cur_prog != 0) {
    /* shortcut: ES2 oversized indexed/fan client draw skipped; upgrade if a shader renderer is added */
    debugPrintf("[gl] WARNING: skipped oversized ES2 client draw (mode=0x%x count=%d)\n", mode, count);
    return;
  }
  uint8_t active_mask = 0;
  for (int k = 0; k < VGL_DEIDX_STREAMS; k++)
    if (g_cs[k].enabled && g_cs[k].vbo == 0 && g_cs[k].ptr) active_mask |= (uint8_t)(1u << k);
  if (!active_mask) return;

  GLuint saved_vbo = g_array_buf;
  if (saved_vbo) glBindBuffer(GL_ARRAY_BUFFER, 0);
  apply_ffp_streams(active_mask, 1);

  uint32_t idx_buf[VGL_DEIDX_BATCH];
  GLsizei chunk, step, min_n, align;
  if (mode == GL_TRIANGLE_FAN) {
    if (count >= 3) {
      uint32_t v0 = read_elem_idx(indices, idx_type, first, 0);
      for (GLsizei off = 1; off + 1 < count; off += VGL_DEIDX_BATCH - 2) {
        GLsizei rem = count - off;
        GLsizei m = (rem > VGL_DEIDX_BATCH - 1) ? (VGL_DEIDX_BATCH - 1) : rem;
        idx_buf[0] = v0;
        for (GLsizei i = 0; i < m; i++) idx_buf[1 + i] = read_elem_idx(indices, idx_type, first, off + i);
        emit_deidx_batch(GL_TRIANGLE_FAN, active_mask, idx_buf, 1 + m);
      }
    }
  } else if (mode_chunk_params(mode, VGL_DEIDX_BATCH, &chunk, &step, &min_n, &align)) {
    GLenum draw_mode = (mode == GL_LINE_LOOP) ? GL_LINE_STRIP : mode;
    for (GLsizei off = 0; off + min_n - 1 < count; off += step) {
      GLsizei rem = count - off;
      GLsizei n = (rem > chunk) ? chunk : (rem - (rem % align));
      if (n < min_n) break;
      for (GLsizei i = 0; i < n; i++) idx_buf[i] = read_elem_idx(indices, idx_type, first, off + i);
      emit_deidx_batch(draw_mode, active_mask, idx_buf, n);
    }
    if (mode == GL_LINE_LOOP && count >= 2) {
      idx_buf[0] = read_elem_idx(indices, idx_type, first, count - 1);
      idx_buf[1] = read_elem_idx(indices, idx_type, first, 0);
      emit_deidx_batch(GL_LINES, active_mask, idx_buf, 2);
    }
  } else {
    debugPrintf("[gl] WARNING: unsupported mode=0x%x for deindexed split (count=%d)\n", mode, count);
  }

  apply_ffp_streams(active_mask, 0);
  if (saved_vbo) glBindBuffer(GL_ARRAY_BUFFER, saved_vbo);
}

static void shim_glDrawArrays(GLenum mode, GLint first, GLsizei count) {
  if (count <= 0 || first < 0) return;
  int has_client = 0;
  uint32_t max_v = safe_max_verts(&has_client);
  if (!has_client || (uint32_t)count <= max_v) {
    glDrawArrays(mode, first, count);
    return;
  }
  static uint32_t s_split_logs;
  if (s_split_logs < 8u) {
    s_split_logs++;
    debugPrintf("[gl] split glDrawArrays(mode=0x%x, first=%d, count=%d, max_v=%u)\n",
                mode, first, count, max_v);
  }
  if (mode == GL_TRIANGLE_FAN || mode == GL_LINE_LOOP) {
    draw_deindexed_ffp(mode, first, count, GL_UNSIGNED_INT, NULL);
    return;
  }
  GLsizei chunk, step, min_n, align;
  if (!mode_chunk_params(mode, max_v, &chunk, &step, &min_n, &align)) {
    debugPrintf("[gl] WARNING: skipped oversized glDrawArrays(mode=0x%x, count=%d)\n", mode, count);
    return;
  }
  for (GLsizei off = 0; off + min_n - 1 < count; off += step) {
    GLsizei rem = count - off;
    GLsizei n = (rem > chunk) ? chunk : (rem - (rem % align));
    if (n >= min_n) glDrawArrays(mode, first + off, n);
  }
}

static void shim_glDrawElements(GLenum mode, GLsizei count, GLenum type, const void *indices) {
  if (count <= 0) return;
  if (g_elem_buf != 0 || !indices) {
    glDrawElements(mode, count, type, indices);
    return;
  }
  int has_client = 0;
  uint32_t max_v = safe_max_verts(&has_client);
  if (!has_client) {
    glDrawElements(mode, count, type, indices);
    return;
  }
  uint32_t max_idx = 0;
  if (type == GL_UNSIGNED_BYTE) {
    if (256u <= max_v) { glDrawElements(mode, count, type, indices); return; }
    const uint8_t *p = (const uint8_t *)indices;
    for (GLsizei i = 0; i < count; i++) if (p[i] > max_idx) max_idx = p[i];
  } else if (type == GL_UNSIGNED_SHORT) {
    const uint16_t *p = (const uint16_t *)indices;
    for (GLsizei i = 0; i < count; i++) if (p[i] > max_idx) max_idx = p[i];
  } else if (type == GL_UNSIGNED_INT) {
    const uint32_t *p = (const uint32_t *)indices;
    for (GLsizei i = 0; i < count; i++) if (p[i] > max_idx) max_idx = p[i];
  } else {
    glDrawElements(mode, count, type, indices);
    return;
  }
  if (max_idx < max_v) {
    glDrawElements(mode, count, type, indices);
    return;
  }
  static uint32_t s_elem_logs;
  if (s_elem_logs < 8u) {
    s_elem_logs++;
    debugPrintf("[gl] deindex glDrawElements(mode=0x%x, count=%d, max_idx=%u, max_v=%u)\n",
                mode, count, max_idx, max_v);
  }
  draw_deindexed_ffp(mode, 0, count, type, indices);
}

/* ---- Deep FPS-mode GL profiler shims (bound ONLY when debug_log == DCR_LOG_FPS) ---- */
static void prof_glDrawArrays(GLenum mode, GLint first, GLsizei count) {
  g_pf_draws++; g_pw_draws++;
  if (count > 0) { g_pf_verts += (uint32_t)count; g_pw_verts += (uint32_t)count; }
  shim_glDrawArrays(mode, first, count);
}
static void prof_glDrawElements(GLenum mode, GLsizei count, GLenum type, const void *indices) {
  g_pf_draws++; g_pw_draws++;
  if (count > 0) { g_pf_verts += (uint32_t)count; g_pw_verts += (uint32_t)count; }
  shim_glDrawElements(mode, count, type, indices);
}
static void prof_glBindTexture(GLenum target, GLuint texture) {
  g_pf_binds++; g_pw_binds++;
  if (texture != g_pf_last_tex) { g_pf_last_tex = texture; g_pf_tex_sw++; g_pw_tex_sw++; }
  glBindTexture(target, texture);
}
static void prof_glBindFramebuffer(GLenum target, GLuint fb) {
  g_pf_fbo++; g_pw_fbo++;
  glBindFramebuffer(target, fb);
}
static void prof_glTexSubImage2D(GLenum target, GLint level, GLint xoff, GLint yoff,
                                 GLsizei w, GLsizei h, GLenum format, GLenum type, const void *data) {
  uint64_t t0 = (uint64_t)sceKernelGetProcessTimeWide();
  glTexSubImage2D(target, level, xoff, yoff, w, h, format, type, data);
  uint64_t dt = (uint64_t)sceKernelGetProcessTimeWide() - t0;
  size_t bpp = (type == GL_UNSIGNED_BYTE) ? (format == GL_RGB ? 3u : format == GL_RGBA ? 4u : 2u) : 2u;
  uint32_t kb = (w > 0 && h > 0) ? (uint32_t)(((size_t)w * (size_t)h * bpp + 1023u) >> 10) : 0u;
  g_prof_frame_tex_cnt++; g_prof_frame_tex_kb += kb; g_prof_frame_tex_us += dt;
  g_prof_win_tex_cnt++;   g_prof_win_tex_kb += kb;   g_prof_win_tex_us += dt;
}
static void prof_glDeleteTextures(GLsizei n, const GLuint *textures) {
  uint64_t t0 = (uint64_t)sceKernelGetProcessTimeWide();
  glDeleteTextures(n, textures);
  uint64_t dt = (uint64_t)sceKernelGetProcessTimeWide() - t0;
  g_pf_tdel_cnt += (n > 0 ? (uint32_t)n : 0u); g_pf_tdel_us += dt;
  g_pw_tdel_cnt += (n > 0 ? (uint32_t)n : 0u); g_pw_tdel_us += dt;
}
static void prof_glFinish(void) {
  uint64_t t0 = (uint64_t)sceKernelGetProcessTimeWide();
  glFinish();
  uint64_t dt = (uint64_t)sceKernelGetProcessTimeWide() - t0;
  g_pf_sync_cnt++; g_pf_sync_us += dt;
  g_pw_sync_cnt++; g_pw_sync_us += dt;
}
static void prof_glReadPixels(GLint x, GLint y, GLsizei w, GLsizei h,
                              GLenum format, GLenum type, void *data) {
  uint64_t t0 = (uint64_t)sceKernelGetProcessTimeWide();
  glReadPixels(x, y, w, h, format, type, data);
  uint64_t dt = (uint64_t)sceKernelGetProcessTimeWide() - t0;
  g_pf_sync_cnt++; g_pf_sync_us += dt;
  g_pw_sync_cnt++; g_pw_sync_us += dt;
}

typedef struct { const char *name; uintptr_t fn; } GlSym;
#define G(x) {#x, (uintptr_t)&x}
#define GS(n, f) {n, (uintptr_t)&f}

static const GlSym k_gl_syms[] = {
  GS("eglGetDisplay", b_eglGetDisplay), GS("eglInitialize", b_eglInitialize),
  GS("eglTerminate", b_eglTerminate), GS("eglGetError", b_eglGetError),
  GS("eglQueryString", b_eglQueryString), GS("eglGetConfigs", b_eglGetConfigs),
  GS("eglChooseConfig", b_eglChooseConfig), GS("eglGetConfigAttrib", b_eglGetConfigAttrib),
  GS("eglCreateWindowSurface", b_eglCreateWindowSurface),
  GS("eglCreatePbufferSurface", b_eglCreatePbufferSurface),
  GS("eglDestroySurface", b_eglDestroySurface), GS("eglCreateContext", b_eglCreateContext),
  GS("eglDestroyContext", b_eglDestroyContext), GS("eglMakeCurrent", b_eglMakeCurrent),
  GS("eglGetCurrentContext", b_eglGetCurrentContext),
  GS("eglGetCurrentSurface", b_eglGetCurrentSurface),
  GS("eglGetCurrentDisplay", b_eglGetCurrentDisplay),
  GS("eglQueryContext", b_eglQueryContext), GS("eglQuerySurface", b_eglQuerySurface),
  GS("eglSwapInterval", b_eglSwapInterval), GS("eglSwapBuffers", b_eglSwapBuffers),
  GS("eglBindAPI", b_eglBindAPI), GS("eglGetProcAddress", b_eglGetProcAddress),
  G(glActiveTexture), G(glAlphaFunc), G(glAttachShader),
  G(glBindAttribLocation), GS("glBindBuffer", shim_glBindBuffer), G(glBindFramebuffer),
  G(glBindRenderbuffer), G(glBindTexture), G(glBlendEquation),
  G(glBlendEquationSeparate), G(glBlendFunc), G(glBlendFuncSeparate),
  G(glBufferData), G(glBufferSubData), G(glCheckFramebufferStatus),
  G(glClear), G(glClearColor), G(glClearDepthf),
  G(glClearStencil), GS("glClientActiveTexture", shim_glClientActiveTexture), GS("glClipPlanef", shim_glClipPlanef),
  G(glColor4f), G(glColor4ub), G(glColorMask),
  GS("glColorPointer", shim_glColorPointer), G(glCompileShader), G(glCompressedTexImage2D),
  GS("glCompressedTexSubImage2D", shim_glCompressedTexSubImage2D), G(glCopyTexImage2D), G(glCopyTexSubImage2D),
  G(glCreateProgram), G(glCreateShader), G(glCullFace),
  G(glDeleteBuffers), G(glDeleteFramebuffers), G(glDeleteProgram),
  G(glDeleteRenderbuffers), G(glDeleteShader), G(glDeleteTextures),
  G(glDepthFunc), G(glDepthMask), G(glDepthRangef),
  GS("glDetachShader", shim_glDetachShader),
  G(glDisable), GS("glDisableClientState", shim_glDisableClientState), GS("glDisableVertexAttribArray", shim_glDisableVertexAttribArray),
  GS("glDrawArrays", shim_glDrawArrays), GS("glDrawElements", shim_glDrawElements),
  GS("glDrawTexiOES", shim_glDrawTexiOES), GS("glDrawTexfOES", shim_glDrawTexfOES),
  G(glEnable), GS("glEnableClientState", shim_glEnableClientState), GS("glEnableVertexAttribArray", shim_glEnableVertexAttribArray),
  G(glFinish), G(glFlush), G(glFogf), G(glFogfv),
  G(glFramebufferRenderbuffer), G(glFramebufferTexture2D), G(glFrontFace),
  G(glFrustumf), G(glGenBuffers), G(glGenerateMipmap),
  G(glGenFramebuffers), G(glGenRenderbuffers), G(glGenTextures),
  G(glGetActiveAttrib), G(glGetActiveUniform), G(glGetAttribLocation),
  G(glGetBooleanv), G(glGetError), G(glGetFloatv), G(glGetIntegerv),
  G(glGetProgramInfoLog), G(glGetProgramiv), G(glGetShaderInfoLog),
  G(glGetShaderiv), G(glGetString), G(glGetUniformLocation),
  GS("glHint", shim_glHint), GS("glIsBuffer", shim_glIsBuffer), G(glIsEnabled),
  G(glIsFramebuffer), G(glIsProgram), G(glIsRenderbuffer), GS("glIsShader", shim_glIsShader),
  G(glIsTexture), G(glLineWidth), G(glLinkProgram),
  G(glLoadIdentity), G(glLoadMatrixf), G(glMatrixMode), G(glMultMatrixf),
  GS("glNormalPointer", shim_glNormalPointer), G(glOrthof),
  GS("glPixelStorei", shim_glPixelStorei), G(glPointSize),
  G(glPolygonOffset), G(glPopMatrix), G(glPushMatrix), G(glReadPixels),
  G(glRenderbufferStorage), G(glRotatef), G(glScalef), G(glScissor),
  GS("glShadeModel", shim_glShadeModel), G(glShaderSource),
  G(glStencilFunc), G(glStencilMask), G(glStencilOp),
  GS("glTexCoordPointer", shim_glTexCoordPointer), G(glTexEnvf), G(glTexEnvfv), G(glTexEnvi),
  GS("glTexImage2D", shim_glTexImage2D), G(glTexParameterf), GS("glTexParameterfv", shim_glTexParameterfv),
  G(glTexParameteri), G(glTexParameteriv), G(glTexSubImage2D),
  G(glTranslatef), G(glUniform1f), G(glUniform1fv), G(glUniform1i),
  G(glUniform1iv), G(glUniform2f), G(glUniform2fv), G(glUniform2i),
  G(glUniform3f), G(glUniform3fv), G(glUniform4f), G(glUniform4fv),
  G(glUniformMatrix3fv), G(glUniformMatrix4fv), GS("glUseProgram", shim_glUseProgram),
  G(glVertexAttrib4f), G(glVertexAttrib4fv), GS("glVertexAttribPointer", shim_glVertexAttribPointer),
  GS("glVertexPointer", shim_glVertexPointer), G(glViewport),
  GS("glBindFramebufferOES", glBindFramebuffer),
  GS("glBindRenderbufferOES", glBindRenderbuffer),
  GS("glCheckFramebufferStatusOES", glCheckFramebufferStatus),
  GS("glDeleteFramebuffersOES", glDeleteFramebuffers),
  GS("glDeleteRenderbuffersOES", glDeleteRenderbuffers),
  GS("glFramebufferRenderbufferOES", glFramebufferRenderbuffer),
  GS("glFramebufferTexture2DOES", glFramebufferTexture2D),
  GS("glGenFramebuffersOES", glGenFramebuffers),
  GS("glGenRenderbuffersOES", glGenRenderbuffers),
  GS("glGenerateMipmapOES", glGenerateMipmap),
  GS("glRenderbufferStorageOES", glRenderbufferStorage),
};

static const GlSym k_prof_gl_syms[] = {
  GS("glDrawArrays", prof_glDrawArrays),
  GS("glDrawElements", prof_glDrawElements),
  GS("glBindTexture", prof_glBindTexture),
  GS("glBindFramebuffer", prof_glBindFramebuffer),
  GS("glBindFramebufferOES", prof_glBindFramebuffer),
  GS("glTexSubImage2D", prof_glTexSubImage2D),
  GS("glDeleteTextures", prof_glDeleteTextures),
  GS("glFinish", prof_glFinish),
  GS("glReadPixels", prof_glReadPixels),
};

uintptr_t dcr_gl_lookup(const char *name) {
  if (!name) return 0;
  uintptr_t real = 0;
  if (dcr_config()->debug_log == DCR_LOG_FPS) {
    for (size_t i = 0; i < sizeof(k_prof_gl_syms) / sizeof(k_prof_gl_syms[0]); i++) {
      if (!strcmp(k_prof_gl_syms[i].name, name)) {
        real = k_prof_gl_syms[i].fn;
        break;
      }
    }
  }
  if (!real) {
    for (size_t i = 0; i < sizeof(k_gl_syms) / sizeof(k_gl_syms[0]); i++) {
      if (!strcmp(k_gl_syms[i].name, name)) {
        real = k_gl_syms[i].fn;
        break;
      }
    }
  }
  if (!real)
    real = (uintptr_t)vglGetProcAddress(name);
  uintptr_t w = port_gl_wrap(name, real);
  return w ? w : real;
}
