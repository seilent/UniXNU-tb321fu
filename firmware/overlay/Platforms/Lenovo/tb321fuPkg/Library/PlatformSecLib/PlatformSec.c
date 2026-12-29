/**
  Copyright (c) 2011-2012, ARM Limited. All rights reserved.
  SPDX-License-Identifier: BSD-2-Clause-Patent
**/

#include <DeadManShared.h>
#include <Library/ArmSmmuDetachLib.h>
#include <Library/DeadManLib.h>
#include <Library/PcdLib.h>
#include <Library/PlatformSecLib.h>

extern DEAD_MAN_SHIM_RECORD  gDeadManShim;

STATIC_ASSERT (sizeof (DEAD_MAN_SHIM_RECORD) == 16, "PlatformHelper.S stores 16 bytes");
STATIC_ASSERT (OFFSET_OF (DEAD_MAN_SHIM_RECORD, DloadResult) == 4, "PlatformHelper.S stores w21 at 4");
STATIC_ASSERT (OFFSET_OF (DEAD_MAN_SHIM_RECORD, SdiResult) == 8, "PlatformHelper.S stores w25 at 8");
STATIC_ASSERT (OFFSET_OF (DEAD_MAN_SHIM_RECORD, ArmResult) == 12, "PlatformHelper.S stores w24 at 12");

STATIC
VOID
PaintBand (
  IN UINTN   Band,
  IN UINT32  Color
  )
{
  volatile UINT32  *Pixel;
  volatile UINT32  *End;

  Pixel = (volatile UINT32 *)(UINTN)(DEAD_MAN_BAND_BASE + Band * DEAD_MAN_BAND_BYTES);
  End   = Pixel + DEAD_MAN_BAND_BYTES / sizeof (UINT32);
  while (Pixel < End) {
    *Pixel++ = Color;
  }
}

VOID
PlatformInitialize (
  VOID
  )
{
  CONST UINT16               MdpStreams[] = { 0x1C00, 0x1C01, 0x1C04, 0x1C06 };
  CONST DEAD_MAN_SEC_RECORD  *Sec;
  CONST BOOLEAN              Calm = FixedPcdGetBool (PcdDeadManLandSystem);
  UINT32                     Color;

  if (!Calm) {
    PaintBand (DEAD_MAN_BAND_SEC_C, DEAD_MAN_BAND_YELLOW);
  }

  DeadManSecArm (FixedPcdGet32 (PcdDeadManTimeoutMs), FixedPcdGetBool (PcdDeadManLandSystem), &gDeadManShim);
  Sec   = DeadManSecRecord ();
  Color = DEAD_MAN_BAND_MAGENTA;
  if (RETURN_ERROR (Sec->Watchdog.Status)) {
    Color = DEAD_MAN_BAND_RED;
  } else if (RETURN_ERROR (Sec->Sdam.Status) || (Sec->DloadResult != 0) || ((Sec->Dload & DEAD_MAN_DLOAD_MASK) != 0)) {
    Color = DEAD_MAN_BAND_ORANGE;
  }

  if (!Calm || (Color != DEAD_MAN_BAND_MAGENTA)) {
    PaintBand (DEAD_MAN_BAND_SEC_ARM, Color);
  }

  ArmSmmuDetach (MdpStreams, ARRAY_SIZE (MdpStreams));
  if (!Calm) {
    PaintBand (DEAD_MAN_BAND_SEC_SMMU, DEAD_MAN_BAND_WHITE);
  }
}
