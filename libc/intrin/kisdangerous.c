/*-*- mode:c;indent-tabs-mode:nil;c-basic-offset:2;tab-width:8;coding:utf-8 -*-│
│ vi: set et ft=c ts=2 sts=2 sw=2 fenc=utf-8                               :vi │
╞══════════════════════════════════════════════════════════════════════════════╡
│ Copyright 2024 Justine Alexandra Roberts Tunney                              │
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
#include "libc/dce.h"
#include "libc/errno.h"
#include "libc/intrin/asmflag.h"
#include "libc/intrin/atomic.h"
#include "libc/intrin/kprintf.h"
#include "libc/intrin/maps.h"
#include "libc/nt/enum/memflags.h"
#include "libc/nt/enum/pageflags.h"
#include "libc/nt/memory.h"
#include "libc/nt/process.h"
#include "libc/nt/runtime.h"
#include "libc/nt/struct/memorybasicinformation.h"
#include "libc/nt/thunk/msabi.h"
#include "libc/runtime/runtime.h"
#include "libc/sysv/consts/nr.h"

__msabi extern typeof(GetLastError) *const __imp_GetLastError;
__msabi extern typeof(SetLastError) *const __imp_SetLastError;
__msabi extern typeof(VirtualQuery) *const __imp_VirtualQuery;

// Asks operating system if memory page can be read.
//
// Unix kernels copy the signal mask from userspace before they validate
// the operation, so this either raises EFAULT or EINVAL. We can't clobber
// errno or call functions that support tracing, because the tracers need
// kisdangerous() too.
__privileged static bool32 kisunreadable(uintptr_t page) {
  if (IsWindows()) {
    struct NtMemoryBasicInformation mi;
    uint32_t err = __imp_GetLastError();
    bool32 res = !__imp_VirtualQuery((void *)page, &mi, sizeof(mi)) ||
                 mi.State != kNtMemCommit ||
                 (mi.Protect & (kNtPageNoaccess | kNtPageGuard));
    __imp_SetLastError(err);
    return res;
  }
  if (IsMetal() || IsOpenbsd())
    return true;  // openbsd passes the signal mask by value
#ifdef __x86_64__
  char cf;
  long ax = __NR_sigprocmask;
  long di = -1;
  long si = page;
  long dx = 0;
  register long r10 asm("r10") = 8;
  asm volatile(CFLAG_ASM("clc\n\tsyscall")
               : CFLAG_CONSTRAINT(cf), "+a"(ax), "+D"(di), "+S"(si), "+d"(dx),
                 "+r"(r10)
               : /* inputs already specified */
               : "rcx", "r8", "r9", "r11", "memory");
  return ax != (cf ? EINVAL : -EINVAL);
#elif defined(__aarch64__)
  register long x0 asm("x0") = -1;
  register long x1 asm("x1") = page;
  register long x2 asm("x2") = 0;
  register long x3 asm("x3") = 8;
  register int x8 asm("x8") = __NR_sigprocmask;
  register int x16 asm("x16") = __NR_sigprocmask;
  asm volatile("svc\t0"
               : "+r"(x0), "+r"(x1)
               : "r"(x2), "r"(x3), "r"(x8), "r"(x16)
               : "x9", "memory", "cc");
  return x0 != EINVAL && x0 != -EINVAL;
#else
#error "unsupported architecture"
#endif
}

/**
 * Returns true if memory address doesn't officially exist.
 *
 * This function is lockless. It uses a five layer atomic radix trie for
 * validating memory addresses. Ideally we would find a way to crawl the
 * rbtree without locking. Not locking is important, since we don't want
 * to affect the scalability of functions like read() and write(), which
 * consult this function in order to raise EFAULT.
 *
 * Memory that wasn't allocated by cosmo might still be legitimate. For
 * example, cosmo_dlopen() loads libraries that have their own malloc().
 * When an address isn't in the trie, we ask the operating system.
 *
 * This function supports address spaces up to 56 bits. The highest byte
 * in `addr` is ignored. Your page size much be at least 4096 bytes, and
 * rounded to a two power.
 *
 * @see https://en.wikipedia.org/wiki/Intel_5-level_paging
 */
__privileged bool32 kisdangerous(const void *addr) {
  uintptr_t w = (uintptr_t)addr & -__pagesize;
  struct MapPageDirectory *pd;
  struct MapPageTable *pt;
  if (!(pd = atomic_load_explicit(&__maps.alive, memory_order_relaxed)))
    return kisunreadable(w);
  size_t i = (w >> 48) & 511;
  if (!(pd = atomic_load_explicit(&pd->p[i].pd, memory_order_relaxed)))
    return kisunreadable(w);
  i = (w >> 39) & 511;
  if (!(pd = atomic_load_explicit(&pd->p[i].pd, memory_order_relaxed)))
    return kisunreadable(w);
  i = (w >> 30) & 511;
  if (!(pd = atomic_load_explicit(&pd->p[i].pd, memory_order_relaxed)))
    return kisunreadable(w);
  i = (w >> 21) & 511;
  if (!(pt = atomic_load_explicit(&pd->p[i].pt, memory_order_relaxed)))
    return kisunreadable(w);
  i = (w >> 12) & 511;
  if (!(atomic_load_explicit(&pt->p[i / 64], memory_order_acquire) &
        (1ull << (i & 63))))
    return kisunreadable(w);
  return false;
}
