//
// Copyright (c) 2012-2013, ARM Limited. All rights reserved.
// SPDX-License-Identifier: BSD-2-Clause-Patent
//

#include <AsmMacroLib.h>

ASM_FUNC (PlatformAssemblyInitialize)
  adr   x10, ASM_PFX (gDeadManShim)
  stp   w23, w21, [x10]
  stp   w25, w24, [x10, #8]
  ret

  .align 3
  .global ASM_PFX (gDeadManShim)
ASM_PFX (gDeadManShim):
  .long 0, 0, 0, 0
