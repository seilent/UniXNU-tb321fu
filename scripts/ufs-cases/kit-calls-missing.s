	.text
	.globl _kit_caller
	.p2align 2
_kit_caller:
	bl _ArmSmmu4KBuild
	bl _ArmSmmu4KEncodeContext
	ret
