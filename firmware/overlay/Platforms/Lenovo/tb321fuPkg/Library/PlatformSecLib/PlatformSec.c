/**
  Copyright (c) 2011-2012, ARM Limited. All rights reserved.
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <Library/ArmSmmuDetachLib.h>
#include <Library/DeadManLib.h>
#include <Library/PcdLib.h>
#include <Library/PlatformSecLib.h>

VOID
PlatformInitialize (
  VOID
  )
{
  CONST UINT16  MdpStreams[] = { 0x1C00, 0x1C01, 0x1C04, 0x1C06 };

  DeadManSecArm (FixedPcdGet32 (PcdDeadManTimeoutMs));
  ArmSmmuDetach (MdpStreams, ARRAY_SIZE (MdpStreams));
}
