/*-*- mode:c;indent-tabs-mode:nil;c-basic-offset:2;tab-width:8;coding:utf-8 -*-│
│ vi: set et ft=c ts=2 sts=2 sw=2 fenc=utf-8                               :vi │
╞══════════════════════════════════════════════════════════════════════════════╡
│ Copyright 2024 Justine Alexandra Roberts Tunney                              │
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
#include "libc/assert.h"
#include "libc/calls/calls.h"
#include "libc/calls/struct/rlimit.h"
#include "libc/calls/syscall-sysv.internal.h"
#include "libc/cosmo.h"
#include "libc/dce.h"
#include "libc/errno.h"
#include "libc/intrin/maps.h"
#include "libc/runtime/runtime.h"
#include "libc/str/str.h"
#include "libc/sysv/consts/map.h"
#include "libc/sysv/consts/prot.h"
#include "libc/testlib/testlib.h"

// returns true if byte at memory address is readable
bool readable(void *addr) {
  return testlib_pokememory(addr);
}

// returns true if page is reserved by linux memory manager
// it can be true for addresses that aren't listed in /proc/PID/maps
bool occupied(void *addr) {
  int olde = errno;
  char *want = (char *)((uintptr_t)addr & -__pagesize);
  char *got = __sys_mmap(want, __pagesize, PROT_READ | PROT_WRITE,
                         MAP_PRIVATE | MAP_ANONYMOUS, -1, 0, 0);
  if (got == MAP_FAILED) {
    unassert(errno == (IsFreebsd() ? EINVAL : EEXIST));
    errno = olde;
    return true;
  }
  sys_munmap(got, __pagesize);
  return got != want;
}

TEST(stack, test) {
  if (IsWindows())
    return;

  void *vstackaddr;
  size_t stacksize = 65536;
  size_t guardsize = 4096;
  unassert(!cosmo_stack_alloc(&stacksize, &guardsize, &vstackaddr));
  char *stackaddr = vstackaddr;

  /* check memory reservation */
  unassert(occupied(stackaddr + stacksize - 1));  // top stack
  unassert(occupied(stackaddr));                  // bot stack
  unassert(occupied(stackaddr - 1));              // top guard
  unassert(occupied(stackaddr - guardsize));      // bot guard

  /* check memory accessibility */
  unassert(readable(stackaddr + stacksize - 1));  // top stack
  unassert(readable(stackaddr));                  // bot stack
  unassert(!readable(stackaddr - 1));             // top guard
  unassert(!readable(stackaddr - guardsize));     // bot guard

  unassert(!cosmo_stack_free(stackaddr, stacksize, guardsize));
}

#define MAP_FIXED_NOREPLACE_LINUX 0x100000

// returns true if cosmo_stack_alloc() uses MAP_GROWSDOWN for this size
bool uses_slackmap(size_t stacksize) {
  struct rlimit rl;
  return IsLinux() && !IsQemuUser() && !getrlimit(RLIMIT_STACK, &rl) &&
         stacksize <= (rl.rlim_cur & -__pagesize);
}

// the first place slackmap() looks is right below the main stack guard.
// this checks that if memory which cosmo doesn't know about lives there
// then it's still there after a stack is allocated.
TEST(stack, doesntClobberUntrackedMemory) {
  size_t stacksize = 65536;
  size_t guardsize = __pagesize;
  if (!uses_slackmap(stacksize))
    return;

  // squat on the address
  cosmo_stack_clear();
  size_t need = guardsize + stacksize;
  char *want = __maps.guard.addr - need;
  char *mine = __sys_mmap(
      want, need, PROT_READ | PROT_WRITE,
      MAP_PRIVATE | MAP_ANONYMOUS | MAP_FIXED_NOREPLACE_LINUX, -1, 0, 0);
  if (mine != want) {
    if (mine != MAP_FAILED)
      sys_munmap(mine, need);
    return;
  }
  memset(mine, 7, need);

  // allocate a stack
  void *vstackaddr;
  ASSERT_EQ(0, cosmo_stack_alloc(&stacksize, &guardsize, &vstackaddr));

  // our memory should be unharmed
  for (size_t i = 0; i < need; i += __pagesize) {
    ASSERT_TRUE(readable(mine + i));
    ASSERT_EQ(7, mine[i]);
  }

  ASSERT_EQ(0, cosmo_stack_free(vstackaddr, stacksize, guardsize));
  cosmo_stack_clear();
  sys_munmap(mine, need);
  __maps_untrack(mine, need);
}

// the main stack tracker covers all of rlimit_stack, so mappings can
// exist inside it. slackmap() must not think there's an infinite hole
// between two mappings that overlap.
TEST(stack, doesntClobberMemoryBeneathMapInsideMainStack) {
  size_t stacksize = 2 * 1024 * 1024;
  size_t guardsize = __pagesize;
  if (!uses_slackmap(stacksize))
    return;

  // put a map near the bottom of the main stack
  cosmo_stack_clear();
  size_t size = 65536;
  char *want = __maps.stack.addr + size;
  char *inside = mmap(want, size, PROT_READ | PROT_WRITE,
                      MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  ASSERT_NE(MAP_FAILED, inside);
  if (inside != want) {
    munmap(inside, size);
    return;
  }

  // put a map beneath the main stack guard
  want = __maps.guard.addr - 2 * size;
  char *below = mmap(want, size, PROT_READ | PROT_WRITE,
                     MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  ASSERT_NE(MAP_FAILED, below);
  if (below != want) {
    munmap(below, size);
    munmap(inside, size);
    return;
  }

  // allocate a stack
  void *vstackaddr;
  ASSERT_EQ(0, cosmo_stack_alloc(&stacksize, &guardsize, &vstackaddr));

  // it should not overlap our memory
  char *stackaddr = vstackaddr;
  ASSERT_TRUE(stackaddr + stacksize <= below ||
              stackaddr - guardsize >= below + size);

  ASSERT_EQ(0, cosmo_stack_free(stackaddr, stacksize, guardsize));
  cosmo_stack_clear();
  ASSERT_EQ(0, munmap(below, size));
  ASSERT_EQ(0, munmap(inside, size));
}
