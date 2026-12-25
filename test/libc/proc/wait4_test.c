/*-*- mode:c;indent-tabs-mode:nil;c-basic-offset:2;tab-width:8;coding:utf-8 -*-│
│ vi: set et ft=c ts=2 sts=2 sw=2 fenc=utf-8                               :vi │
╞══════════════════════════════════════════════════════════════════════════════╡
│ Copyright 2026 Justin Alexander Roberts Tunney                               │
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
#include "libc/calls/calls.h"
#include "libc/calls/struct/sigaction.h"
#include "libc/errno.h"
#include "libc/fmt/conv.h"
#include "libc/proc/posix_spawn.h"
#include "libc/runtime/runtime.h"
#include "libc/stdio/stdio.h"
#include "libc/str/str.h"
#include "libc/sysv/consts/sig.h"
#include "libc/sysv/consts/w.h"
#include "libc/testlib/testlib.h"
#include "libc/thread/thread.h"

// starts this program again, so it can exit after some milliseconds
static int Spawn(const char *millis) {
  int pid;
  char *prog = GetProgramExecutableName();
  char *args[] = {prog, "child", (char *)millis, 0};
  ASSERT_EQ(0, posix_spawn(&pid, prog, 0, 0, args, environ));
  return pid;
}

void SetUp(void) {
  if (__argc == 3 && !strcmp(__argv[1], "child")) {
    if (!strcmp(__argv[2], "nested")) {
      int ws;
      int pid = Spawn("0");
      if (waitpid(pid, &ws, 0) != pid)
        exit(1);
    } else {
      usleep(atoi(__argv[2]) * 1000);
    }
    exit(42);
  }
}

// the first child of each process must not be lost
TEST(waitpid, firstChildOfProcess) {
  for (int i = 0; i < 20; ++i) {
    int ws, pid = Spawn("nested");
    ASSERT_EQ(pid, waitpid(pid, &ws, 0));
    ASSERT_TRUE(WIFEXITED(ws));
    ASSERT_EQ(42, WEXITSTATUS(ws));
  }
}

static int child;

static void OnSig(int sig) {
}

static void *Waiter(void *arg) {
  int ws;
  ASSERT_SYS(EINTR, -1, waitpid(child, &ws, 0));
  return 0;
}

// a process still needs to become a zombie once nobody waits on it anymore
TEST(waitpid, interruptedThenNohang) {
  pthread_t th;
  int ws, rc = 0;
  struct sigaction oldsa, sa = {.sa_handler = OnSig};
  ASSERT_SYS(0, 0, sigaction(SIGUSR1, &sa, &oldsa));
  child = Spawn("1000");
  ASSERT_EQ(0, pthread_create(&th, 0, Waiter, 0));
  usleep(100000);
  // this makes the proc daemon look at the list of processes again
  int other = Spawn("0");
  ASSERT_EQ(other, waitpid(other, &ws, 0));
  usleep(100000);
  ASSERT_EQ(0, pthread_kill(th, SIGUSR1));
  ASSERT_EQ(0, pthread_join(th, 0));
  for (int i = 0; i < 100 && !rc; ++i) {
    rc = waitpid(child, &ws, WNOHANG);
    usleep(50000);
  }
  ASSERT_EQ(child, rc);
  ASSERT_EQ(42, WEXITSTATUS(ws));
  ASSERT_SYS(0, 0, sigaction(SIGUSR1, &oldsa, 0));
}
