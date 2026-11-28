/* vita/source/hardfp_bridge.c -- softfp (aapcs) -> hardfp (aapcs-vfp) bridge
 * Compiled with -mfloat-abi=hard so it can call VitaSDK's hard-float libm/libc/libmathneon
 * while exposing softfp entry points to both the host wrapper and loaded Android .so files.
 */
#include <stddef.h>
#include <wchar.h>

#define SFP __attribute__((pcs("aapcs")))
#define HFP __attribute__((pcs("aapcs-vfp")))

#define W_F1(fn) \
  extern float HFP fn(float); \
  float SFP sfp_##fn(float a) { return fn(a); }

#define W_F2(fn) \
  extern float HFP fn(float, float); \
  float SFP sfp_##fn(float a, float b) { return fn(a, b); }

#define W_D1(fn) \
  extern double HFP fn(double); \
  double SFP sfp_##fn(double a) { return fn(a); }

#define W_D2(fn) \
  extern double HFP fn(double, double); \
  double SFP sfp_##fn(double a, double b) { return fn(a, b); }

/* libm float */
W_F1(acosf) W_F1(asinf) W_F1(atanf) W_F2(atan2f) W_F1(cosf) W_F1(sinf) W_F1(tanf)
W_F1(expf) W_F1(exp2f) W_F1(logf) W_F1(log2f) W_F1(log10f) W_F2(powf) W_F1(sqrtf)
W_F1(floorf) W_F1(ceilf) W_F1(fabsf) W_F2(fmodf) W_F1(roundf) W_F1(rintf) W_F1(truncf)
W_F2(fmaxf) W_F2(fminf) W_F1(coshf) W_F1(sinhf) W_F1(tanhf) W_F2(hypotf)

extern long HFP lrintf(float);
long SFP sfp_lrintf(float a) { return lrintf(a); }
extern long HFP lroundf(float);
long SFP sfp_lroundf(float a) { return lroundf(a); }
extern float HFP modff(float, float *);
float SFP sfp_modff(float a, float *p) { return modff(a, p); }

/* libm double */
W_D1(acos) W_D1(asin) W_D1(atan) W_D2(atan2) W_D1(cos) W_D1(sin) W_D1(tan)
W_D1(exp) W_D1(log) W_D1(log2) W_D1(log10) W_D2(pow) W_D1(sqrt)
W_D1(floor) W_D1(ceil) W_D1(fabs) W_D2(fmod) W_D1(round) W_D1(rint) W_D1(trunc)
W_D1(cosh) W_D1(sinh) W_D1(tanh) W_D2(hypot) W_D2(fmax) W_D2(fmin)

extern long HFP lrint(double);
long SFP sfp_lrint(double a) { return lrint(a); }
extern long HFP lround(double);
long SFP sfp_lround(double a) { return lround(a); }
extern double HFP ldexp(double, int);
double SFP sfp_ldexp(double a, int e) { return ldexp(a, e); }
extern double HFP frexp(double, int *);
double SFP sfp_frexp(double a, int *e) { return frexp(a, e); }
extern double HFP modf(double, double *);
double SFP sfp_modf(double a, double *p) { return modf(a, p); }

/* libc float/double conversions */
extern double HFP atof(const char *);
double SFP sfp_atof(const char *s) { return atof(s); }
extern double HFP strtod(const char *, char **);
double SFP sfp_strtod(const char *s, char **e) { return strtod(s, e); }
extern float HFP strtof(const char *, char **);
float SFP sfp_strtof(const char *s, char **e) { return strtof(s, e); }
extern long double HFP strtold(const char *, char **);
long double SFP sfp_strtold(const char *s, char **e) { return strtold(s, e); }
extern double HFP wcstod(const wchar_t *, wchar_t **);
double SFP sfp_wcstod(const wchar_t *s, wchar_t **e) { return wcstod(s, e); }
extern float HFP wcstof(const wchar_t *, wchar_t **);
float SFP sfp_wcstof(const wchar_t *s, wchar_t **e) { return wcstof(s, e); }
extern long double HFP wcstold(const wchar_t *, wchar_t **);
long double SFP sfp_wcstold(const wchar_t *s, wchar_t **e) { return wcstold(s, e); }

/* libmathneon (used by vitaGL math_utils.c) */
extern void HFP __real_sincosf_c(float, float *);
void SFP __wrap_sincosf_c(float x, float *r) { __real_sincosf_c(x, r); }
