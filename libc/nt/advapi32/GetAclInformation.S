#include "libc/nt/codegen.h"
.imp	advapi32,__imp_GetAclInformation,GetAclInformation

	.text.windows
	.ftrace1
GetAclInformation:
	.ftrace2
#ifdef __x86_64__
	push	%rbp
	mov	%rsp,%rbp
	mov	__imp_GetAclInformation(%rip),%rax
	jmp	__sysv2nt
#elif defined(__aarch64__)
	adrp	x16,__imp_GetAclInformation
	ldr	x16,[x16,#:lo12:__imp_GetAclInformation]
	br	x16
#endif
	.endfn	GetAclInformation,globl
	.previous
