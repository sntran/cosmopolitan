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
#include "libc/calls/landlock.h"
#include "libc/dce.h"
#include "libc/runtime/runtime.h"
#include "libc/sock/ifaddrs.h"
#include "libc/testlib/subprocess.h"
#include "libc/testlib/testlib.h"

TEST(getifaddrs, test) {
  struct ifaddrs *ifa;
  ASSERT_SYS(0, 0, getifaddrs(&ifa));
  freeifaddrs(ifa);
}

// a kernel without ipv6 support doesn't have /proc/net/if_inet6
TEST(getifaddrs, worksWithoutProc) {
  if (!IsLinux())
    return;
  if (landlock_create_ruleset(0, 0, LANDLOCK_CREATE_RULESET_VERSION) == -1)
    return;
  SPAWN(fork);
  struct ifaddrs *ifa;
  ASSERT_SYS(0, 0, unveil("/etc", "r"));
  ASSERT_SYS(0, 0, unveil(0, 0));
  ASSERT_SYS(0, 0, getifaddrs(&ifa));
  freeifaddrs(ifa);
  EXITS(0);
}
