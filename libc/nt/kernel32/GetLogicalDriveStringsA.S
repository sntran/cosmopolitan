#include "libc/nt/codegen.h"
.imp	kernel32,__imp_GetLogicalDriveStringsA,GetLogicalDriveStringsA

	.text.windows
	.ftrace1
GetLogicalDriveStringsA:
	.ftrace2
#ifdef __x86_64__
	push	%rbp
	mov	%rsp,%rbp
	mov	__imp_GetLogicalDriveStringsA(%rip),%rax
	jmp	__sysv2nt
#elif defined(__aarch64__)
	adrp	x16,__imp_GetLogicalDriveStringsA
	ldr	x16,[x16,#:lo12:__imp_GetLogicalDriveStringsA]
	br	x16
#endif
	.endfn	GetLogicalDriveStringsA,globl
	.previous
