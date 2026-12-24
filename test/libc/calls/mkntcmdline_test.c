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
#include "libc/assert.h"
#include "libc/errno.h"
#include "libc/mem/gc.h"
#include "libc/mem/mem.h"
#include "libc/proc/ntspawn.h"
#include "libc/runtime/internal.h"
#include "libc/str/str.h"
#include "libc/testlib/ezbench.h"
#include "libc/testlib/testlib.h"

char16_t cmdline[32767];

TEST(mkntcmdline, empty) {
  char16_t buf2[2];
  EXPECT_EQ(0, mkntcmdline(buf2, (char *[]){0}, 2));
  EXPECT_STREQ(u"", buf2);
}

TEST(mkntcmdline, truncation) {
  char *argv[] = {"foo", NULL};
  EXPECT_EQ(3, mkntcmdline(0, argv, 0));
  char16_t buf2[2];
  EXPECT_EQ(3, mkntcmdline(buf2, argv, 2));
  EXPECT_STREQ(u"f", buf2);
}

TEST(mkntcmdline, emptyArgvList_cantBeEmptyOnWindows) {
  char *argv[] = {"foo", NULL};
  EXPECT_NE(-1, mkntcmdline(cmdline, argv, 32767));
  EXPECT_STREQ(u"foo", cmdline);
}

TEST(mkntcmdline, emptyArgvListWithProg_isEmpty) {
  char *argv[] = {NULL};
  EXPECT_NE(-1, mkntcmdline(cmdline, argv, 32767));
  EXPECT_STREQ(u"", cmdline);
}

TEST(mkntcmdline, emptyArg_getsQuoted) {
  char *argv[] = {"", NULL};
  EXPECT_NE(-1, mkntcmdline(cmdline, argv, 32767));
  EXPECT_STREQ(u"\"\"", cmdline);
}

TEST(mkntcmdline, ignoranceIsBliss) {
  char *argv[] = {"echo", "hello", "world", NULL};
  EXPECT_NE(-1, mkntcmdline(cmdline, argv, 32767));
  EXPECT_STREQ(u"echo hello world", cmdline);
}

TEST(mkntcmdline, spaceInArgument_getQuotesWrappedAround) {
  char *argv[] = {"echo", "hello there", "world", NULL};
  EXPECT_NE(-1, mkntcmdline(cmdline, argv, 32767));
  EXPECT_STREQ(u"echo \"hello there\" world", cmdline);
}

TEST(mkntcmdline, justSlash) {
  char *argv[] = {"\\", NULL};
  EXPECT_NE(-1, mkntcmdline(cmdline, argv, 32767));
  EXPECT_STREQ(u"\\", cmdline);
}

TEST(mkntcmdline, slashBeforeQuote_staysBeforeQuote) {
  char *argv[] = {"sh", "-c", "echo \\\"hi\\\"", NULL};
  EXPECT_NE(-1, mkntcmdline(cmdline, argv, 32767));
  EXPECT_STREQ(u"sh -c \"echo \\\\\"\"\"hi\\\\\"\"\"\"", cmdline);
}

TEST(mkntcmdline, roundTripsWithGetDosArgv) {
  // every argument up to six characters long over this alphabet
  static const char kAlphabet[] = "a \"\\";
  char arg[7], buf[64], *args[5];
  for (int len = 0; len <= 6; ++len) {
    for (int n = 0; n < 1 << (len * 2); ++n) {
      for (int i = 0; i < len; ++i)
        arg[i] = kAlphabet[(n >> (i * 2)) & 3];
      arg[len] = 0;
      char *argv[] = {"p", arg, "z", NULL};
      ASSERT_LT(mkntcmdline(cmdline, argv, 32767), 32767);
      ASSERT_EQ(3, GetDosArgv(cmdline, buf, sizeof(buf), args, 5));
      ASSERT_STREQ("p", args[0]);
      ASSERT_STREQ(arg, args[1]);
      ASSERT_STREQ("z", args[2]);
    }
  }
}

TEST(mkntcmdline, testUnicode) {
  char *argv1[] = {
      gc(strdup("(╯°□°)╯")),
      gc(strdup("要依法治国是赞美那些谁是公义的和惩罚恶人。 - 韩非")),
      NULL,
  };
  EXPECT_NE(-1, mkntcmdline(cmdline, argv1, 32767));
  EXPECT_STREQ(u"(╯°□°)╯ \"要依法治国是赞美那些谁是公义的和惩罚恶人。 - 韩非\"",
               cmdline);
}

TEST(mkntcmdline, fixit) {
  char *argv1[] = {
      "/C/Program Files/doom/doom.exe",
      "--version",
      NULL,
  };
  EXPECT_NE(-1, mkntcmdline(cmdline, argv1, 32767));
  EXPECT_STREQ(u"\"C:\\Program Files\\doom\\doom.exe\" --version", cmdline);
}

TEST(mkntcmdline, testWut) {
  char *argv[] = {"C:\\Users\\jart\\𝑟𝑒𝑑𝑏𝑒𝑎𝑛", "--strace", NULL};
  EXPECT_NE(-1, mkntcmdline(cmdline, argv, 32767));
  EXPECT_STREQ(u"C:\\Users\\jart\\𝑟𝑒𝑑𝑏𝑒𝑎𝑛 --strace", cmdline);
}

BENCH(mkntcmdline, lotsOfArgs) {
  static char *argv[1000];
  for (int i = 0; i < 999; ++i) {
    argv[i] = "hello there hello there";
  }
  EZBENCH2("mkntcmdline", donothing, mkntcmdline(cmdline, argv, 32767));
}
