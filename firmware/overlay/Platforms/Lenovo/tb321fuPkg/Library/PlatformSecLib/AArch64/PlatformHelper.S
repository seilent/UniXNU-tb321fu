//
// Copyright (c) 2012-2013, ARM Limited. All rights reserved.
// SPDX-License-Identifier: BSD-2-Clause-Patent
//

#include <AsmMacroLib.h>
#include <DeadManShared.h>

ASM_FUNC (PlatformAssemblyInitialize)
  adr   x10, ASM_PFX (gDeadManShim)
  stp   w23, w21, [x10]
  stp   w25, w24, [x10, #8]
  MOV32 (x10, DEAD_MAN_BAND_BASE + DEAD_MAN_BAND_SEC_ENTRY * DEAD_MAN_BAND_BYTES)
  MOV32 (x11, DEAD_MAN_BAND_BASE + (DEAD_MAN_BAND_SEC_ENTRY + 1) * DEAD_MAN_BAND_BYTES)
  MOV32 (w12, DEAD_MAN_BAND_CYAN)
1:
  stp   w12, w12, [x10], #8
  cmp   x10, x11
  b.lo  1b
  dsb   sy
  ret

  .align 3
  .global ASM_PFX (gDeadManShim)
ASM_PFX (gDeadManShim):
  .long 0, 0, 0, 0
