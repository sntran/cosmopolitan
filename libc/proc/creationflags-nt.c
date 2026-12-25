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
#include "libc/dce.h"
#include "libc/nt/console.h"
#include "libc/nt/enum/processcreationflags.h"
#include "libc/proc/ntspawn.h"
#include "libc/sysv/pib.h"
#if SupportsWindows()

/**
 * Returns CreateProcess() flags for a child process of this process.
 *
 * Windows decides which console a child gets by looking at the process
 * calling CreateProcess(). If that process has no console, e.g. because
 * setsid() launched it as a detached process, then windows creates a
 * brand new console window for the child, i.e. the dos box that pops up
 * in emacs. We ask for a console that has no window instead. We don't use
 * DETACHED_PROCESS because programs like PowerShell exit immediately if
 * they don't have a console.
 *
 * Please note GetConsoleWindow() can't tell us if there's a console. For
 * example, services and CI systems usually have one without a window. In
 * that case the child should simply inherit it.
 *
 * Children that inherit console file descriptors can still write to it
 * using the inherited handle; see sys_write_nt().
 */
textwindows uint32_t __get_creation_flags_nt(void) {
  uint32_t flags = __get_pib()->dwCreationFlags;
  if (!(flags & kNtDetachedProcess) && !GetConsoleCP())
    flags |= kNtCreateNoWindow;
  return flags;
}

#endif /* SupportsWindows() */
