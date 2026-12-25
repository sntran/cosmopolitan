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
#include "libc/calls/calls.h"
#include "libc/dce.h"
#include "libc/errno.h"
#include "libc/sock/sock.h"
#include "libc/sock/struct/pollfd.h"
#include "libc/sock/struct/sockaddr.h"
#include "libc/sysv/consts/af.h"
#include "libc/sysv/consts/ipproto.h"
#include "libc/sysv/consts/poll.h"
#include "libc/sysv/consts/so.h"
#include "libc/sysv/consts/sock.h"
#include "libc/sysv/consts/sol.h"
#include "libc/testlib/testlib.h"

TEST(getsockopt, connectRefused_reportsLinuxErrno) {
  int fd, err = -1;
  uint32_t len = sizeof(err);
  uint32_t addrsize = sizeof(struct sockaddr_in);
  struct sockaddr_in addr = {
      .sin_family = AF_INET,
      .sin_addr.s_addr = htonl(0x7f000001),
  };

  // find a port that nobody listens on
  ASSERT_NE(-1, (fd = socket(AF_INET, SOCK_STREAM, IPPROTO_TCP)));
  ASSERT_SYS(0, 0, bind(fd, (struct sockaddr *)&addr, sizeof(addr)));
  ASSERT_SYS(0, 0, getsockname(fd, (struct sockaddr *)&addr, &addrsize));
  ASSERT_SYS(0, 0, close(fd));

  // connect() normally says it's in progress, but posix lets it fail here
  ASSERT_NE(-1, (fd = socket(AF_INET, SOCK_STREAM | SOCK_NONBLOCK, 0)));
  int rc = connect(fd, (struct sockaddr *)&addr, sizeof(addr));
  int e = errno;
  errno = 0;
  ASSERT_EQ(-1, rc);
  if (e == EINPROGRESS) {
    struct pollfd pfd = {fd, POLLOUT};
    ASSERT_SYS(0, 1, poll(&pfd, 1, -1));
    ASSERT_SYS(0, 0, getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len));
    ASSERT_EQ(sizeof(err), len);
    ASSERT_EQ(ECONNREFUSED, err);
    // unix kernels clear the error once it's been read
    if (!IsWindows()) {
      ASSERT_SYS(0, 0, getsockopt(fd, SOL_SOCKET, SO_ERROR, &err, &len));
      ASSERT_EQ(0, err);
    }
  } else {
    ASSERT_EQ(ECONNREFUSED, e);
  }
  ASSERT_SYS(0, 0, close(fd));
}
