/*-*- mode:c;indent-tabs-mode:nil;c-basic-offset:2;tab-width:8;coding:utf-8 -*-│
│ vi: set et ft=c ts=2 sts=2 sw=2 fenc=utf-8                               :vi │
╞══════════════════════════════════════════════════════════════════════════════╡
│ Copyright 2020 Justine Alexandra Roberts Tunney                              │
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
#include "libc/runtime/runtime.h"
#include "libc/runtime/sysconf.h"
#include "libc/str/str.h"
#include "libc/sysv/consts/map.h"
#include "libc/sysv/consts/prot.h"
#include "libc/testlib/ezbench.h"
#include "libc/testlib/testlib.h"

TEST(strcpy, test) {
  char buf[64];
  EXPECT_STREQ("hello", strcpy(buf, "hello"));
  EXPECT_STREQ("hello there what's up", strcpy(buf, "hello there what's up"));
}

TEST(strncpy, test) {
  char b[8] = {0, 1, 2, 3, 4, 5, 6, 7};
  strncpy(b, "key", 8);
  ASSERT_EQ('k', b[0]);
  ASSERT_EQ('e', b[1]);
  ASSERT_EQ('y', b[2]);
  ASSERT_EQ('\0', b[3]);
  ASSERT_EQ('\0', b[4]);
  ASSERT_EQ('\0', b[5]);
  ASSERT_EQ('\0', b[6]);
  ASSERT_EQ('\0', b[7]);
}

TEST(strncpy, testSameLength_isNotNulTerminated) {
  char b[8] = {0, 1, 2, 3, 4, 5, 6, 7};
  strncpy(b, "keyword", 7);
  ASSERT_EQ('k', b[0]);
  ASSERT_EQ('e', b[1]);
  ASSERT_EQ('y', b[2]);
  ASSERT_EQ('w', b[3]);
  ASSERT_EQ('o', b[4]);
  ASSERT_EQ('r', b[5]);
  ASSERT_EQ('d', b[6]);
  ASSERT_EQ(7, b[7]);
}

TEST(strncpy, srcNeedsNoNulTerminator) {
  // put field against guard page so overreads will crash
  int pagesz = getpagesize();
  char *map = mmap(0, pagesz * 2, PROT_READ | PROT_WRITE,
                   MAP_ANONYMOUS | MAP_PRIVATE, -1, 0);
  ASSERT_NE(MAP_FAILED, map);
  ASSERT_SYS(0, 0, mprotect(map + pagesz, pagesz, PROT_NONE));
  char *src = map + pagesz - 4;
  memcpy(src, "ustr", 4);
  char b[5] = {0};
  EXPECT_EQ(b, strncpy(b, src, 4));
  EXPECT_STREQ("ustr", b);
  bzero(b, 5);
  EXPECT_EQ(b + 4, stpncpy(b, src, 4));
  EXPECT_STREQ("ustr", b);
  ASSERT_SYS(0, 0, munmap(map, pagesz * 2));
}

BENCH(strcpy, bench) {
  extern char *strcpy_(char *, const char *) asm("strcpy");
  static char buf[1024], buf2[1024];
  memset(buf2, -1, sizeof(buf2) - 1);
  EZBENCH2("strcpy 1", donothing, strcpy_(buf, ""));
  EZBENCH2("strcpy 2", donothing, strcpy_(buf, "1"));
  EZBENCH2("strcpy 7", donothing, strcpy_(buf, "123456"));
  EZBENCH2("strcpy 8", donothing, strcpy_(buf, "1234567"));
  EZBENCH2("strcpy 9", donothing, strcpy_(buf, "12345678"));
  EZBENCH2("strcpy 16", donothing, strcpy_(buf, "123456781234567"));
  EZBENCH2("strcpy 1023", donothing, strcpy_(buf, buf2));
}
