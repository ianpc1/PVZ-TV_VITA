/* vita/include/switch.h -- minimal libnx compatibility layer for PS Vita (VitaSDK). */
#ifndef VITA_SWITCH_COMPAT_H
#define VITA_SWITCH_COMPAT_H

#include <stdint.h>
#include <stddef.h>
#include <stdbool.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <psp2/types.h>
#include <psp2/kernel/threadmgr.h>
#include <psp2/kernel/processmgr.h>

typedef uint8_t  u8;
typedef uint16_t u16;
typedef uint32_t u32;
typedef uint64_t u64;
typedef int8_t   s8;
typedef int16_t  s16;
typedef int32_t  s32;
typedef int64_t  s64;
typedef int32_t  Result;
typedef uint32_t Handle;

#define R_SUCCEEDED(res) ((res) == 0)
#define R_FAILED(res)    ((res) != 0)
#define BIT(n)           (1u << (n))
#define BITL(n)          (1ull << (n))
#define CUR_PROCESS_HANDLE ((Handle)0xFFFF8001u)

#ifndef INVALID_HANDLE
#define INVALID_HANDLE ((Handle)0)
#endif

/* ---- Mutex & CondVar ---- */
typedef struct {
  volatile uint32_t init;
  SceKernelLwMutexWork work;
} Mutex;

typedef struct {
  volatile uint32_t init;
  SceKernelLwCondWork work;
} CondVar;

static inline void mutexInit(Mutex *m) {
  if (!m->init) {
    sceKernelCreateLwMutex(&m->work, "pvz_mtx", 0, 0, NULL);
    m->init = 1;
  }
}
static inline void mutexLock(Mutex *m) {
  if (!m->init) mutexInit(m);
  sceKernelLockLwMutex(&m->work, 1, NULL);
}
static inline bool mutexTryLock(Mutex *m) {
  if (!m->init) mutexInit(m);
  return sceKernelTryLockLwMutex(&m->work, 1) == 0;
}
static inline void mutexUnlock(Mutex *m) {
  if (m->init) sceKernelUnlockLwMutex(&m->work, 1);
}

static inline void condvarInit(CondVar *c, Mutex *m) {
  if (!m->init) mutexInit(m);
  if (!c->init) {
    sceKernelCreateLwCond(&c->work, "pvz_cv", 0, &m->work, NULL);
    c->init = 1;
  }
}
static inline Result condvarWait(CondVar *c, Mutex *m) {
  if (!c->init) condvarInit(c, m);
  return sceKernelWaitLwCond(&c->work, NULL);
}
static inline Result condvarWakeAll(CondVar *c) {
  if (!c->init) return 0;
  return sceKernelSignalLwCondAll(&c->work);
}

/* ---- Time (Vita sceKernelGetProcessTimeWide is in microseconds) ---- */
static inline u64 armGetSystemTick(void) { return (u64)sceKernelGetProcessTimeWide(); }
static inline u64 armTicksToNs(u64 ticks) { return ticks * 1000ull; }
static inline u64 armNsToTicks(u64 ns)    { return ns / 1000ull; }

static inline void svcSleepThread(s64 ns) {
  if (ns <= 0) sceKernelDelayThread(0);
  else sceKernelDelayThread((SceUInt)((ns + 999) / 1000));
}

static inline __attribute__((noreturn)) void svcExitProcess(void) {
  sceKernelExitProcess(0);
  for (;;) sceKernelDelayThread(100000);
}

#define BreakReason_Panic 0
static inline __attribute__((noreturn)) void svcBreak(u32 reason, uintptr_t a, uintptr_t b) {
  (void)reason; (void)a; (void)b;
  svcExitProcess();
}

static inline void svcOutputDebugString(const char *str, size_t size) { (void)str; (void)size; }

enum {
  InfoType_TotalMemorySize = 6,
  InfoType_UsedMemorySize  = 7,
  InfoType_ProgramId       = 18,
};
static inline Result svcGetInfo(u64 *out, u32 id, Handle h, u64 sub) {
  (void)h; (void)sub;
  if (!out) return -1;
  if (id == InfoType_TotalMemorySize) *out = 256ull * 1024 * 1024;
  else if (id == InfoType_UsedMemorySize) *out = 64ull * 1024 * 1024;
  else *out = 0;
  return 0;
}

/* ---- Time service compat (used by bionic_time.c) ---- */
typedef enum { TimeType_UserSystemClock = 0 } TimeType;
typedef struct { u16 year; u8 month, day, hour, minute, second; } TimeCalendarTime;
typedef struct { char timezoneName[36]; s32 offset; } TimeCalendarAdditionalInfo;

static inline Result timeGetCurrentTime(TimeType type, u64 *timestamp) {
  (void)type;
  if (timestamp) *timestamp = (u64)time(NULL);
  return 0;
}
static inline Result timeToCalendarTimeWithMyRule(u64 ts, TimeCalendarTime *cal,
                                                  TimeCalendarAdditionalInfo *info) {
  (void)ts;
  if (cal) memset(cal, 0, sizeof *cal);
  if (info) {
    memset(info, 0, sizeof *info);
    strcpy(info->timezoneName, "UTC");
    info->offset = 0;
  }
  return 0;
}

static inline void randomGet(void *buf, size_t len) {
  uint8_t *p = (uint8_t *)buf;
  for (size_t i = 0; i < len; i++) p[i] = (uint8_t)(rand() & 0xFF);
}

/* ---- Threads ---- */
typedef struct { SceUID uid; } Thread;

static inline Result threadCreate(Thread *t, void (*entry)(void *), void *arg,
                                  void *stack, size_t stack_sz, int prio, int core) {
  (void)stack; (void)prio; (void)core; (void)arg;
  t->uid = sceKernelCreateThread("pvz_aux", (SceKernelThreadEntry)entry, 0x10000100,
                                 stack_sz < 0x10000 ? 0x10000 : (int)stack_sz, 0, 0, NULL);
  return t->uid >= 0 ? 0 : t->uid;
}
static inline Result threadStart(Thread *t) {
  return t->uid >= 0 ? sceKernelStartThread(t->uid, 0, NULL) : -1;
}
static inline Handle threadGetCurHandle(void) { return (Handle)sceKernelGetThreadId(); }
static inline Handle envGetMainThreadHandle(void) {
  static Handle main_h;
  if (!main_h) main_h = (Handle)sceKernelGetThreadId();
  return main_h;
}

/* ---- NWindow / ViDisplay / Virtmem / Applet ---- */
typedef struct NWindow { u32 width, height; } NWindow;
typedef struct ViDisplay { int dummy; } ViDisplay;
typedef struct VirtmemReservation VirtmemReservation;

static inline NWindow *nwindowGetDefault(void) {
  static NWindow win = {960, 544};
  return &win;
}

typedef enum {
  AppletOperationMode_Handheld = 0,
  AppletOperationMode_Console  = 1,
} AppletOperationMode;
static inline AppletOperationMode appletGetOperationMode(void) { return AppletOperationMode_Handheld; }
static inline bool appletMainLoop(void) { return true; }
static inline Result appletRestartProgram(const void *arg, size_t arg_size) {
  (void)arg; (void)arg_size;
  return -1;
}

/* ---- Software Keyboard (vita_swkbd.c over SceImeDialog) ---- */
typedef enum {
  SwkbdType_Normal = 0,
  SwkbdType_QWERTY = 2,
} SwkbdType;

typedef struct {
  int  password;
  int  type;
  u32  max_len;
  char title[128];
  char initial[256];
} SwkbdConfig;

Result swkbdCreate(SwkbdConfig *c, s32 reply_mode);
void   swkbdConfigMakePresetDefault(SwkbdConfig *c);
void   swkbdConfigMakePresetPassword(SwkbdConfig *c);
void   swkbdConfigSetType(SwkbdConfig *c, int type);
void   swkbdConfigSetHeaderText(SwkbdConfig *c, const char *s);
void   swkbdConfigSetGuideText(SwkbdConfig *c, const char *s);
void   swkbdConfigSetInitialText(SwkbdConfig *c, const char *s);
void   swkbdConfigSetStringLenMax(SwkbdConfig *c, u32 n);
Result swkbdShow(SwkbdConfig *c, char *out, size_t out_size);
void   swkbdClose(SwkbdConfig *c);

/* ---- HID / Pad / Vibration ---- */
typedef enum {
  HidNpadIdType_No1 = 0,
  HidNpadIdType_No2 = 1,
  HidNpadIdType_Handheld = 0x20,
} HidNpadIdType;

typedef enum {
  HidNpadStyleTag_NpadFullKey      = BIT(0),
  HidNpadStyleTag_NpadHandheld     = BIT(1),
  HidNpadStyleTag_NpadJoyDual      = BIT(2),
  HidNpadStyleTag_NpadJoyLeft      = BIT(3),
  HidNpadStyleTag_NpadJoyRight     = BIT(4),
  HidNpadStyleTag_NpadGc           = BIT(5),
} HidNpadStyleTag;

enum {
  HidNpadButton_A           = BITL(0),
  HidNpadButton_B           = BITL(1),
  HidNpadButton_X           = BITL(2),
  HidNpadButton_Y           = BITL(3),
  HidNpadButton_StickL      = BITL(4),
  HidNpadButton_StickR      = BITL(5),
  HidNpadButton_L           = BITL(6),
  HidNpadButton_R           = BITL(7),
  HidNpadButton_ZL          = BITL(8),
  HidNpadButton_ZR          = BITL(9),
  HidNpadButton_Plus        = BITL(10),
  HidNpadButton_Minus       = BITL(11),
  HidNpadButton_Left        = BITL(12),
  HidNpadButton_Up          = BITL(13),
  HidNpadButton_Right       = BITL(14),
  HidNpadButton_Down        = BITL(15),
  HidNpadButton_StickLLeft  = BITL(16),
  HidNpadButton_StickLUp    = BITL(17),
  HidNpadButton_StickLRight = BITL(18),
  HidNpadButton_StickLDown  = BITL(19),
  HidNpadButton_StickRLeft  = BITL(20),
  HidNpadButton_StickRUp    = BITL(21),
  HidNpadButton_StickRRight = BITL(22),
  HidNpadButton_StickRDown  = BITL(23),
  HidNpadButton_AnySL       = BITL(24) | BITL(26),
  HidNpadButton_AnySR       = BITL(25) | BITL(27),
};

typedef struct { s32 x, y; } HidAnalogStickState;
typedef u32 HidVibrationDeviceHandle;
typedef struct { float amp_low, freq_low, amp_high, freq_high; } HidVibrationValue;

typedef struct {
  int slot;
  u64 buttons_cur;
  u64 buttons_old;
  u32 style_set;
  float lx, ly, rx, ry;
} PadState;

typedef struct { u32 finger_id, x, y; } HidTouchState;
typedef struct { s32 count; HidTouchState touches[16]; } HidTouchScreenState;

void padUpdate(PadState *pad);
u64  padGetButtons(const PadState *pad);
u64  padGetButtonsDown(const PadState *pad);
u64  padGetButtonsUp(const PadState *pad);
u32  padGetStyleSet(const PadState *pad);
static inline bool padIsConnected(const PadState *pad) { return pad && pad->style_set != 0; }
static inline void padInitialize_one(PadState *pad, HidNpadIdType id) {
  memset(pad, 0, sizeof *pad);
  pad->slot = (id == HidNpadIdType_Handheld) ? 8 : (int)id;
  if (pad->slot == 0 || pad->slot == 8) pad->style_set = HidNpadStyleTag_NpadHandheld;
}
#define padInitialize(pad, id, ...) padInitialize_one((pad), (id))
static inline HidAnalogStickState padGetStickPos(const PadState *pad, u32 idx) {
  HidAnalogStickState s = {0, 0};
  if (!pad) return s;
  if (idx == 0) { s.x = (s32)(pad->lx * 32767.0f); s.y = (s32)(pad->ly * 32767.0f); }
  else          { s.x = (s32)(pad->rx * 32767.0f); s.y = (s32)(pad->ry * 32767.0f); }
  return s;
}
static inline Result hidInitializeVibrationDevices(HidVibrationDeviceHandle *h, s32 n,
                                                   HidNpadIdType id, u32 style) {
  (void)h; (void)n; (void)id; (void)style;
  return -1;
}
static inline Result hidSendVibrationValues(const HidVibrationDeviceHandle *h,
                                            const HidVibrationValue *v, s32 n) {
  (void)h; (void)v; (void)n;
  return 0;
}

void hidInitializeTouchScreen(void);
size_t hidGetTouchScreenStates(HidTouchScreenState *states, size_t count);

static inline Result fsdevGetLastResult(void) { return 0; }

/* miniz helper missing from tools/host/miniz/miniz.h */
unsigned long mz_crc32(unsigned long crc, const unsigned char *ptr, size_t buf_len);

/* Redirect host softfp C calls to libm through hardfp_bridge.c (VitaSDK libm is hard-float) */
extern double sfp_floor(double);
extern float  sfp_roundf(float);
extern float  sfp_sqrtf(float);
extern double sfp_sqrt(double);
extern double sfp_cos(double);
extern double sfp_log(double);
#define floor(x)  sfp_floor(x)
#define roundf(x) sfp_roundf(x)
#define sqrtf(x)  sfp_sqrtf(x)
#define sqrt(x)   sfp_sqrt(x)
#define cos(x)    sfp_cos(x)
#define log(x)    sfp_log(x)

#endif /* VITA_SWITCH_COMPAT_H */
