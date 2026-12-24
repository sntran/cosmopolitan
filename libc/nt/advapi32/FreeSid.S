#include "libc/nt/codegen.h"
.imp	advapi32,__imp_FreeSid,FreeSid

	.text.windows
	.ftrace1
FreeSid:
	.ftrace2
#ifdef __x86_64__
	push	%rbp
	mov	%rsp,%rbp
	mov	%rdi,%rcx
	sub	$32,%rsp
	call	*__imp_FreeSid(%rip)
	leave
#elif defined(__aarch64__)
	adrp	x16,__imp_FreeSid
	ldr	x16,[x16,#:lo12:__imp_FreeSid]
	br	x16
#endif
	ret
	.endfn	FreeSid,globl
	.previous
