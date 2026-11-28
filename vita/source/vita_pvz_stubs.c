/* vita/source/vita_pvz_stubs.c -- Build 1 Vita stubs + port_imports[] overlay */
#include <stddef.h>
#include <stdint.h>
#include <stdlib.h>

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

static void *vita_malloc(size_t sz) {
  void *p = malloc(sz);
  if (!p && sz) {
    debugPrintf("[oom] malloc(%u) FAILED from %p\n", (unsigned)sz, __builtin_return_address(0));
    log_flush_ring();
  }
  return p;
}
static void *vita_calloc(size_t n, size_t sz) {
  void *p = calloc(n, sz);
  if (!p && n && sz) {
    debugPrintf("[oom] calloc(%u, %u) FAILED from %p\n", (unsigned)n, (unsigned)sz, __builtin_return_address(0));
    log_flush_ring();
  }
  return p;
}
static void *vita_realloc(void *ptr, size_t sz) {
  void *p = realloc(ptr, sz);
  if (!p && sz) {
    debugPrintf("[oom] realloc(%p, %u) FAILED from %p\n", ptr, (unsigned)sz, __builtin_return_address(0));
    log_flush_ring();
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
  {"malloc",  (uintptr_t)&vita_malloc},
  {"calloc",  (uintptr_t)&vita_calloc},
  {"realloc", (uintptr_t)&vita_realloc},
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
