#include "libc/nt/codegen.h"
.imp	advapi32,__imp_GetAce,GetAce

	.text.windows
	.ftrace1
GetAce:
	.ftrace2
#ifdef __x86_64__
	push	%rbp
	mov	%rsp,%rbp
	mov	__imp_GetAce(%rip),%rax
	jmp	__sysv2nt
#elif defined(__aarch64__)
	adrp	x16,__imp_GetAce
	ldr	x16,[x16,#:lo12:__imp_GetAce]
	br	x16
#endif
	.endfn	GetAce,globl
	.previous
