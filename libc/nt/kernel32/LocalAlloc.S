#include "libc/nt/codegen.h"
.imp	kernel32,__imp_LocalAlloc,LocalAlloc

	.text.windows
	.ftrace1
LocalAlloc:
	.ftrace2
#ifdef __x86_64__
	push	%rbp
	mov	%rsp,%rbp
	mov	__imp_LocalAlloc(%rip),%rax
	jmp	__sysv2nt
#elif defined(__aarch64__)
	adrp	x16,__imp_LocalAlloc
	ldr	x16,[x16,#:lo12:__imp_LocalAlloc]
	br	x16
#endif
	.endfn	LocalAlloc,globl
	.previous
