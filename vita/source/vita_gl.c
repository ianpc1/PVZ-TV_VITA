/* vita/source/vita_gl.c -- EGL + OpenGL ES 1.x / 2.x backend over vitaGL (SOFTFP_ABI=1).
 * Implements gl_layer.h and all egl* entry points imported by libnative_code/libGameMain.
 */
#include <malloc.h>
#include <psp2/display.h>
#include <psp2/kernel/processmgr.h>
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
  vglUseExtraMem(GL_TRUE);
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

/* Lightweight FPS-drop & texture-upload profiler (active only when debug_log=true). */
static uint32_t g_prof_frame_tex_cnt;
static uint64_t g_prof_frame_tex_us;
static uint32_t g_prof_win_tex_cnt;
static uint64_t g_prof_win_tex_us;

static void fps_prof_frame(void) {
  static uint64_t s_prev_us, s_win_start_us, s_last_drop_log_us;
  static uint32_t s_win_frames, s_drops_55, s_drops_40, s_drops_25, s_worst_us;
  int mode = dcr_config()->debug_log;

  uint64_t now = (uint64_t)sceKernelGetProcessTimeWide();
  uint32_t f_tex_cnt = g_prof_frame_tex_cnt;
  uint64_t f_tex_us  = g_prof_frame_tex_us;
  g_prof_frame_tex_cnt = 0;
  g_prof_frame_tex_us  = 0;

  if (!s_prev_us) {
    s_prev_us = now;
    s_win_start_us = now;
    return;
  }
  uint64_t dt = now > s_prev_us ? (now - s_prev_us) : 0;
  s_prev_us = now;

  /* Ignore >1 s gaps (sleep/resume or initial boot) */
  if (dt <= 1000000ull) {
    s_win_frames++;
    if (dt > s_worst_us) s_worst_us = (uint32_t)dt;
    if (dt > 18200ull) s_drops_55++; /* < 55 fps */
    if (dt > 25000ull) s_drops_40++; /* < 40 fps */
    if (dt > 40000ull) s_drops_25++; /* < 25 fps */
    /* Log individual hitches: >= 33 ms (< 30 fps) in fps mode, >= 75 ms in full mode; skipped in basic */
    uint64_t drop_us = (mode == DCR_LOG_FPS) ? 33000ull : 75000ull;
    uint64_t throttle_us = (mode == DCR_LOG_FPS) ? 100000ull : 250000ull;
    if (mode != DCR_LOG_BASIC && dt >= drop_us && now - s_last_drop_log_us >= throttle_us) {
      s_last_drop_log_us = now;
      debugPrintf("[fps-drop] frame=%u dt=%u.%u ms (%.1f fps) tex=%u (%u.%u ms)\n",
                  g_frames, (unsigned)(dt / 1000u), (unsigned)((dt % 1000u) / 100u),
                  1e6 / (double)dt, f_tex_cnt,
                  (unsigned)(f_tex_us / 1000u), (unsigned)((f_tex_us % 1000u) / 100u));
    }
  }

  uint64_t win_dt = now - s_win_start_us;
  if (win_dt >= 5000000ull && s_win_frames > 0) {
    double avg = (double)s_win_frames * 1e6 / (double)win_dt;
    double min_fps = s_worst_us ? 1e6 / (double)s_worst_us : avg;
    struct mallinfo mi = mallinfo();
    if (mode == DCR_LOG_FPS) {
      debugPrintf("[fps] 5s avg=%.1f min=%.1f (worst=%u.%u ms) drops<55=%u <40=%u <25=%u tex=%u (%u ms) | heap=%u/%u MB\n",
                  avg, min_fps, s_worst_us / 1000u, (s_worst_us % 1000u) / 100u,
                  s_drops_55, s_drops_40, s_drops_25,
                  g_prof_win_tex_cnt, (unsigned)(g_prof_win_tex_us / 1000ull),
                  (unsigned)(mi.uordblks >> 20), (unsigned)(mi.arena >> 20));
    } else {
      debugPrintf("[fps] 5s avg=%.1f min=%.1f (worst=%u.%u ms) drops<40=%u drops<25=%u tex=%u (%u ms) | heap=%u/%u MB\n",
                  avg, min_fps, s_worst_us / 1000u, (s_worst_us % 1000u) / 100u,
                  s_drops_40, s_drops_25, g_prof_win_tex_cnt, (unsigned)(g_prof_win_tex_us / 1000ull),
                  (unsigned)(mi.uordblks >> 20), (unsigned)(mi.arena >> 20));
    }
    s_win_start_us = now;
    s_win_frames = 0;
    s_drops_55 = 0;
    s_drops_40 = 0;
    s_drops_25 = 0;
    s_worst_us = 0;
    g_prof_win_tex_cnt = 0;
    g_prof_win_tex_us = 0;
  }
}

EGLBoolean b_eglSwapBuffers(EGLDisplay dpy, EGLSurface surface) {
  (void)dpy; (void)surface;
  if (dcr_present_hook)
    dcr_present_hook();
  port_gl_before_swap();
  if (dcr_config()->fps_mode == DCR_FPS_30)
    sceDisplayWaitVblankStartMulti(2);
  vglSwapBuffers(g_vita_ime_active ? GL_TRUE : GL_FALSE);
  g_frames++;
  if (dcr_config()->debug_log)
    fps_prof_frame();
  port_gl_after_swap(g_frames);
  if (dcr_frame_hook)
    dcr_frame_hook();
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
  if (!g_vita_tex_keep_32bit && data && level == 0 && type == GL_UNSIGNED_BYTE &&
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
          g_prof_frame_tex_cnt++; g_prof_frame_tex_us += dt;
          g_prof_win_tex_cnt++;   g_prof_win_tex_us += dt;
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
          g_prof_frame_tex_cnt++; g_prof_frame_tex_us += dt;
          g_prof_win_tex_cnt++;   g_prof_win_tex_us += dt;
        }
        return;
      }
    }
  }
  glTexImage2D(target, level, internalformat, width, height, border, format, type, data);
  if (prof_t0) {
    uint64_t dt = (uint64_t)sceKernelGetProcessTimeWide() - prof_t0;
    g_prof_frame_tex_cnt++; g_prof_frame_tex_us += dt;
    g_prof_win_tex_cnt++;   g_prof_win_tex_us += dt;
  }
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
  G(glBindAttribLocation), G(glBindBuffer), G(glBindFramebuffer),
  G(glBindRenderbuffer), G(glBindTexture), G(glBlendEquation),
  G(glBlendEquationSeparate), G(glBlendFunc), G(glBlendFuncSeparate),
  G(glBufferData), G(glBufferSubData), G(glCheckFramebufferStatus),
  G(glClear), G(glClearColor), G(glClearDepthf),
  G(glClearStencil), G(glClientActiveTexture), GS("glClipPlanef", shim_glClipPlanef),
  G(glColor4f), G(glColor4ub), G(glColorMask),
  G(glColorPointer), G(glCompileShader), G(glCompressedTexImage2D),
  GS("glCompressedTexSubImage2D", shim_glCompressedTexSubImage2D), G(glCopyTexImage2D), G(glCopyTexSubImage2D),
  G(glCreateProgram), G(glCreateShader), G(glCullFace),
  G(glDeleteBuffers), G(glDeleteFramebuffers), G(glDeleteProgram),
  G(glDeleteRenderbuffers), G(glDeleteShader), G(glDeleteTextures),
  G(glDepthFunc), G(glDepthMask), G(glDepthRangef),
  GS("glDetachShader", shim_glDetachShader),
  G(glDisable), G(glDisableClientState), G(glDisableVertexAttribArray),
  G(glDrawArrays), G(glDrawElements),
  GS("glDrawTexiOES", shim_glDrawTexiOES), GS("glDrawTexfOES", shim_glDrawTexfOES),
  G(glEnable), G(glEnableClientState), G(glEnableVertexAttribArray),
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
  G(glNormalPointer), G(glOrthof),
  GS("glPixelStorei", shim_glPixelStorei), G(glPointSize),
  G(glPolygonOffset), G(glPopMatrix), G(glPushMatrix), G(glReadPixels),
  G(glRenderbufferStorage), G(glRotatef), G(glScalef), G(glScissor),
  GS("glShadeModel", shim_glShadeModel), G(glShaderSource),
  G(glStencilFunc), G(glStencilMask), G(glStencilOp),
  G(glTexCoordPointer), G(glTexEnvf), G(glTexEnvfv), G(glTexEnvi),
  GS("glTexImage2D", shim_glTexImage2D), G(glTexParameterf), GS("glTexParameterfv", shim_glTexParameterfv),
  G(glTexParameteri), G(glTexParameteriv), G(glTexSubImage2D),
  G(glTranslatef), G(glUniform1f), G(glUniform1fv), G(glUniform1i),
  G(glUniform1iv), G(glUniform2f), G(glUniform2fv), G(glUniform2i),
  G(glUniform3f), G(glUniform3fv), G(glUniform4f), G(glUniform4fv),
  G(glUniformMatrix3fv), G(glUniformMatrix4fv), G(glUseProgram),
  G(glVertexAttrib4f), G(glVertexAttrib4fv), G(glVertexAttribPointer),
  G(glVertexPointer), G(glViewport),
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

uintptr_t dcr_gl_lookup(const char *name) {
  if (!name) return 0;
  uintptr_t real = 0;
  for (size_t i = 0; i < sizeof(k_gl_syms) / sizeof(k_gl_syms[0]); i++) {
    if (!strcmp(k_gl_syms[i].name, name)) {
      real = k_gl_syms[i].fn;
      break;
    }
  }
  if (!real)
    real = (uintptr_t)vglGetProcAddress(name);
  uintptr_t w = port_gl_wrap(name, real);
  return w ? w : real;
}
