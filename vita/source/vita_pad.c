/* vita/source/vita_pad.c -- rt_pad.h + switch.h HID implementation over PS Vita sceCtrl / sceTouch */
#include <psp2/ctrl.h>
#include <psp2/touch.h>
#include <string.h>

#include "rt_pad.h"
#include "util.h"

static int g_touch_init;

static float norm_axis(uint8_t v, int invert) {
  float f = ((float)v - 128.0f) / 127.0f;
  if (f < -1.0f) f = -1.0f;
  if (f > 1.0f)  f = 1.0f;
  if (f > -0.15f && f < 0.15f) f = 0.0f;
  return invert ? -f : f;
}

Result rt_pad_setup(int max_players, int handheld) {
  (void)max_players; (void)handheld;
  sceCtrlSetSamplingMode(SCE_CTRL_MODE_ANALOG_WIDE);
  return 0;
}

void rt_pad_slot(PadState *pad, int slot) {
  memset(pad, 0, sizeof *pad);
  pad->slot = slot;
  if (slot == 0 || slot == RT_PAD_HANDHELD)
    pad->style_set = HidNpadStyleTag_NpadHandheld;
}

HidNpadIdType rt_pad_slot_id(int slot) {
  if (slot == RT_PAD_HANDHELD) return HidNpadIdType_Handheld;
  return (HidNpadIdType)slot;
}

int rt_pad_is_single(u64 style) { (void)style; return 0; }
u64 rt_pad_single_buttons(u64 style, u64 buttons) { (void)style; return buttons; }
void rt_pad_sideways(u64 style, float *x, float *y) { (void)style; (void)x; (void)y; }

const char *rt_pad_style_name(u64 style) {
  return style ? "PS Vita" : "none";
}

extern volatile int g_vita_ime_active;

void padUpdate(PadState *pad) {
  pad->buttons_old = pad->buttons_cur;
  if ((pad->slot != 0 && pad->slot != RT_PAD_HANDHELD) || g_vita_ime_active) {
    pad->buttons_cur = 0;
    if (pad->slot != 0 && pad->slot != RT_PAD_HANDHELD)
      pad->style_set = 0;
    pad->lx = pad->ly = pad->rx = pad->ry = 0.0f;
    return;
  }
  SceCtrlData ctrl;
  if (sceCtrlPeekBufferPositive(0, &ctrl, 1) < 0)
    return;
  pad->style_set = HidNpadStyleTag_NpadHandheld;
  u64 b = 0;
  /* Vita -> Switch/Xbox PvZ mapping:
   * Cross=A (plant/confirm), Circle=B (dig/back), Square=Y (fast-forward), Triangle=X
   * L1/R1 = seed packets (L/R), Start = Plus (pause), Select = Minus (power-up bar)
   * Note: L2/R2 (ZL/ZR sun vacuum) mapped to Touch/Rear or Triangle+L1; also Square/Triangle */
  if (ctrl.buttons & SCE_CTRL_CROSS)    b |= HidNpadButton_A;
  if (ctrl.buttons & SCE_CTRL_CIRCLE)   b |= HidNpadButton_B;
  if (ctrl.buttons & SCE_CTRL_TRIANGLE) b |= HidNpadButton_X | HidNpadButton_ZR;
  if (ctrl.buttons & SCE_CTRL_SQUARE)   b |= HidNpadButton_Y;
  if (ctrl.buttons & SCE_CTRL_LTRIGGER) b |= HidNpadButton_L;
  if (ctrl.buttons & SCE_CTRL_RTRIGGER) b |= HidNpadButton_R;
  if (ctrl.buttons & SCE_CTRL_START)    b |= HidNpadButton_Plus;
  if (ctrl.buttons & SCE_CTRL_SELECT)   b |= HidNpadButton_Minus;
  if (ctrl.buttons & SCE_CTRL_LEFT)     b |= HidNpadButton_Left;
  if (ctrl.buttons & SCE_CTRL_UP)       b |= HidNpadButton_Up;
  if (ctrl.buttons & SCE_CTRL_RIGHT)    b |= HidNpadButton_Right;
  if (ctrl.buttons & SCE_CTRL_DOWN)     b |= HidNpadButton_Down;
  pad->buttons_cur = b;
  pad->lx = norm_axis(ctrl.lx, 0);
  pad->ly = norm_axis(ctrl.ly, 1); /* y up */
  pad->rx = norm_axis(ctrl.rx, 0);
  pad->ry = norm_axis(ctrl.ry, 1);
}

u64 padGetButtons(const PadState *pad)     { return pad->buttons_cur; }
u64 padGetButtonsDown(const PadState *pad) { return pad->buttons_cur & ~pad->buttons_old; }
u64 padGetButtonsUp(const PadState *pad)   { return ~pad->buttons_cur & pad->buttons_old; }
u32 padGetStyleSet(const PadState *pad)    { return pad->style_set; }

u64 rt_pad_read(PadState *pad, float sticks[4]) {
  if (sticks) {
    sticks[0] = pad->lx;
    sticks[1] = pad->ly;
    sticks[2] = pad->rx;
    sticks[3] = pad->ry;
  }
  return pad->buttons_cur;
}

void hidInitializeTouchScreen(void) {
  if (!g_touch_init) {
    sceTouchSetSamplingState(SCE_TOUCH_PORT_FRONT, SCE_TOUCH_SAMPLING_STATE_START);
    g_touch_init = 1;
  }
}

size_t hidGetTouchScreenStates(HidTouchScreenState *states, size_t count) {
  if (!states || !count)
    return 0;
  memset(&states[0], 0, sizeof states[0]);
  if (!g_touch_init)
    hidInitializeTouchScreen();
  SceTouchData td;
  if (sceTouchPeek(SCE_TOUCH_PORT_FRONT, &td, 1) < 0)
    return 1;
  int n = td.reportNum;
  if (n > 16) n = 16;
  states[0].count = n;
  for (int i = 0; i < n; i++) {
    /* Vita front touch: 1920x1088 -> Switch touch coordinates 1280x720 (expected by pvz_input.c) */
    states[0].touches[i].finger_id = td.report[i].id;
    states[0].touches[i].x = (u32)((td.report[i].x * 1280u) / 1920u);
    states[0].touches[i].y = (u32)((td.report[i].y * 720u) / 1088u);
  }
  return 1;
}
