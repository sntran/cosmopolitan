/*-*- mode:c;indent-tabs-mode:nil;c-basic-offset:2;tab-width:8;coding:utf-8 -*-│
│ vi: set et ft=c ts=2 sts=2 sw=2 fenc=utf-8                               :vi │
╞══════════════════════════════════════════════════════════════════════════════╡
│ Copyright 2021 Justine Alexandra Roberts Tunney                              │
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
#include "libc/sock/select.h"
#include "libc/calls/calls.h"
#include "libc/calls/pledge.h"
#include "libc/calls/struct/sigaction.h"
#include "libc/calls/struct/sigset.h"
#include "libc/calls/struct/timeval.h"
#include "libc/dce.h"
#include "libc/errno.h"
#include "libc/runtime/runtime.h"
#include "libc/sock/sock.h"
#include "libc/sock/struct/sockaddr.h"
#include "libc/sysv/consts/af.h"
#include "libc/sysv/consts/inaddr.h"
#include "libc/sysv/consts/ipproto.h"
#include "libc/sysv/consts/sig.h"
#include "libc/sysv/consts/sock.h"
#include "libc/testlib/testlib.h"
#include "libc/time.h"

bool gotsig;

void SetUpOnce(void) {
  __pledge_mode = PLEDGE_PENALTY_KILL_PROCESS | PLEDGE_STDERR_LOGGING;
  ASSERT_SYS(0, 0, pledge("stdio inet", 0));
}

void SetUp(void) {
  gotsig = false;
}

void OnSig(int sig) {
  gotsig = true;
}

TEST(select, allZero1) {
  sigset_t set, old;
  struct sigaction oldss;
  struct sigaction sa = {.sa_handler = OnSig};
  ASSERT_SYS(0, 0, sigaction(SIGQUIT, &sa, &oldss));
  ASSERT_SYS(0, 0, sigfillset(&set));
  ASSERT_SYS(0, 0, sigprocmask(SIG_SETMASK, &set, &old));
  EXPECT_SYS(0, 0, kill(getpid(), SIGQUIT));
  EXPECT_SYS(EINTR, -1, pselect(0, 0, 0, 0, 0, &old));
  EXPECT_TRUE(gotsig);
  EXPECT_SYS(0, 0, sigprocmask(SIG_SETMASK, &old, 0));
  EXPECT_SYS(0, 0, sigaction(SIGQUIT, &oldss, 0));
}

TEST(select, pipe_hasInputFromSameProcess) {
  fd_set rfds;
  char buf[2];
  int pipefds[2];
  struct timeval tv = {.tv_usec = 100 * 1000};
  EXPECT_SYS(0, 0, pipe(pipefds));
  FD_ZERO(&rfds);
  FD_SET(pipefds[0], &rfds);
  EXPECT_SYS(0, 2, write(pipefds[1], "hi", 2));
  EXPECT_SYS(0, 1, select(pipefds[0] + 1, &rfds, 0, 0, &tv));
  EXPECT_TRUE(FD_ISSET(pipefds[0], &rfds));
  EXPECT_SYS(0, 2, read(pipefds[0], buf, 2));
  EXPECT_SYS(0, 0, select(pipefds[0] + 1, &rfds, 0, 0, &tv));
  EXPECT_TRUE(!FD_ISSET(pipefds[0], &rfds));
  EXPECT_SYS(0, 0, close(pipefds[0]));
  EXPECT_SYS(0, 0, close(pipefds[1]));
}

TEST(select, badfd) {
  fd_set fds;
  FD_ZERO(&fds);
  FD_SET(3, &fds);
  EXPECT_SYS(EBADF, -1, select(4, &fds, 0, 0, 0));
}

TEST(select, refusedConnect_isReportedToWriteSet) {
  // get a port on which nothing is listening
  uint32_t len = sizeof(struct sockaddr_in);
  struct sockaddr_in addr = {AF_INET, 0, {htonl(INADDR_LOOPBACK)}};
  ASSERT_SYS(0, 3, socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
  ASSERT_SYS(0, 0, bind(3, (struct sockaddr *)&addr, sizeof(addr)));
  ASSERT_SYS(0, 0, getsockname(3, (struct sockaddr *)&addr, &len));
  ASSERT_SYS(0, 4, socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK, IPPROTO_TCP));
  ASSERT_EQ(-1, connect(4, (struct sockaddr *)&addr, sizeof(addr)));
  if (errno == EINPROGRESS) {
    errno = 0;
    fd_set wfds;
    struct timeval tv = {.tv_sec = 30};
    FD_ZERO(&wfds);
    FD_SET(4, &wfds);
    EXPECT_SYS(0, 1, select(5, 0, &wfds, 0, &tv));
    EXPECT_TRUE(FD_ISSET(4, &wfds));
  } else {
    EXPECT_EQ(ECONNREFUSED, errno);
    errno = 0;
  }
  ASSERT_SYS(0, 0, close(4));
  ASSERT_SYS(0, 0, close(3));
}

TEST(select, hangup_isOnlyReportedToSetThatAsked) {
  uint32_t len = sizeof(struct sockaddr_in);
  struct sockaddr_in addr = {AF_INET, 0, {htonl(INADDR_LOOPBACK)}};
  ASSERT_SYS(0, 3, socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
  ASSERT_SYS(0, 0, bind(3, (struct sockaddr *)&addr, sizeof(addr)));
  ASSERT_SYS(0, 0, getsockname(3, (struct sockaddr *)&addr, &len));
  ASSERT_SYS(0, 0, listen(3, 1));
  ASSERT_SYS(0, 4, socket(AF_INET, SOCK_STREAM, IPPROTO_TCP));
  ASSERT_SYS(0, 0, connect(4, (struct sockaddr *)&addr, sizeof(addr)));
  ASSERT_SYS(0, 5, accept(3, 0, 0));

  ASSERT_SYS(0, 0, close(5));

  // wait for hangup to arrive
  fd_set rfds, wfds;
  struct timeval tv = {.tv_sec = 30};
  FD_ZERO(&rfds);
  FD_SET(4, &rfds);
  ASSERT_SYS(0, 1, select(5, &rfds, 0, 0, &tv));

  FD_ZERO(&rfds);
  FD_ZERO(&wfds);
  FD_SET(4, &wfds);
  EXPECT_SYS(0, 1, select(5, &rfds, &wfds, 0, &tv));
  EXPECT_FALSE(FD_ISSET(4, &rfds));
  EXPECT_TRUE(FD_ISSET(4, &wfds));
  ASSERT_SYS(0, 0, close(4));
  ASSERT_SYS(0, 0, close(3));
}

#if 0  // flaky
TEST(select, testSleep) {
  int64_t e;
  long double n;
  struct timeval t = {0, 2000};
  n = nowl();
  EXPECT_SYS(0, 0, select(0, 0, 0, 0, &t));
  e = (nowl() - n) * 1e6;
  EXPECT_GT(e, 1000);
  if (IsLinux()) {
    EXPECT_EQ(0, t.tv_sec);
    EXPECT_EQ(0, t.tv_usec);
  }
}
#endif
