/*-*- mode:c;indent-tabs-mode:nil;c-basic-offset:2;tab-width:8;coding:utf-8 -*-│
│ vi: set et ft=c ts=2 sts=2 sw=2 fenc=utf-8                               :vi │
╞══════════════════════════════════════════════════════════════════════════════╡
│ Copyright 2026 Sơn Trần-Nguyễn                                               │
│                                                                              │
│ Permission to use, copy, modify, and/or distribute this software for         │
│ any purpose with or without fee is hereby granted, provided that the         │
│ above copyright notice and this permission notice appear in all copies.      │
│                                                                              │
│ THE SOFTWARE IS PROVIDED "AS IS" AND THE AUTHOR DISCLAIMS ALL                │
│ WARRANTIES WITH REGARD TO THIS SOFTWARE INCLUDING ALL IMPLIED                │
│ WARRANTIES OF MERCHANTABILITY AND FITNESS. IN NO EVENT SHALL THE             │
│ AUTHOR BE LIABLE FOR ANY SPECIAL, DIRECT, INDIRECT, OR CONSEQUENTIAL         │
│ DAMAGES OR ANY DAMAGES WHATSOEVER RESULTING FROM LOSS OF USE, DATA OR        │
│ PROFITS, WHETHER IN AN ACTION OF CONTRACT, NEGLIGENCE OR OTHER               │
│ TORTIOUS ACTION, ARISING OUT OF OR IN CONNECTION WITH THE USE OR             │
│ PERFORMANCE OF THIS SOFTWARE.                                                │
╚─────────────────────────────────────────────────────────────────────────────*/
#include "libc/atomic.h"
#include "libc/intrin/atomic.h"
#include "libc/mem/mem.h"
#include "libc/str/str.h"
#include "libc/testlib/testlib.h"
#include "libc/thread/thread.h"

#define ITERATIONS 50000

struct Job {
  pthread_mutex_t mutex;
  pthread_cond_t cond;
  bool done;
};

static _Atomic(struct Job *) g_job;
static struct Job g_quit;

static void *Worker(void *arg) {
  struct Job *job;
  while ((job = atomic_exchange(&g_job, 0)) != &g_quit) {
    if (job) {
      pthread_mutex_lock(&job->mutex);
      job->done = true;
      pthread_cond_signal(&job->cond);
      pthread_mutex_unlock(&job->mutex);
    } else {
      pthread_yield_np();
    }
  }
  return 0;
}

// "It shall be safe to destroy an initialized mutex that is unlocked."
//                                              ──Quoth POSIX.1-2024
TEST(pthread_mutex_unlock, doesntTouchMutexAfterReleasingIt) {
  pthread_t th;
  int touched = 0;
  struct Job *jobs;
  static struct Job junk;
  memset(&junk, 0x55, sizeof(junk));
  ASSERT_NE(NULL, (jobs = calloc(ITERATIONS, sizeof(struct Job))));
  ASSERT_EQ(0, pthread_create(&th, 0, Worker, 0));
  for (int i = 0; i < ITERATIONS; ++i) {
    struct Job *job = jobs + i;
    pthread_mutex_init(&job->mutex, 0);
    pthread_cond_init(&job->cond, 0);
    pthread_mutex_lock(&job->mutex);
    atomic_store(&g_job, job);
    while (!job->done)
      pthread_cond_wait(&job->cond, &job->mutex);
    pthread_mutex_unlock(&job->mutex);
    pthread_mutex_destroy(&job->mutex);
    pthread_cond_destroy(&job->cond);
    memcpy(job, &junk, sizeof(junk));  // reuse the memory
  }
  atomic_store(&g_job, &g_quit);
  ASSERT_EQ(0, pthread_join(th, 0));
  for (int i = 0; i < ITERATIONS; ++i)
    touched += !!memcmp(jobs + i, &junk, sizeof(junk));
  ASSERT_EQ(0, touched);
  free(jobs);
}
