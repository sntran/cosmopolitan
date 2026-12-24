#include "libc/nt/codegen.h"
.imp	advapi32,__imp_SetSecurityInfo,SetSecurityInfo

	.text.windows
	.ftrace1
SetSecurityInfo:
	.ftrace2
#ifdef __x86_64__
	push	%rbp
	mov	%rsp,%rbp
	mov	__imp_SetSecurityInfo(%rip),%rax
	jmp	__sysv2nt8
#elif defined(__aarch64__)
	adrp	x16,__imp_SetSecurityInfo
	ldr	x16,[x16,#:lo12:__imp_SetSecurityInfo]
	br	x16
#endif
	.endfn	SetSecurityInfo,globl
	.previous
