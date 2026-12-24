#include "libc/nt/codegen.h"
.imp	kernel32,__imp_SetFilePointerEx,SetFilePointerEx

	.text.windows
	.ftrace1
SetFilePointerEx:
	.ftrace2
#ifdef __x86_64__
	push	%rbp
	mov	%rsp,%rbp
	mov	__imp_SetFilePointerEx(%rip),%rax
	jmp	__sysv2nt
#elif defined(__aarch64__)
	adrp	x16,__imp_SetFilePointerEx
	ldr	x16,[x16,#:lo12:__imp_SetFilePointerEx]
	br	x16
#endif
	.endfn	SetFilePointerEx,globl
	.previous
