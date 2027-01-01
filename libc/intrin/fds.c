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
#include "libc/intrin/fds.h"
#include "libc/assert.h"
#include "libc/calls/internal.h"
#include "libc/calls/state.internal.h"
#include "libc/calls/ttydefaults.h"
#include "libc/dce.h"
#include "libc/intrin/atomic.h"
#include "libc/intrin/kprintf.h"
#include "libc/intrin/maps.h"
#include "libc/intrin/nomultics.h"
#include "libc/intrin/pushpop.h"
#include "libc/intrin/weaken.h"
#include "libc/macros.h"
#include "libc/nt/console.h"
#include "libc/nt/createfile.h"
#include "libc/nt/dll.h"
#include "libc/nt/enum/accessmask.h"
#include "libc/nt/enum/creationdisposition.h"
#include "libc/nt/enum/fileflagandattributes.h"
#include "libc/nt/enum/filemapflags.h"
#include "libc/nt/enum/filemovemethod.h"
#include "libc/nt/enum/filesharemode.h"
#include "libc/nt/enum/filetype.h"
#include "libc/nt/files.h"
#include "libc/nt/memory.h"
#include "libc/nt/runtime.h"
#include "libc/runtime/internal.h"
#include "libc/runtime/runtime.h"
#include "libc/sock/sock.h"
#include "libc/sysv/consts/map.h"
#include "libc/sysv/consts/o.h"
#include "libc/sysv/consts/prot.h"
#include "libc/sysv/pib.h"
#include "libc/thread/thread.h"
#include "libc/thread/tls.h"

static bool TokAtoi(const char **str, long *res) {
  int c, d;
  unsigned long x = 0;
  d = 1;
  if (**str == '-') {
    (*str)++;
    d = -1;
  }
  while ((c = *(*str)++)) {
    if (('0' <= c && c <= '9')) {
      x *= 10;
      x += (c - '0') * d;
    } else {
      *res = x;
      return true;
    }
  }
  return false;
}

static textwindows void SetupWinStd(struct Fds *fds, int i, uint32_t x) {
  int64_t h;
  uint32_t cm;
  h = GetStdHandle(x);
  if (!h || h == -1)
    return;
  fds->p[i].kind = GetConsoleMode(h, &cm) ? kFdConsole : kFdFile;
  fds->p[i].handle = h;
  atomic_store_explicit(&fds->f, i + 1, memory_order_relaxed);
}

// returns true if handle number in environment is one that we inherited
//
// cosmo processes tell their children which handles they've inherited by
// using environment variables. foreign programs don't know about that. a
// shell like powershell will just pass the variables along to a program
// that it launches. that program might not have inherited those handles,
// e.g. when it's launched using Start-Process, or it might have received
// different ones for its stdio, e.g. when it's being redirected to file.
textwindows bool __is_inherited_handle(int64_t handle) {
  uint32_t flags;
  return GetHandleInformation(handle, &flags) &&
         (flags & kNtHandleFlagInherit);
}

// returns true if handles refer to the same open file or pipe
static textwindows bool IsSameObject(int64_t a, int64_t b) {
  bool32 (*__msabi CompareObjectHandles)(int64_t, int64_t);
  if ((CompareObjectHandles = GetProcAddress(GetModuleHandle("kernelbase.dll"),
                                             "CompareObjectHandles")))
    return CompareObjectHandles(a, b);
  return GetFileType(a) == GetFileType(b);  // it's older than windows 10
}

// checks if file descriptor in environment was intended for this process
//
// cosmo gives its children the same handles via win32 stdio, except for
// files, where it's the twin. if a foreign program sits in between, then
// we might get duplicates of those handles or something else altogether.
// in that case win32 stdio always takes precedence.
static textwindows bool AcceptFd(struct Fds *fds, int fd, long *handle,
                                 long *twin) {
  if (fd < 0)
    return false;
  for (int i = 0; i < 3; ++i)
    if (*handle == fds->p[i].handle)
      return fd == i;
  if (!__is_inherited_handle(*handle))
    return false;
  if (fd < 3) {
    if (!IsSameObject(*handle, fds->p[fd].handle)) {
      if (__get_pib()->launcher != 1 || fds->p[fd].kind != kFdFile ||
          GetFileType(*handle) != kNtFileTypeDisk ||
          GetFileType(fds->p[fd].handle) != kNtFileTypeDisk)
        return false;
      *twin = fds->p[fd].handle;
      SetStdHandle(kNtStdio[fd], *handle);
      return true;
    }
    CloseHandle(*handle);
    *handle = fds->p[fd].handle;
  }
  return true;
}

textstartup void __init_fds(void) {

  struct Fds *fds;
  fds = &__get_pib()->fds;
  atomic_init(&fds->f, 3);
  size_t fds_map_size = ROUNDUP(sizeof(struct Fd) * 20000, __gransize);
  fds->p = mmap(0, fds_map_size, PROT_READ | PROT_WRITE,
                MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
  if (fds->p == MAP_FAILED)
    _Exit(97);
  fds->c = fds_map_size;
  fds->n = 3;

  // inherit standard i/o file descriptors
  if (IsMetal()) {
    extern const char vga_console[];
    fds->f = 3;
    if (_weaken(vga_console)) {
      fds->p[0].kind = pushpop(kFdConsole);
      fds->p[1].kind = pushpop(kFdConsole);
      fds->p[2].kind = pushpop(kFdConsole);
    } else {
      fds->p[0].kind = pushpop(kFdSerial);
      fds->p[1].kind = pushpop(kFdSerial);
      fds->p[2].kind = pushpop(kFdSerial);
    }
    fds->p[0].handle = __veil("r", 0x3F8ull);
    fds->p[1].handle = __veil("r", 0x3F8ull);
    fds->p[2].handle = __veil("r", 0x3F8ull);
  } else if (IsWindows()) {
    for (long i = 0; i < 3; ++i) {
      SetupWinStd(fds, i, kNtStdio[i]);
    }
  }
  fds->p[0].flags = O_RDONLY;
  fds->p[1].flags = O_WRONLY;
  fds->p[2].flags = O_WRONLY;

  // inherit file descriptors from cosmo parent process
  if (IsWindows()) {
    const char *fdspec;
    if ((fdspec = getenv("_COSMO_FDS_V2"))) {
      char *smaddr = 0;
      unsetenv("_COSMO_FDS");
      unsetenv("_COSMO_FDS_V2");
      for (;;) {
        long fd, kind, flags, mode, handle, shand, type, family, protocol;
        if (!TokAtoi(&fdspec, &fd))
          break;
        if (!TokAtoi(&fdspec, &handle))
          break;
        if (!TokAtoi(&fdspec, &kind))
          break;
        if (!TokAtoi(&fdspec, &flags))
          break;
        if (!TokAtoi(&fdspec, &mode))
          break;
        if (!TokAtoi(&fdspec, &shand))
          break;
        if (!TokAtoi(&fdspec, &type))
          break;
        if (!TokAtoi(&fdspec, &family))
          break;
        if (!TokAtoi(&fdspec, &protocol))
          break;
        long twin = 0;
        if (!AcceptFd(fds, fd, &handle, &twin))
          continue;
        __ensurefds_unlocked(fd);
        struct Fd *f = fds->p + fd;
        f->handle = handle;
        f->kind = kind;
        f->flags = flags;
        f->mode = mode;
        f->type = type;
        f->family = family;
        f->protocol = protocol;
        atomic_store_explicit(&fds->f, fd + 1, memory_order_relaxed);

        if (shand) {
          struct Map *map;
          struct CursorShared *shared;
          if (!smaddr) {
            smaddr = __maps_randaddr();
          } else {
            smaddr += 65536;
          }
          if ((shared = MapViewOfFileEx(shand, kNtFileMapWrite, 0, 0,
                                        sizeof(struct CursorShared), smaddr))) {
            if ((f->cursor = _mapanon(sizeof(struct Cursor)))) {
              f->cursor->shared = shared;
              f->cursor->twin = twin;
              f->cursor->twin_id = shared->twin_id;
              twin = 0;
              if ((map = __maps_alloc())) {
                map->addr = (char *)shared;
                map->size = sizeof(struct CursorShared);
                map->off = 0;
                map->prot = PROT_READ | PROT_WRITE;
                map->flags = MAP_SHARED | MAP_ANONYMOUS;
                map->hand = shand;
                __maps_lock();
                __maps_insert(map);
                __maps_unlock();
              }
            }
          }
        }
        if (twin)
          CloseHandle(twin);
      }
    }
    for (int i = 0; i < 3; ++i) {
      struct Fd *f = fds->p + i;
      if (f->kind == kFdFile && !f->cursor) {
        // foreign programs share their file offset using the file handle
        // e.g. `prog >>file` in cmd.exe, where it's the end of the file.
        int64_t pos;
        if ((f->cursor = __cursor_new()) &&
            GetFileType(f->handle) == kNtFileTypeDisk &&
            SetFilePointerEx(f->handle, 0, &pos, kNtFileCurrent))
          f->cursor->shared->pointer = pos;
      }
    }
  }
}
