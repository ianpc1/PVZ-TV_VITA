/* vita/source/vita_bionic_math.c -- ARMv7-safe math shims via hardfp_bridge.c */
#include <math.h>
#include <stdint.h>

extern double sfp_sqrt(double);
extern float  sfp_sqrtf(float);
extern float  sfp_fabsf(float);
extern double sfp_floor(double);
extern float  sfp_floorf(float);
extern double sfp_ceil(double);
extern float  sfp_ceilf(float);
extern double sfp_trunc(double);
extern float  sfp_truncf(float);
extern double sfp_round(double);
extern float  sfp_roundf(float);
extern double sfp_rint(double);
extern float  sfp_rintf(float);
extern float  sfp_fmaxf(float, float);
extern float  sfp_fminf(float, float);
extern long   sfp_lroundf(float);
extern double sfp_modf(double, double *);
extern float  sfp_modff(float, float *);

double b_sqrt(double x)   { return sfp_sqrt(x); }
float  b_sqrtf(float x)   { return sfp_sqrtf(x); }
float  b_fabsf(float x)   { return sfp_fabsf(x); }
double b_floor(double x)  { return sfp_floor(x); }
float  b_floorf(float x)  { return sfp_floorf(x); }
double b_ceil(double x)   { return sfp_ceil(x); }
float  b_ceilf(float x)   { return sfp_ceilf(x); }
double b_trunc(double x)  { return sfp_trunc(x); }
float  b_truncf(float x)  { return sfp_truncf(x); }
double b_round(double x)  { return sfp_round(x); }
float  b_roundf(float x)  { return sfp_roundf(x); }
double b_rint(double x)   { return sfp_rint(x); }
float  b_rintf(float x)   { return sfp_rintf(x); }
float  b_fmaxf(float a, float b) { return sfp_fmaxf(a, b); }
float  b_fminf(float a, float b) { return sfp_fminf(a, b); }
long   b_lroundf(float x) { return sfp_lroundf(x); }
double b_modf(double x, double *ip) { return sfp_modf(x, ip); }
float  b_modff(float x, float *ip)  { return sfp_modff(x, ip); }

int b___isfinitef(float f) {
  union { float f; uint32_t u; } v = {f};
  return (v.u & 0x7f800000u) != 0x7f800000u;
}
