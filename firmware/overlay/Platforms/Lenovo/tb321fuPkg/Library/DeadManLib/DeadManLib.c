// SPDX-License-Identifier: MIT
#include <Base.h>
#include <DeadManShared.h>
#include <Library/ArmSmcLib.h>
#include <Library/BaseMemoryLib.h>
#include <Library/DeadManLib.h>
#include <Library/IoLib.h>

#define SPMI_CORE             0x0C400000
#define SPMI_CNFG             0x0C42D000
#define SPMI_OBSRVR           0x0C440000
#define SPMI_CHNLS            0x0C500000
#define SPMI_EE               0
#define SPMI_VERSION_MIN      0x70000000
#define SPMI_VERSION_END      0x80000000
#define SPMI_FEATURES         0x04
#define SPMI_APID_MASK        0x7FF
#define SPMI_APID_MAX         1024
#define SPMI_APID_MAP         0x2000
#define SPMI_OWNER_MASK       0x7
#define SPMI_PPID_SHIFT       8
#define SPMI_PPID_MASK        0xFFF
#define SPMI_OBS_EE_STRIDE    0x8000
#define SPMI_OBS_APID_STRIDE  0x20
#define SPMI_CHNL_STRIDE      0x1000
#define SPMI_CMD              0x00
#define SPMI_STATUS           0x08
#define SPMI_WDATA0           0x10
#define SPMI_RDATA0           0x18
#define SPMI_OP_EXT_WRITEL    0
#define SPMI_OP_EXT_READL     1
#define SPMI_STATUS_DONE      BIT0
#define SPMI_STATUS_ERRORS    (BIT1 | BIT2 | BIT3)
#define SPMI_POLLS            100000

#define SDAM_PPID             0x071
#define SDAM_TYPE_REG         0x04
#define SDAM_SUBTYPE_REG      0x05
#define SDAM_TYPE             0x2E
#define SDAM_SUBTYPE          0x01
#define SDAM_REBOOT_CELL      0x48
#define SDAM_REBOOT_KEEP      0x01

#define GUNYAH_WDT_CONTROL    0x86000005
#define GUNYAH_WDT_STATUS     0x86000006
#define GUNYAH_WDT_PING       0x86000007
#define GUNYAH_WDT_SET_TIME   0x86000008
#define GUNYAH_WDT_ENABLE     (BIT1 | BIT0)
#define GUNYAH_WDT_DISABLE    BIT1

STATIC DEAD_MAN_SEC_RECORD  mSecRecord = {
  { RETURN_NOT_STARTED, DeadManStepNotRun, 0, 0, 0, 0, 0, 0, 0, 0 },
  { RETURN_NOT_STARTED, DeadManStepNotRun, 0, 0 },
  0
};

STATIC
UINT32
SpmiOwner (
  IN UINT32  Apid
  )
{
  return MmioRead32 (SPMI_CNFG + 4 * Apid) & SPMI_OWNER_MASK;
}

STATIC
UINT32
SpmiCommand (
  IN UINT32  Opcode,
  IN UINT8   Register
  )
{
  return (Opcode << 27) | ((UINT32)Register << 4);
}

STATIC
RETURN_STATUS
SpmiWait (
  IN UINTN  Channel
  )
{
  UINT32  Status;
  UINT32  Poll;

  for (Poll = 0; Poll < SPMI_POLLS; Poll++) {
    Status = MmioRead32 (Channel + SPMI_STATUS);
    if ((Status & SPMI_STATUS_DONE) != 0) {
      return ((Status & SPMI_STATUS_ERRORS) != 0) ? RETURN_DEVICE_ERROR : RETURN_SUCCESS;
    }
  }

  return RETURN_TIMEOUT;
}

STATIC
RETURN_STATUS
SpmiRead8 (
  IN  UINT32  Apid,
  IN  UINT8   Register,
  OUT UINT8   *Value
  )
{
  UINTN          Channel;
  RETURN_STATUS  Status;

  Channel = SPMI_OBSRVR + SPMI_OBS_EE_STRIDE * SPMI_EE + SPMI_OBS_APID_STRIDE * Apid;
  MmioWrite32 (Channel + SPMI_CMD, SpmiCommand (SPMI_OP_EXT_READL, Register));
  Status = SpmiWait (Channel);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  *Value = (UINT8)MmioRead32 (Channel + SPMI_RDATA0);
  return RETURN_SUCCESS;
}

STATIC
RETURN_STATUS
SpmiWrite8 (
  IN UINT32  Apid,
  IN UINT8   Register,
  IN UINT8   Value
  )
{
  UINTN  Channel;

  Channel = SPMI_CHNLS + SPMI_CHNL_STRIDE * Apid;
  MmioWrite32 (Channel + SPMI_WDATA0, Value);
  MmioWrite32 (Channel + SPMI_CMD, SpmiCommand (SPMI_OP_EXT_WRITEL, Register));
  return SpmiWait (Channel);
}

STATIC
RETURN_STATUS
SdamOpen (
  OUT DEAD_MAN_SDAM  *Sdam
  )
{
  RETURN_STATUS  Status;
  UINT32         Index;
  UINT32         Map;
  BOOLEAN        Found;

  ZeroMem (Sdam, sizeof (*Sdam));

  Sdam->Step    = DeadManStepArbiterVersion;
  Sdam->Version = MmioRead32 (SPMI_CORE);
  if ((Sdam->Version < SPMI_VERSION_MIN) || (Sdam->Version >= SPMI_VERSION_END)) {
    return RETURN_UNSUPPORTED;
  }

  Sdam->Step  = DeadManStepApidCount;
  Sdam->Count = MmioRead32 (SPMI_CORE + SPMI_FEATURES) & SPMI_APID_MASK;
  if ((Sdam->Count == 0) || (Sdam->Count > SPMI_APID_MAX)) {
    return RETURN_UNSUPPORTED;
  }

  Sdam->Step = DeadManStepPpid;
  Found      = FALSE;
  for (Index = 0; Index < Sdam->Count; Index++) {
    Map = MmioRead32 (SPMI_CORE + SPMI_APID_MAP + 4 * Index);
    if ((Map == 0) || (((Map >> SPMI_PPID_SHIFT) & SPMI_PPID_MASK) != SDAM_PPID)) {
      continue;
    }

    if (!Found || (SpmiOwner (Index) == SPMI_EE)) {
      Sdam->Apid = Index;
      Found      = TRUE;
    }
  }

  if (!Found) {
    return RETURN_NOT_FOUND;
  }

  Sdam->Step  = DeadManStepOwner;
  Sdam->Owner = SpmiOwner (Sdam->Apid);
  if (Sdam->Owner != SPMI_EE) {
    return RETURN_ACCESS_DENIED;
  }

  Sdam->Step = DeadManStepType;
  Status     = SpmiRead8 (Sdam->Apid, SDAM_TYPE_REG, &Sdam->Type);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  Status = SpmiRead8 (Sdam->Apid, SDAM_SUBTYPE_REG, &Sdam->Subtype);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  if ((Sdam->Type != SDAM_TYPE) || (Sdam->Subtype != SDAM_SUBTYPE)) {
    return RETURN_DEVICE_ERROR;
  }

  Sdam->Step  = DeadManStepCellRead;
  Status      = SpmiRead8 (Sdam->Apid, SDAM_REBOOT_CELL, &Sdam->Before);
  Sdam->After = Sdam->Before;
  return Status;
}

STATIC
RETURN_STATUS
SdamPreset (
  IN  UINT8          Reason,
  OUT DEAD_MAN_SDAM  *Sdam
  )
{
  RETURN_STATUS  Status;
  UINT8          Next;

  Status = SdamOpen (Sdam);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  Next = (UINT8)((Sdam->Before & SDAM_REBOOT_KEEP) | Reason);
  if (Next != Sdam->Before) {
    Sdam->Step = DeadManStepCellWrite;
    Status     = SpmiWrite8 (Sdam->Apid, SDAM_REBOOT_CELL, Next);
    if (RETURN_ERROR (Status)) {
      return Status;
    }
  }

  Sdam->Step = DeadManStepReadBack;
  Status     = SpmiRead8 (Sdam->Apid, SDAM_REBOOT_CELL, &Sdam->After);
  if (RETURN_ERROR (Status)) {
    return Status;
  }

  if (Sdam->After != Next) {
    return RETURN_ABORTED;
  }

  Sdam->Step = DeadManStepDone;
  return RETURN_SUCCESS;
}

RETURN_STATUS
EFIAPI
DeadManSdamRead (
  OUT DEAD_MAN_SDAM  *Sdam
  )
{
  Sdam->Status = SdamOpen (Sdam);
  if (!RETURN_ERROR (Sdam->Status)) {
    Sdam->Step = DeadManStepDone;
  }

  return Sdam->Status;
}

STATIC
INT32
WatchdogStatus (
  OUT UINT32  *SinceLastPingMs
  )
{
  UINTN  Arg1;
  UINTN  Arg2;
  UINTN  Arg3;
  INT32  Result;

  Arg2             = 0;
  Result           = (INT32)(UINT32)ArmCallSmc0 (GUNYAH_WDT_STATUS, &Arg1, &Arg2, &Arg3);
  *SinceLastPingMs = (UINT32)Arg2;
  return Result;
}

RETURN_STATUS
EFIAPI
DeadManWatchdogStatus (
  OUT UINT32  *SinceLastPingMs
  )
{
  return (WatchdogStatus (SinceLastPingMs) != 0) ? RETURN_UNSUPPORTED : RETURN_SUCCESS;
}

STATIC
RETURN_STATUS
WatchdogArm (
  IN  UINT32             TimeoutMs,
  OUT DEAD_MAN_WATCHDOG  *Watchdog
  )
{
  UINTN  Arg1;
  UINTN  Arg2;

  ZeroMem (Watchdog, sizeof (*Watchdog));

  Watchdog->Step   = DeadManStepWatchdogStatus;
  Watchdog->Result = WatchdogStatus (&Watchdog->SinceLastPingMs);
  if (Watchdog->Result != 0) {
    return RETURN_UNSUPPORTED;
  }

  Arg1 = GUNYAH_WDT_DISABLE;
  ArmCallSmc1 (GUNYAH_WDT_CONTROL, &Arg1, NULL, NULL);

  Watchdog->Step   = DeadManStepWatchdogSetTime;
  Arg1             = TimeoutMs;
  Arg2             = TimeoutMs;
  Watchdog->Result = (INT32)(UINT32)ArmCallSmc2 (GUNYAH_WDT_SET_TIME, &Arg1, &Arg2, NULL);
  if (Watchdog->Result != 0) {
    return RETURN_DEVICE_ERROR;
  }

  Watchdog->Step   = DeadManStepWatchdogEnable;
  Arg1             = GUNYAH_WDT_ENABLE;
  Watchdog->Result = (INT32)(UINT32)ArmCallSmc1 (GUNYAH_WDT_CONTROL, &Arg1, NULL, NULL);
  if (Watchdog->Result != 0) {
    return RETURN_DEVICE_ERROR;
  }

  Watchdog->Step = DeadManStepDone;
  return RETURN_SUCCESS;
}

RETURN_STATUS
EFIAPI
DeadManWatchdogPing (
  VOID
  )
{
  return ((UINT32)ArmCallSmc0 (GUNYAH_WDT_PING, NULL, NULL, NULL) != 0) ? RETURN_DEVICE_ERROR : RETURN_SUCCESS;
}

STATIC
INT32
DloadRead (
  OUT UINT32  *Value
  )
{
  UINTN  Arg1;
  UINTN  Arg2;
  INT32  Result;

  Arg1   = 1;
  Arg2   = DEAD_MAN_DLOAD_ADDR;
  Result = (INT32)(UINT32)ArmCallSmc2 (DEAD_MAN_SCM_IO_READ, &Arg1, &Arg2, NULL);
  *Value = (UINT32)Arg1;
  return Result;
}

RETURN_STATUS
EFIAPI
DeadManDloadClear (
  OUT UINT32  *Value
  )
{
  UINTN  Arg1;
  UINTN  Arg2;
  UINTN  Arg3;

  if (DloadRead (Value) != 0) {
    return RETURN_DEVICE_ERROR;
  }

  if ((*Value & DEAD_MAN_DLOAD_MASK) == 0) {
    return RETURN_SUCCESS;
  }

  Arg1 = 2;
  Arg2 = DEAD_MAN_DLOAD_ADDR;
  Arg3 = *Value & ~(UINT32)DEAD_MAN_DLOAD_MASK;
  ArmCallSmc3 (DEAD_MAN_SCM_IO_WRITE, &Arg1, &Arg2, &Arg3);
  if ((DloadRead (Value) != 0) || ((*Value & DEAD_MAN_DLOAD_MASK) != 0)) {
    return RETURN_DEVICE_ERROR;
  }

  return RETURN_SUCCESS;
}

VOID
EFIAPI
DeadManSecArm (
  IN UINT32                      TimeoutMs,
  IN BOOLEAN                     LandSystem,
  IN CONST DEAD_MAN_SHIM_RECORD  *Shim
  )
{
  mSecRecord.Shim            = *Shim;
  mSecRecord.TimeoutMs       = TimeoutMs;
  mSecRecord.DloadResult     = DloadRead (&mSecRecord.Dload);
  mSecRecord.Sdam.Status     = SdamPreset (LandSystem ? 0 : DEAD_MAN_SDAM_BOOTLOADER, &mSecRecord.Sdam);
  mSecRecord.Watchdog.Status = WatchdogArm (TimeoutMs, &mSecRecord.Watchdog);
}

CONST DEAD_MAN_SEC_RECORD *
EFIAPI
DeadManSecRecord (
  VOID
  )
{
  return &mSecRecord;
}
