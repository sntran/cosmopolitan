#include "libc/nt/codegen.h"
.imp	advapi32,__imp_RegOpenKeyExA,RegOpenKeyExA

	.text.windows
	.ftrace1
RegOpenKeyExA:
	.ftrace2
#ifdef __x86_64__
	push	%rbp
	mov	%rsp,%rbp
	mov	__imp_RegOpenKeyExA(%rip),%rax
	jmp	__sysv2nt6
#elif defined(__aarch64__)
	adrp	x16,__imp_RegOpenKeyExA
	ldr	x16,[x16,#:lo12:__imp_RegOpenKeyExA]
	br	x16
#endif
	.endfn	RegOpenKeyExA,globl
	.previous
