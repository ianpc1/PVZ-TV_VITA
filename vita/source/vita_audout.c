/* vita/source/vita_audout.c -- rt_audout.h over PS Vita sceAudioOut (native 44100 Hz, double-buffered) */
#include <psp2/audioout.h>
#include <psp2/kernel/threadmgr.h>
#include <string.h>
#include <switch.h>

#include "rt_audout.h"
#include "util.h"

#define VITA_AUDIO_RATE 44100

static int g_port = -1;
static volatile int g_cancel;
static volatile int g_paused;
static RtAudoutStats g_stats;
static Mutex g_lock;
static int16_t g_dma_buf[2][RT_AUDOUT_FRAMES * 2] __attribute__((aligned(64)));
static int g_dma_idx;

int rt_audout_open(void) {
  mutexLock(&g_lock);
  if (g_port >= 0) {
    mutexUnlock(&g_lock);
    return 0;
  }
  g_port = sceAudioOutOpenPort(SCE_AUDIO_OUT_PORT_TYPE_BGM, RT_AUDOUT_FRAMES,
                               VITA_AUDIO_RATE, SCE_AUDIO_OUT_MODE_STEREO);
  if (g_port < 0) {
    g_port = sceAudioOutOpenPort(SCE_AUDIO_OUT_PORT_TYPE_MAIN, RT_AUDOUT_FRAMES,
                                 VITA_AUDIO_RATE, SCE_AUDIO_OUT_MODE_STEREO);
  }
  if (g_port >= 0) {
    int vol[2] = {SCE_AUDIO_VOLUME_0DB, SCE_AUDIO_VOLUME_0DB};
    sceAudioOutSetVolume(g_port, SCE_AUDIO_VOLUME_FLAG_L_CH | SCE_AUDIO_VOLUME_FLAG_R_CH, vol);
    debugPrintf("[audio] sceAudioOutOpenPort ok (port=%d, %d Hz, %d frames)\n",
                g_port, VITA_AUDIO_RATE, RT_AUDOUT_FRAMES);
  } else {
    debugPrintf("[audio] sceAudioOutOpenPort failed: 0x%08x\n", g_port);
  }
  mutexUnlock(&g_lock);
  return g_port >= 0 ? 0 : -1;
}

unsigned rt_audout_rate(void) { return VITA_AUDIO_RATE; }

int rt_audout_submit(const int16_t *frames) {
  if (g_paused) {
    sceKernelDelayThread(16000);
    return 0;
  }
  if (g_port < 0 || g_cancel || !frames) {
    g_stats.dropped++;
    return -1;
  }
  int16_t *dst = g_dma_buf[g_dma_idx];
  g_dma_idx ^= 1;
  memcpy(dst, frames, RT_AUDOUT_FRAMES * 2 * sizeof(int16_t));
  int rc = sceAudioOutOutput(g_port, dst);
  if (rc < 0) {
    g_stats.append_fails++;
    return -1;
  }
  g_stats.submits++;
  return 0;
}

void rt_audout_cancel(int on) { g_cancel = on; }

void rt_audout_close(void) {
  mutexLock(&g_lock);
  if (g_port >= 0) {
    sceAudioOutReleasePort(g_port);
    g_port = -1;
  }
  mutexUnlock(&g_lock);
}

void rt_audout_selftest(void) {}
void rt_audout_stats(RtAudoutStats *out) { if (out) *out = g_stats; }
int rt_audout_pump_start(rt_audout_fill_fn fill, void *ud, int prio, int core) {
  (void)fill; (void)ud; (void)prio; (void)core;
  return -1;
}
void rt_audout_pause(int paused) { g_paused = paused; }
void rt_audout_pump_stop(void) {}
unsigned long rt_audout_pump_blocks(void) { return 0; }
void port_audio_selftest(void) {}
