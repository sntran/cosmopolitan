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
#include "libc/math.h"
#include "libc/testlib/testlib.h"

TEST(modfl, test) {
  long double i;
  volatile long double x;
  x = 2.5L;
  EXPECT_TRUE(modfl(x, &i) == .5L);
  EXPECT_TRUE(i == 2);
  x = -2.5L;
  EXPECT_TRUE(modfl(x, &i) == -.5L);
  EXPECT_TRUE(i == -2);
  x = 3;
  EXPECT_TRUE(modfl(x, &i) == 0);
  EXPECT_TRUE(i == 3);
  x = .25L;
  EXPECT_TRUE(modfl(x, &i) == .25L);
  EXPECT_TRUE(i == 0);
}

TEST(modfl, special) {
  long double i, f;
  volatile long double x;
  x = -INFINITY;
  f = modfl(x, &i);
  EXPECT_TRUE(f == 0 && signbit(f));
  EXPECT_TRUE(isinf(i) && signbit(i));
  x = NAN;
  EXPECT_TRUE(isnan(modfl(x, &i)));
  EXPECT_TRUE(isnan(i));
}
