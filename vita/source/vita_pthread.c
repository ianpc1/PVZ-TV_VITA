/* vita/source/vita_pthread.c -- Bionic pthread / mutex / cond / rwlock / sem / TLS
 * Implemented directly on native PS Vita kernel primitives (sceKernelCreateThread,
 * SceKernelLwMutexWork, SceKernelLwCondWork, sceKernelCreateSema) to avoid
 * pthread-embedded's 8 KB stacks and internal TLS dependencies.
 */
#include <errno.h>
#include <stdint.h>
#include <stdlib.h>
#include <string.h>
#include <time.h>
#include <psp2/kernel/error.h>
#include <psp2/kernel/threadmgr.h>

#include "bionic.h"
#include "bionic_pthread.h"
#include "dcr_time.h"
#include "util.h"

#define BMUTEX_MAGIC 0x4D545831u
#define BCOND_MAGIC  0x434E4431u
#define BRW_MAGIC    0x52574C31u
#define BSEM_MAGIC   0x53454D31u

#define B_ETIMEDOUT 110
#define B_EBUSY     16
#define B_EINVAL    22
#define B_EAGAIN    11
#define B_ENOMEM    12

extern int b_clock_gettime(int clk, struct b_timespec *tp);

typedef struct {
  uint32_t magic;
  SceKernelLwMutexWork m;
} VitaBMutex;

typedef struct {
  uint32_t magic;
  int created;
  VitaBMutex *bound_mtx;
  SceKernelLwCondWork c;
} VitaBCond;

typedef struct {
  uint32_t magic;
  SceKernelLwMutexWork m;
} VitaBRw;

typedef struct {
  uint32_t magic;
  SceUID uid;
} VitaBSem;

static Mutex g_init_lock;
static Mutex g_reg_lock;
static volatile int g_next_tid = 100;
static __thread BThread *t_self;
static BThread *g_threads;

__attribute__((weak)) uintptr_t port_thread_tag_for_new(void) { return 0; }
__attribute__((weak)) void port_thread_tag_enter(uintptr_t tag) { (void)tag; }

volatile Handle g_sample_want = 0;
volatile uint32_t g_sample_sp = 0, g_sample_lr = 0, g_sample_n = 0;

static BThread *alloc_bthread(void) {
  BThread *bt = calloc(1, sizeof *bt);
  if (!bt) return NULL;
  bt->magic = BTHREAD_MAGIC;
  bt->tid = __sync_fetch_and_add(&g_next_tid, 1);
  bt->handle = (Handle)sceKernelGetThreadId();
  mutexLock(&g_reg_lock);
  bt->next = g_threads;
  g_threads = bt;
  mutexUnlock(&g_reg_lock);
  return bt;
}

BThread *b_thread_self(void) {
  if (!t_self)
    t_self = alloc_bthread();
  return t_self;
}

BThread *b_thread_by_tid(int tid) {
  mutexLock(&g_reg_lock);
  BThread *p = g_threads;
  while (p && p->tid != tid) p = p->next;
  mutexUnlock(&g_reg_lock);
  return p;
}

void b_thread_foreach(void (*fn)(BThread *, void *), void *arg) {
  mutexLock(&g_reg_lock);
  for (BThread *p = g_threads; p; p = p->next) fn(p, arg);
  mutexUnlock(&g_reg_lock);
}
void b_thread_foreach_nolock(void (*fn)(BThread *, void *), void *arg) {
  for (BThread *p = g_threads; p; p = p->next) fn(p, arg);
}
void b_lock_words(uint32_t *reg, uint32_t *pause) {
  if (reg) *reg = 0;
  if (pause) *pause = 0;
}
int b_gettid(void) { return b_thread_self()->tid; }
void b_pause_lock(void) {}
void b_pause_unlock(void) {}
void dcr_pthread_selftest(void) {}

/* ---- Thread creation (native Vita kernel threads, 320 KB stack) ---- */
#define PVZ_THR_STACK_SIZE (320 * 1024)
typedef struct {
  BThread *bt;
  void *(*start)(void *);
  void *arg;
  uintptr_t tag;
} StartWrap;

static int vita_thread_trampoline(SceSize args, void *argp) {
  (void)args;
  StartWrap *w = *(StartWrap **)argp;
  BThread *bt = w->bt;
  void *(*fn)(void *) = w->start;
  void *arg = w->arg;
  uintptr_t tag = w->tag;
  free(w);
  bt->handle = (Handle)sceKernelGetThreadId();
  t_self = bt;
  port_thread_tag_enter(tag);
  void *ret = fn(arg);
  bt->ret = ret;
  bt->finished = 1;
  return 0;
}

int b_pthread_create_on(b_pthread_t *out, const b_pthread_attr_t *attr, void *(*start)(void *),
                        void *arg, int prio, int core) {
  (void)attr; (void)prio; (void)core;
  BThread *bt = alloc_bthread();
  StartWrap *w = calloc(1, sizeof *w);
  if (!bt || !w) { free(w); return B_ENOMEM; }
  bt->owned = 1;
  bt->start = start;
  bt->arg = arg;
  w->bt = bt;
  w->start = start;
  w->arg = arg;
  w->tag = port_thread_tag_for_new();

  /* Allow the Vita kernel scheduler to spread threads across all 3 user cores
   * (Core 0: render/UI, Core 1: LoadingThread, Core 2: audio/net) instead of
   * round-robin single-core pinning that collided LoadingThread with render on Core 0. */
  SceUID uid = sceKernelCreateThread("pvz_thr", vita_thread_trampoline, 0x10000100,
                                     PVZ_THR_STACK_SIZE, 0, SCE_KERNEL_CPU_MASK_USER_ALL, NULL);
  if (uid < 0) {
    free(w);
    return B_EAGAIN;
  }
  bt->thr.uid = uid;
  int rc = sceKernelStartThread(uid, sizeof(StartWrap *), &w);
  if (rc < 0) {
    sceKernelDeleteThread(uid);
    free(w);
    return B_EAGAIN;
  }
  if (out) *out = (b_pthread_t)(uintptr_t)bt;
  return 0;
}

int b_pthread_create(b_pthread_t *out, const b_pthread_attr_t *attr,
                     void *(*start)(void *), void *arg) {
  return b_pthread_create_on(out, attr, start, arg, 0, -1);
}

int b_pthread_join(b_pthread_t t, void **ret) {
  BThread *bt = (BThread *)(uintptr_t)t;
  if (!bt || bt->magic != BTHREAD_MAGIC) return B_EINVAL;
  int stat = 0;
  sceKernelWaitThreadEnd(bt->thr.uid, &stat, NULL);
  sceKernelDeleteThread(bt->thr.uid);
  if (ret) *ret = bt->ret;
  return 0;
}

int b_pthread_detach(b_pthread_t t) {
  BThread *bt = (BThread *)(uintptr_t)t;
  if (!bt || bt->magic != BTHREAD_MAGIC) return B_EINVAL;
  bt->detached = 1;
  return 0;
}

b_pthread_t b_pthread_self(void) { return (b_pthread_t)(uintptr_t)b_thread_self(); }
int b_pthread_equal(b_pthread_t a, b_pthread_t b) { return a == b; }
void b_pthread_exit(void *ret) {
  BThread *bt = b_thread_self();
  bt->ret = ret;
  bt->finished = 1;
  sceKernelExitThread(0);
}
int b_pthread_setname_np(b_pthread_t t, const char *name) {
  BThread *bt = (BThread *)(uintptr_t)t;
  if (bt && bt->magic == BTHREAD_MAGIC && name)
    strncpy(bt->name, name, sizeof(bt->name) - 1);
  return 0;
}
int b_sched_yield(void) { sceKernelDelayThread(0); return 0; }

/* ---- Attributes ---- */
int b_pthread_attr_init(b_pthread_attr_t *a) { if (a) memset(a, 0, sizeof *a); return 0; }
int b_pthread_attr_destroy(b_pthread_attr_t *a) { (void)a; return 0; }
int b_pthread_attr_setdetachstate(b_pthread_attr_t *a, int s) { (void)a; (void)s; return 0; }
int b_pthread_attr_setstacksize(b_pthread_attr_t *a, size_t sz) { (void)a; (void)sz; return 0; }
int b_pthread_attr_getstacksize(const b_pthread_attr_t *a, size_t *sz) { (void)a; if (sz) *sz = PVZ_THR_STACK_SIZE; return 0; }
int b_pthread_attr_setschedpolicy(b_pthread_attr_t *a, int p) { (void)a; (void)p; return 0; }
int b_pthread_attr_getschedpolicy(const b_pthread_attr_t *a, int *p) { (void)a; if (p) *p = 0; return 0; }
int b_pthread_attr_setschedparam(b_pthread_attr_t *a, const void *p) { (void)a; (void)p; return 0; }
int b_pthread_attr_getschedparam(const b_pthread_attr_t *a, void *p) { (void)a; if (p) memset(p, 0, sizeof(int)); return 0; }
int b_sched_get_priority_max(int policy) { (void)policy; return 99; }
int b_sched_get_priority_min(int policy) { (void)policy; return 1; }
int b_pthread_getattr_np(b_pthread_t t, b_pthread_attr_t *a) { (void)t; return b_pthread_attr_init(a); }
int b_pthread_attr_getstack(const b_pthread_attr_t *a, void **addr, size_t *sz) {
  (void)a; if (addr) *addr = NULL; if (sz) *sz = PVZ_THR_STACK_SIZE; return 0;
}

/* ---- Mutex (SceKernelLwMutexWork) ---- */
static VitaBMutex *get_mutex(b_pthread_mutex_t *m) {
  if (!m) return NULL;
  uintptr_t v = (uintptr_t)m->value;
  if (v > 0x10000u) {
    VitaBMutex *bm = (VitaBMutex *)v;
    if (bm->magic == BMUTEX_MAGIC)
      return bm;
  }
  mutexLock(&g_init_lock);
  v = (uintptr_t)m->value;
  if (v > 0x10000u && ((VitaBMutex *)v)->magic == BMUTEX_MAGIC) {
    mutexUnlock(&g_init_lock);
    return (VitaBMutex *)v;
  }
  VitaBMutex *bm = calloc(1, sizeof *bm);
  if (!bm) {
    mutexUnlock(&g_init_lock);
    return NULL;
  }
  bm->magic = BMUTEX_MAGIC;
  /* Bionic PTHREAD_RECURSIVE_MUTEX_INITIALIZER = 0x4000 */
  unsigned attr = (v == 0x4000u) ? SCE_KERNEL_MUTEX_ATTR_RECURSIVE : 0;
  sceKernelCreateLwMutex(&bm->m, "pvz_bm", attr, 0, NULL);
  m->value = (int32_t)(uintptr_t)bm;
  mutexUnlock(&g_init_lock);
  return bm;
}

int b_pthread_mutexattr_init(b_pthread_mutexattr_t *a) { if (a) *a = 0; return 0; }
int b_pthread_mutexattr_destroy(b_pthread_mutexattr_t *a) { (void)a; return 0; }
int b_pthread_mutexattr_settype(b_pthread_mutexattr_t *a, int t) { if (a) *a = t; return 0; }

int b_pthread_mutex_init(b_pthread_mutex_t *m, const b_pthread_mutexattr_t *a) {
  if (!m) return B_EINVAL;
  VitaBMutex *bm = calloc(1, sizeof *bm);
  if (!bm) return B_ENOMEM;
  bm->magic = BMUTEX_MAGIC;
  unsigned attr = (a && *a == 1 /* Bionic PTHREAD_MUTEX_RECURSIVE */)
                      ? SCE_KERNEL_MUTEX_ATTR_RECURSIVE : 0;
  sceKernelCreateLwMutex(&bm->m, "pvz_bm", attr, 0, NULL);
  m->value = (int32_t)(uintptr_t)bm;
  return 0;
}
int b_pthread_mutex_destroy(b_pthread_mutex_t *m) {
  if (!m) return B_EINVAL;
  uintptr_t v = (uintptr_t)m->value;
  if (v > 0x10000u && ((VitaBMutex *)v)->magic == BMUTEX_MAGIC) {
    VitaBMutex *bm = (VitaBMutex *)v;
    bm->magic = 0;
    sceKernelDeleteLwMutex(&bm->m);
    free(bm);
  }
  m->value = 0;
  return 0;
}
int b_pthread_mutex_lock(b_pthread_mutex_t *m) {
  VitaBMutex *bm = get_mutex(m);
  return bm && sceKernelLockLwMutex(&bm->m, 1, NULL) == 0 ? 0 : B_EINVAL;
}
int b_pthread_mutex_trylock(b_pthread_mutex_t *m) {
  VitaBMutex *bm = get_mutex(m);
  return bm && sceKernelTryLockLwMutex(&bm->m, 1) == 0 ? 0 : B_EBUSY;
}
int b_pthread_mutex_unlock(b_pthread_mutex_t *m) {
  VitaBMutex *bm = get_mutex(m);
  return bm && sceKernelUnlockLwMutex(&bm->m, 1) == 0 ? 0 : B_EINVAL;
}

/* ---- Condvar (SceKernelLwCondWork) ---- */
static VitaBCond *get_cond(b_pthread_cond_t *c) {
  if (!c) return NULL;
  uintptr_t v = (uintptr_t)c->value;
  if (v > 0x10000u && ((VitaBCond *)v)->magic == BCOND_MAGIC)
    return (VitaBCond *)v;
  mutexLock(&g_init_lock);
  v = (uintptr_t)c->value;
  if (v > 0x10000u && ((VitaBCond *)v)->magic == BCOND_MAGIC) {
    mutexUnlock(&g_init_lock);
    return (VitaBCond *)v;
  }
  VitaBCond *bc = calloc(1, sizeof *bc);
  bc->magic = BCOND_MAGIC;
  c->value = (int32_t)(uintptr_t)bc;
  mutexUnlock(&g_init_lock);
  return bc;
}

static void ensure_cond_bound(VitaBCond *bc, VitaBMutex *bm) {
  if (bc->created && bc->bound_mtx == bm)
    return;
  mutexLock(&g_init_lock);
  if (!bc->created) {
    sceKernelCreateLwCond(&bc->c, "pvz_bc", 0, &bm->m, NULL);
    bc->bound_mtx = bm;
    bc->created = 1;
  }
  mutexUnlock(&g_init_lock);
}

int b_pthread_condattr_init(void *a) { (void)a; return 0; }
int b_pthread_condattr_destroy(void *a) { (void)a; return 0; }
int b_pthread_condattr_setclock(void *a, int clk) { (void)a; (void)clk; return 0; }
int b_pthread_cond_init(b_pthread_cond_t *c, const void *a) {
  (void)a;
  if (!c) return B_EINVAL;
  c->value = 0;
  get_cond(c);
  return 0;
}
int b_pthread_cond_destroy(b_pthread_cond_t *c) {
  if (!c) return B_EINVAL;
  uintptr_t v = (uintptr_t)c->value;
  if (v > 0x10000u && ((VitaBCond *)v)->magic == BCOND_MAGIC) {
    VitaBCond *bc = (VitaBCond *)v;
    bc->magic = 0;
    if (bc->created) sceKernelDeleteLwCond(&bc->c);
    free(bc);
  }
  c->value = 0;
  return 0;
}
int b_pthread_cond_wait(b_pthread_cond_t *c, b_pthread_mutex_t *m) {
  VitaBCond *bc = get_cond(c);
  VitaBMutex *bm = get_mutex(m);
  if (!bc || !bm) return B_EINVAL;
  ensure_cond_bound(bc, bm);
  int rc = sceKernelWaitLwCond(&bc->c, NULL);
  return rc == 0 ? 0 : B_EINVAL;
}

static int cond_timedwait_impl(b_pthread_cond_t *c, b_pthread_mutex_t *m,
                               const struct b_timespec *abstime, int monotonic) {
  VitaBCond *bc = get_cond(c);
  VitaBMutex *bm = get_mutex(m);
  if (!bc || !bm) return B_EINVAL;
  ensure_cond_bound(bc, bm);
  if (!abstime) {
    int rc = sceKernelWaitLwCond(&bc->c, NULL);
    return rc == 0 ? 0 : B_EINVAL;
  }
  struct b_timespec now;
  b_clock_gettime(monotonic ? 1 /* CLOCK_MONOTONIC */ : 0 /* CLOCK_REALTIME */, &now);
  int64_t diff_ns = ((int64_t)abstime->tv_sec - (int64_t)now.tv_sec) * 1000000000ll +
                    ((int64_t)abstime->tv_nsec - (int64_t)now.tv_nsec);
  if (diff_ns <= 0)
    return B_ETIMEDOUT;
  SceUInt timeout_us = (diff_ns > 60000000000ll) ? 60000000u : (SceUInt)((diff_ns + 999) / 1000);
  if (timeout_us == 0) timeout_us = 1;
  int rc = sceKernelWaitLwCond(&bc->c, &timeout_us);
  if (rc == 0) return 0;
  if ((uint32_t)rc == (uint32_t)SCE_KERNEL_ERROR_WAIT_TIMEOUT) return B_ETIMEDOUT;
  return B_EINVAL;
}

int b_pthread_cond_timedwait(b_pthread_cond_t *c, b_pthread_mutex_t *m, const struct b_timespec *abstime) {
  return cond_timedwait_impl(c, m, abstime, 0);
}
int b_pthread_cond_timedwait_monotonic_np(b_pthread_cond_t *c, b_pthread_mutex_t *m,
                                          const struct b_timespec *abstime) {
  return cond_timedwait_impl(c, m, abstime, 1);
}
int b_pthread_cond_signal(b_pthread_cond_t *c) {
  VitaBCond *bc = get_cond(c);
  if (bc && bc->created) sceKernelSignalLwCond(&bc->c);
  return 0;
}
int b_pthread_cond_broadcast(b_pthread_cond_t *c) {
  VitaBCond *bc = get_cond(c);
  if (bc && bc->created) sceKernelSignalLwCondAll(&bc->c);
  return 0;
}

/* ---- pthread_once ---- */
int b_pthread_once(int32_t *once, void (*fn)(void)) {
  if (!once || !fn) return B_EINVAL;
  if (*once == 2) return 0;
  mutexLock(&g_init_lock);
  if (*once == 0) {
    *once = 1;
    mutexUnlock(&g_init_lock);
    fn();
    *once = 2;
  } else {
    mutexUnlock(&g_init_lock);
  }
  return 0;
}

/* ---- TLS keys ---- */
static volatile int g_next_key = 1;
static void (*g_key_dtors[256])(void *);

int b_pthread_key_create(int32_t *key, void (*dtor)(void *)) {
  int k = __sync_fetch_and_add(&g_next_key, 1);
  if (k >= 256) return B_EAGAIN;
  g_key_dtors[k] = dtor;
  if (key) *key = k;
  return 0;
}
int b_pthread_key_delete(int32_t key) {
  if (key > 0 && key < 256) g_key_dtors[key] = NULL;
  return 0;
}
void *b_pthread_getspecific(int32_t key) {
  if (key <= 0 || key >= 256) return NULL;
  return b_thread_self()->keys[key];
}
int b_pthread_setspecific(int32_t key, const void *val) {
  if (key <= 0 || key >= 256) return B_EINVAL;
  b_thread_self()->keys[key] = (void *)val;
  return 0;
}

/* ---- rwlock (backed by recursive SceKernelLwMutexWork) ---- */
static VitaBRw *get_rw(void *p) {
  uintptr_t *slot = (uintptr_t *)p;
  if (*slot > 0x10000u && ((VitaBRw *)(*slot))->magic == BRW_MAGIC)
    return (VitaBRw *)(*slot);
  mutexLock(&g_init_lock);
  if (*slot <= 0x10000u || ((VitaBRw *)(*slot))->magic != BRW_MAGIC) {
    VitaBRw *rw = calloc(1, sizeof *rw);
    rw->magic = BRW_MAGIC;
    sceKernelCreateLwMutex(&rw->m, "pvz_rw", SCE_KERNEL_MUTEX_ATTR_RECURSIVE, 0, NULL);
    *slot = (uintptr_t)rw;
  }
  mutexUnlock(&g_init_lock);
  return (VitaBRw *)(*slot);
}
int b_pthread_rwlock_init(void *rw, const void *a) { (void)a; *(uintptr_t *)rw = 0; get_rw(rw); return 0; }
int b_pthread_rwlock_destroy(void *rw) {
  uintptr_t *slot = (uintptr_t *)rw;
  if (*slot > 0x10000u && ((VitaBRw *)(*slot))->magic == BRW_MAGIC) {
    VitaBRw *r = (VitaBRw *)(*slot);
    r->magic = 0;
    sceKernelDeleteLwMutex(&r->m);
    free(r);
  }
  *slot = 0;
  return 0;
}
int b_pthread_rwlock_rdlock(void *rw) { sceKernelLockLwMutex(&get_rw(rw)->m, 1, NULL); return 0; }
int b_pthread_rwlock_wrlock(void *rw) { sceKernelLockLwMutex(&get_rw(rw)->m, 1, NULL); return 0; }
int b_pthread_rwlock_unlock(void *rw) { sceKernelUnlockLwMutex(&get_rw(rw)->m, 1); return 0; }

/* ---- semaphores (sceKernelCreateSema) ---- */
int b_sem_init(void *sem, int pshared, unsigned value) {
  (void)pshared;
  VitaBSem *bs = calloc(1, sizeof *bs);
  bs->magic = BSEM_MAGIC;
  bs->uid = sceKernelCreateSema("pvz_sem", 0, (int)value, 0x7FFFFFFF, NULL);
  *(uintptr_t *)sem = (uintptr_t)bs;
  return 0;
}
int b_sem_destroy(void *sem) {
  VitaBSem *bs = (VitaBSem *)(*(uintptr_t *)sem);
  if (bs && bs->magic == BSEM_MAGIC) {
    bs->magic = 0;
    if (bs->uid >= 0) sceKernelDeleteSema(bs->uid);
    free(bs);
  }
  *(uintptr_t *)sem = 0;
  return 0;
}
int b_sem_wait(void *sem) {
  VitaBSem *bs = (VitaBSem *)(*(uintptr_t *)sem);
  return bs && sceKernelWaitSema(bs->uid, 1, NULL) == 0 ? 0 : -1;
}
int b_sem_trywait(void *sem) {
  VitaBSem *bs = (VitaBSem *)(*(uintptr_t *)sem);
  return bs && sceKernelPollSema(bs->uid, 1) == 0 ? 0 : -1;
}
int b_sem_post(void *sem) {
  VitaBSem *bs = (VitaBSem *)(*(uintptr_t *)sem);
  return bs && sceKernelSignalSema(bs->uid, 1) == 0 ? 0 : -1;
}
int b_sem_getvalue(void *sem, int *v) {
  VitaBSem *bs = (VitaBSem *)(*(uintptr_t *)sem);
  if (!bs || !v) return -1;
  SceKernelSemaInfo info;
  info.size = sizeof info;
  if (sceKernelGetSemaInfo(bs->uid, &info) < 0) return -1;
  *v = info.currentCount;
  return 0;
}

/* ---- futex stub ---- */
int dcr_futex_wait(volatile uint32_t *addr, uint32_t val, s64 timeout_ns) {
  if (*addr != val) return -B_EAGAIN;
  sceKernelDelayThread(timeout_ns > 0 && timeout_ns < 5000000 ? (SceUInt)(timeout_ns / 1000) : 1000);
  return 0;
}
int dcr_futex_wake(volatile uint32_t *addr, int count) { (void)addr; (void)count; return 0; }
