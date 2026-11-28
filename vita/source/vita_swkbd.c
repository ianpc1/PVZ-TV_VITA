/* vita/source/vita_swkbd.c -- libnx SwkbdConfig API over PS Vita SceImeDialog */
#include <psp2/common_dialog.h>
#include <psp2/ime_dialog.h>
#include <psp2/kernel/threadmgr.h>
#include <string.h>
#include <switch.h>

#include "util.h"

volatile int g_vita_ime_active;

static size_t utf8_to_u16(const char *src, SceWChar16 *dst, size_t cap) {
  size_t n = 0;
  const unsigned char *p = (const unsigned char *)src;
  while (p && *p && n + 1 < cap) {
    unsigned cp;
    if (*p < 0x80) {
      cp = *p++;
    } else if ((*p & 0xE0) == 0xC0 && p[1]) {
      cp = ((*p & 0x1F) << 6) | (p[1] & 0x3F);
      p += 2;
    } else if ((*p & 0xF0) == 0xE0 && p[1] && p[2]) {
      cp = ((*p & 0x0F) << 12) | ((p[1] & 0x3F) << 6) | (p[2] & 0x3F);
      p += 3;
    } else {
      p++;
      continue;
    }
    dst[n++] = (SceWChar16)cp;
  }
  if (cap) dst[n] = 0;
  return n;
}

static size_t u16_to_utf8(const SceWChar16 *src, char *dst, size_t cap) {
  size_t n = 0;
  for (size_t i = 0; src[i] && n + 4 < cap; i++) {
    unsigned cp = src[i];
    if (cp < 0x80) {
      dst[n++] = (char)cp;
    } else if (cp < 0x800) {
      dst[n++] = (char)(0xC0 | (cp >> 6));
      dst[n++] = (char)(0x80 | (cp & 0x3F));
    } else {
      dst[n++] = (char)(0xE0 | (cp >> 12));
      dst[n++] = (char)(0x80 | ((cp >> 6) & 0x3F));
      dst[n++] = (char)(0x80 | (cp & 0x3F));
    }
  }
  if (cap) dst[n] = 0;
  return n;
}

Result swkbdCreate(SwkbdConfig *c, s32 reply_mode) {
  (void)reply_mode;
  if (!c) return -1;
  memset(c, 0, sizeof *c);
  c->max_len = 64;
  return 0;
}

void swkbdConfigMakePresetDefault(SwkbdConfig *c)  { if (c) c->password = 0; }
void swkbdConfigMakePresetPassword(SwkbdConfig *c) { if (c) c->password = 1; }
void swkbdConfigSetType(SwkbdConfig *c, int type)  { if (c) c->type = type; }

void swkbdConfigSetHeaderText(SwkbdConfig *c, const char *s) {
  if (c && s) strncpy(c->title, s, sizeof(c->title) - 1);
}
void swkbdConfigSetGuideText(SwkbdConfig *c, const char *s) {
  if (c && s && !c->title[0]) strncpy(c->title, s, sizeof(c->title) - 1);
}
void swkbdConfigSetInitialText(SwkbdConfig *c, const char *s) {
  if (c && s) strncpy(c->initial, s, sizeof(c->initial) - 1);
}
void swkbdConfigSetStringLenMax(SwkbdConfig *c, u32 n) {
  if (c) c->max_len = (n > 0 && n <= 128) ? n : 64;
}

Result swkbdShow(SwkbdConfig *c, char *out, size_t out_size) {
  if (!c || !out || out_size == 0)
    return -1;
  static SceWChar16 title_u16[128];
  static SceWChar16 init_u16[129];
  static SceWChar16 out_u16[SCE_IME_DIALOG_MAX_TEXT_LENGTH + 1];
  memset(title_u16, 0, sizeof title_u16);
  memset(init_u16, 0, sizeof init_u16);
  memset(out_u16, 0, sizeof out_u16);

  utf8_to_u16(c->title[0] ? c->title : "Enter Text", title_u16, 128);
  utf8_to_u16(c->initial, init_u16, 129);

  SceImeDialogParam param;
  sceImeDialogParamInit(&param);
  param.supportedLanguages = 0;
  param.languagesForced = SCE_FALSE;
  param.type = c->type == SwkbdType_QWERTY ? SCE_IME_TYPE_BASIC_LATIN : SCE_IME_TYPE_DEFAULT;
  param.option = 0;
  param.textBoxMode = c->password ? SCE_IME_DIALOG_TEXTBOX_MODE_PASSWORD : SCE_IME_DIALOG_TEXTBOX_MODE_DEFAULT;
  param.title = title_u16;
  param.maxTextLength = c->max_len ? c->max_len : 64;
  param.initialText = init_u16;
  param.inputTextBuffer = out_u16;

  g_vita_ime_active = 1;
  int rc = sceImeDialogInit(&param);
  if (rc < 0) {
    g_vita_ime_active = 0;
    debugPrintf("[ime] sceImeDialogInit failed: 0x%08x\n", rc);
    return rc;
  }

  while (sceImeDialogGetStatus() != SCE_COMMON_DIALOG_STATUS_FINISHED)
    sceKernelDelayThread(16000);

  SceImeDialogResult res;
  memset(&res, 0, sizeof res);
  sceImeDialogGetResult(&res);
  sceImeDialogTerm();
  g_vita_ime_active = 0;

  if (res.result == SCE_COMMON_DIALOG_RESULT_OK) {
    u16_to_utf8(out_u16, out, out_size);
    debugPrintf("[ime] ok: result=%d button=%d text='%s'\n", (int)res.result, (int)res.button, out);
    log_flush_ring();
    return 0;
  }
  debugPrintf("[ime] cancelled: result=%d button=%d\n", (int)res.result, (int)res.button);
  log_flush_ring();
  return -1;
}

void swkbdClose(SwkbdConfig *c) { (void)c; }
