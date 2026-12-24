#include "libc/nt/codegen.h"
.imp	advapi32,__imp_SetEntriesInAclW,SetEntriesInAclW

	.text.windows
	.ftrace1
SetEntriesInAcl:
	.ftrace2
#ifdef __x86_64__
	push	%rbp
	mov	%rsp,%rbp
	mov	__imp_SetEntriesInAclW(%rip),%rax
	jmp	__sysv2nt
#elif defined(__aarch64__)
	adrp	x16,__imp_SetEntriesInAclW
	ldr	x16,[x16,#:lo12:__imp_SetEntriesInAclW]
	br	x16
#endif
	.endfn	SetEntriesInAcl,globl
	.previous
