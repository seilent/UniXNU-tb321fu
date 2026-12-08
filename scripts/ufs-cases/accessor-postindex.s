	.text
	.globl __ZL6read32mm
	.p2align 2
__ZL6read32mm:
	ldr w13, [x11], #4
	mov w0, w13
	ret
	.globl __ZL7write32mmj
	.p2align 2
__ZL7write32mmj:
	str w2, [x0, x1]
	ret
