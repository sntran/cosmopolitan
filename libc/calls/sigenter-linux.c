/*-*- mode:c;indent-tabs-mode:nil;c-basic-offset:2;tab-width:8;coding:utf-8 -*-│
│ vi: set et ft=c ts=2 sts=2 sw=2 fenc=utf-8                               :vi │
╞══════════════════════════════════════════════════════════════════════════════╡
│ Copyright 2022 Justine Alexandra Roberts Tunney                              │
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
#include "ape/sections.internal.h"
#include "libc/calls/calls.h"
#include "libc/calls/internal.h"
#include "libc/calls/state.internal.h"
#include "libc/calls/struct/sigaction.h"
#include "libc/calls/struct/siginfo.h"
#include "libc/calls/ucontext.h"
#include "libc/intrin/likely.h"
#include "libc/log/libfatal.internal.h"
#include "libc/math.h"
#include "libc/str/str.h"
#include "libc/sysv/consts/sa.h"
#include "libc/sysv/pib.h"
#include "libc/thread/tls.h"

#ifdef __x86_64__

__privileged void __sigenter_wsl(int sig, siginfo_t *info, ucontext_t *ctx) {
  int rva, flags;
  struct CosmoPib *pib = __get_pib();
  rva = pib->sighandrvas[sig - 1];
  if (rva >= kSigactionMinRva) {
    flags = pib->sighandflags[sig - 1];
    // WSL1 doesn't set the fpregs field.
    // https://github.com/microsoft/WSL/issues/2555
    if ((flags & SA_SIGINFO) && UNLIKELY(!ctx->uc_mcontext.fpregs)) {
      ctx->uc_mcontext.fpregs = &ctx->__fpustate;
    }
    ((sigaction_f)(__executable_start + rva))(sig, info, ctx);
  }
}

#endif /* __x86_64__ */

#ifdef __aarch64__

// signal handler entrypoints for aarch64
//
// cosmo keeps its thread pointer in x28. assembly code of other projects
// (e.g. openssl) saves x28, uses it for something else, and restores it
// before returning. if a signal arrives in between, then the kernel will
// call our handler with garbage in x28. so these functions load x28 from
// the copy that __set_tls() and clone() keep in tpidr_el0 on linux, or a
// pthread key on apple. the kernel restores the original x28 afterwards.
//
// if __tls_foreign is set, then __get_tls() does not trust x28, and the
// copy belongs to the system libc. so we leave x28 alone.
//
// the copy is only used if tib_self2 confirms it's a thread pointer.
asm(".section .privileged.tpidr,\"ax\",%progbits\n"
    ".macro\tload_x28_from_x9\n"
    "\tcmp\tx9,#0x10,lsl #12\n"  // ignore null and tiny integers
    "\tb.lo\t1f\n"
    "\tsub\tx10,x9,#1024\n"
    "\tldr\tx11,[x10,#0x30]\n"
    "\tcmp\tx11,x10\n"
    "\tb.ne\t1f\n"
    "\tmov\tx28,x9\n"
    ".endm\n"
    ".balign\t16\n"
    ".globl\t__sigenter_linux_arm64\n"
    ".hidden\t__sigenter_linux_arm64\n"
    ".type\t__sigenter_linux_arm64,%function\n"
    "__sigenter_linux_arm64:\n"
    "\tadrp\tx9,__tls_foreign\n"
    "\tldrb\tw9,[x9,:lo12:__tls_foreign]\n"
    "\tcbnz\tw9,1f\n"
    "\t.inst\t0xd53bd049\n"  // mrs x9,tpidr_el0 (hidden from tlscc)
    "\tload_x28_from_x9\n"
    "1:\tb\t__sigenter_linux\n"
    ".size\t__sigenter_linux_arm64,.-__sigenter_linux_arm64\n"
    ".balign\t16\n"
    ".globl\t__sigenter_xnu_arm64\n"
    ".hidden\t__sigenter_xnu_arm64\n"
    ".type\t__sigenter_xnu_arm64,%function\n"
    "__sigenter_xnu_arm64:\n"
    "\tadrp\tx9,__tls_foreign\n"
    "\tldrb\tw9,[x9,:lo12:__tls_foreign]\n"
    "\tcbnz\tw9,1f\n"
    "\tadrp\tx9,__tls_xnu_key\n"
    "\tldr\tx9,[x9,:lo12:__tls_xnu_key]\n"
    "\tcbz\tx9,1f\n"
    "\tadrp\tx10,__tls_index\n"
    "\tldrsw\tx10,[x10,:lo12:__tls_index]\n"
    "\tmrs\tx9,tpidrro_el0\n"
    "\tand\tx9,x9,#-8\n"
    "\tldr\tx9,[x9,x10]\n"
    "\tload_x28_from_x9\n"
    "1:\tb\t__sigenter_xnu\n"
    ".size\t__sigenter_xnu_arm64,.-__sigenter_xnu_arm64\n"
    ".purgem\tload_x28_from_x9\n"
    ".previous");

static_assert(sizeof(struct CosmoTib) == 1024 &&
                  offsetof(struct CosmoTib, tib_self2) == 0x30,
              "please update load_x28_from_x9");

__privileged void __sigenter_linux(int sig, siginfo_t *info, ucontext_t *ctx) {
  int rva = __get_pib()->sighandrvas[sig - 1];
  if (rva >= kSigactionMinRva)
    ((sigaction_f)(__executable_start + rva))(sig, info, ctx);
}

#endif /* __aarch64__ */
