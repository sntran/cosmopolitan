/*-*- mode:c;indent-tabs-mode:nil;c-basic-offset:2;tab-width:8;coding:utf-8 -*-│
│ vi: set et ft=c ts=2 sts=2 sw=2 fenc=utf-8                               :vi │
╞══════════════════════════════════════════════════════════════════════════════╡
│ Copyright 2021 Justine Alexandra Roberts Tunney                              │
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
#include "libc/atomic.h"
#include "libc/calls/calls.h"
#include "libc/calls/sig.internal.h"
#include "libc/calls/struct/sigset.internal.h"
#include "libc/calls/syscall-nt.internal.h"
#include "libc/dce.h"
#include "libc/errno.h"
#include "libc/intrin/atomic.h"
#include "libc/intrin/dll.h"
#include "libc/intrin/strace.h"
#include "libc/intrin/weaken.h"
#include "libc/nt/console.h"
#include "libc/nt/createfile.h"
#include "libc/nt/enum/accessmask.h"
#include "libc/nt/enum/creationdisposition.h"
#include "libc/nt/enum/ctrlevent.h"
#include "libc/nt/enum/fileflagandattributes.h"
#include "libc/nt/enum/filemovemethod.h"
#include "libc/nt/enum/filesharemode.h"
#include "libc/nt/enum/processaccess.h"
#include "libc/nt/errors.h"
#include "libc/nt/files.h"
#include "libc/nt/memory.h"
#include "libc/nt/process.h"
#include "libc/nt/runtime.h"
#include "libc/proc/proc.h"
#include "libc/sysv/consts/sig.h"
#include "libc/sysv/errfuns.h"
#if SupportsWindows()

// returns true if a process is using the signal file of pid
//
// our children have a signal file before they call execve(). a foreign
// program wouldn't know about it, so our signals would never arrive. we
// can ask win32 because it won't let us make a file smaller when it has
// been mapped by a process that's still alive.
textwindows static bool HasSignalWorker(int pid) {
  char16_t path[128];
  __sig_process_path(path, pid);
  int64_t hand = CreateFile(path, kNtGenericRead | kNtGenericWrite,
                            kNtFileShareRead | kNtFileShareWrite, 0,
                            kNtOpenExisting, kNtFileAttributeNormal, 0);
  if (hand == -1)
    return false;
  SetFilePointerEx(hand, 4, 0, kNtFileBegin);
  bool32 resized = SetEndOfFile(hand);
  if (resized) {
    SetFilePointerEx(hand, 8, 0, kNtFileBegin);
    SetEndOfFile(hand);
  }
  CloseHandle(hand);
  return !resized;
}

// returns true if signal wouldn't terminate a program by default
static bool IsHarmless(int sig) {
  return sig == SIGURG ||   //
         sig == SIGCONT ||  //
         sig == SIGCHLD ||  //
         sig == SIGWINCH || //
         sig == SIGSTOP ||  //
         sig == SIGTSTP ||  //
         sig == SIGTTIN ||  //
         sig == SIGTTOU;
}

textwindows int sys_kill_nt(int pid, int sig) {

  // validate api usage
  if (!(0 <= sig && sig <= 64))
    return einval();

  // XXX: NT doesn't really have process groups. For instance the
  //      CreateProcess() flag for starting a process group actually
  //      just does an "ignore ctrl-c" internally.
  if (pid < -1)
    pid = -pid;

  // no support for kill all yet
  if (pid == -1)
    return einval();

  // just call raise() if we're targeting self
  if (pid <= 0 || pid == getpid()) {
    if (sig) {
      if (pid <= 0) {
        // if pid is 0 or -1 then kill the processes beneath us too.
        // this isn't entirely right but it's closer to being right.
        // having this behavior is helpful for servers like redbean.
        struct Dll *e;
        BLOCK_SIGNALS;
        __proc_lock();
        for (e = dll_first(__proc.list); e; e = dll_next(__proc.list, e)) {
          atomic_ulong *sigproc;
          struct Proc *pr = PROC_CONTAINER(e);
          if (sig != 9 && (sigproc = __sig_map_process(pid, kNtOpenExisting))) {
            atomic_fetch_or_explicit(sigproc, 1ull << (sig - 1),
                                     memory_order_release);
            UnmapViewOfFile(sigproc);
          } else {
            TerminateProcess(pr->hProcess, sig);
          }
        }
        __proc_unlock();
        ALLOW_SIGNALS;
      }
      return raise(sig);
    } else {
      return 0;  // ability check passes
    }
  }

  // attempt to signal via shared memory file
  //
  // if it has a shared memory file then we can be reasonably certain it's
  // a cosmo process which should be trusted to deliver its signal, unless
  // it's a nine exterminations. children that called execve() always have
  // such a file, so we need to check if they're actually using it.
  if (pid > 0 && sig != 9 &&
      !(_weaken(__proc_isexec) && _weaken(__proc_isexec)(pid) &&
        !HasSignalWorker(pid))) {
    atomic_ulong *sigproc;
    if ((sigproc = __sig_map_process(pid, kNtOpenExisting))) {
      if (sig > 0)
        atomic_fetch_or_explicit(sigproc, 1ull << (sig - 1),
                                 memory_order_release);
      UnmapViewOfFile(sigproc);
      if (sig != 9)
        return 0;
    }
  }

  // find existing handle we own for process
  //
  // this step should come first to verify process existence. this is
  // because there's no guarantee that just because the shared memory
  // file exists, the process actually exists.
  int64_t handle, closeme = 0;
  if (!(handle = __proc_handle(pid))) {
    if (!(handle = OpenProcess(kNtProcessTerminate, false, pid)))
      return esrch();
    closeme = handle;
  }

  // perform actual kill
  // process will report WIFSIGNALED with WTERMSIG(sig)
  bool32 ok = true;
  if (sig && !IsHarmless(sig)) {
    if (sig != 9)
      STRACE("warning: kill() sending %G via terminate", sig);
    ok = TerminateProcess(handle, sig);
  }
  if (closeme)
    CloseHandle(closeme);
  if (ok)
    return 0;
  return esrch();
}

#endif /* __x86_64__ */
