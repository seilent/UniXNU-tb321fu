	.text
	.globl __ZL6read32mm
	.p2align 2
__ZL6read32mm:
	ldr w0, [x0, x1]
	ret
	.globl __ZL7write32mmj
	.p2align 2
__ZL7write32mmj:
	str wzr, [x0, x1]
	ret
