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
#include "libc/calls/calls.h"
#include "libc/dce.h"
#include "libc/intrin/fds.h"
#include "libc/nt/enum/accessmask.h"
#include "libc/nt/enum/fileinformationclass.h"
#include "libc/nt/enum/filemovemethod.h"
#include "libc/nt/enum/filesharemode.h"
#include "libc/nt/enum/filetype.h"
#include "libc/nt/enum/status.h"
#include "libc/nt/files.h"
#include "libc/nt/nt/file.h"
#include "libc/nt/runtime.h"
#include "libc/nt/struct/iostatusblock.h"
#include "libc/sysv/consts/o.h"
#if SupportsWindows()

#define kNtFileSynchronousIo 0x30  // alert | nonalert

/**
 * @fileoverview sharing file offsets with foreign programs on windows
 *
 * Cosmo opens files in overlapped mode. WIN32 doesn't keep track of the
 * file offset in that case, so we do that on our own in shared memory. A
 * foreign program, e.g. cmd.exe, can't use such a handle for stdio since
 * its WriteFile() calls fail with kNtErrorInvalidParameter, and it knows
 * nothing about our shared memory.
 *
 * That's why a cursor can have a twin. It's a handle to the same file in
 * synchronous mode, which means WIN32 gives it a file pointer. Programs we
 * launch get the twin for stdio. Cosmo programs will recognize what it is,
 * and foreign programs just use it. All duplicates of the twin share one
 * file pointer. So we can tell what foreign programs did by looking at it
 * before using our offset, and we move it after we changed our offset.
 *
 * This works if the twin is made by the process that goes on to use the
 * file. That's the case for posix_spawn() and vfork(). It's also the case
 * for fork() if the file already was stdio beforehand. If the child uses
 * dup2() to turn another file into stdio, then the foreign program can use
 * the file, but the parent won't find out how far it went.
 *
 * The cursor lock must be held when calling these functions.
 */

// returns true if our twin is the one that the other processes use too
textwindows static bool IsCurrentTwin(const struct Cursor *c) {
  return c->twin && c->twin_id == c->shared->twin_id;
}

// returns file offset after considering what foreign programs did
textwindows long __cursor_pull(struct Cursor *c) {
  int64_t pos;
  if (IsCurrentTwin(c) &&
      SetFilePointerEx(c->twin, 0, &pos, kNtFileCurrent) &&
      pos != c->shared->twin_pointer)
    c->shared->pointer = c->shared->twin_pointer = pos;
  return c->shared->pointer;
}

// changes file offset for everyone including foreign programs
textwindows void __cursor_push(struct Cursor *c, long pos) {
  c->shared->pointer = pos;
  if (IsCurrentTwin(c) && SetFilePointerEx(c->twin, pos, 0, kNtFileBegin))
    c->shared->twin_pointer = pos;
}

// returns true if win32 keeps track of the file pointer
textwindows static bool IsSynchronous(intptr_t handle) {
  uint32_t mode;
  struct NtIoStatusBlock io;
  return !NtError(NtQueryInformationFile(handle, &io, &mode, sizeof(mode),
                                         kNtFileModeInformation)) &&
         (mode & kNtFileSynchronousIo);
}

// opens file again in synchronous mode
textwindows static intptr_t OpenTwin(const struct Fd *f) {
  intptr_t twin;
  if (IsSynchronous(f->handle)) {
    // it's from a foreign program, so it already is what we want
    if (!DuplicateHandle(GetCurrentProcess(), f->handle, GetCurrentProcess(),
                         &twin, 0, true, kNtDuplicateSameAccess))
      return 0;
    return twin;
  }
  uint32_t access = 0;
  if ((f->flags & O_ACCMODE) != O_WRONLY)
    access |= kNtFileGenericRead;
  if ((f->flags & O_ACCMODE) != O_RDONLY)
    access |= f->flags & O_APPEND ? kNtFileAppendData | kNtSynchronize |
                                        kNtFileReadAttributes
                                  : kNtFileGenericWrite;
  twin = ReOpenFile(
      f->handle, access,
      kNtFileShareRead | kNtFileShareWrite | kNtFileShareDelete, 0);
  if (twin == -1)
    return 0;  // e.g. file was deleted
  SetHandleInformation(twin, kNtHandleFlagInherit, kNtHandleFlagInherit);
  return twin;
}

/**
 * Returns handle that a foreign program is able to use for stdio.
 *
 * @param close_me is set to true if caller owns the returned handle,
 *     otherwise it belongs to the cursor
 * @return handle, or 0 if the one that `f` has is the best we can do
 */
textwindows intptr_t __get_twin(const struct Fd *f, bool *close_me) {
  struct Cursor *c;
  *close_me = false;
  if (f->kind != kFdFile || GetFileType(f->handle) != kNtFileTypeDisk)
    return 0;
  if (!(c = f->cursor)) {
    // win32 always appends, so there's no file offset to worry about
    *close_me = true;
    return OpenTwin(f);
  }
  __cursor_pull(c);
  if (!IsCurrentTwin(c)) {
    intptr_t twin;
    if (!(twin = OpenTwin(f)))
      return 0;
    if (c->twin)
      CloseHandle(c->twin);
    c->twin = twin;
    c->twin_id = ++c->shared->twin_id;
    c->is_multiprocess = true;
  }
  __cursor_push(c, c->shared->pointer);
  return c->twin;
}

#endif /* SupportsWindows() */
