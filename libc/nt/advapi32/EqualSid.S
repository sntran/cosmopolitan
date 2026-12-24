#include "libc/nt/codegen.h"
.imp	advapi32,__imp_EqualSid,EqualSid

	.text.windows
	.ftrace1
EqualSid:
	.ftrace2
#ifdef __x86_64__
	push	%rbp
	mov	%rsp,%rbp
	mov	__imp_EqualSid(%rip),%rax
	jmp	__sysv2nt
#elif defined(__aarch64__)
	adrp	x16,__imp_EqualSid
	ldr	x16,[x16,#:lo12:__imp_EqualSid]
	br	x16
#endif
	.endfn	EqualSid,globl
	.previous
