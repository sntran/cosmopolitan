#include "libc/nt/codegen.h"
.imp	advapi32,__imp_AddAce,AddAce

	.text.windows
	.ftrace1
AddAce:
	.ftrace2
#ifdef __x86_64__
	push	%rbp
	mov	%rsp,%rbp
	mov	__imp_AddAce(%rip),%rax
	jmp	__sysv2nt6
#elif defined(__aarch64__)
	adrp	x16,__imp_AddAce
	ldr	x16,[x16,#:lo12:__imp_AddAce]
	br	x16
#endif
	.endfn	AddAce,globl
	.previous
