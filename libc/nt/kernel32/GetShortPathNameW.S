#include "libc/nt/codegen.h"
.imp	kernel32,__imp_GetShortPathNameW,GetShortPathNameW

	.text.windows
	.ftrace1
GetShortPathName:
	.ftrace2
#ifdef __x86_64__
	push	%rbp
	mov	%rsp,%rbp
	mov	__imp_GetShortPathNameW(%rip),%rax
	jmp	__sysv2nt
#elif defined(__aarch64__)
	adrp	x16,__imp_GetShortPathNameW
	ldr	x16,[x16,#:lo12:__imp_GetShortPathNameW]
	br	x16
#endif
	.endfn	GetShortPathName,globl
	.previous
