// SPDX-License-Identifier: GPL-2.0-or-later
#include <Uefi.h>
#include <DeadManShared.h>
#include <Guid/EventGroup.h>
#include <IndustryStandard/ArmStdSmc.h>
#include <Library/ArmGenericTimerCounterLib.h>
#include <Library/ArmLib.h>
#include <Library/ArmMonitorLib.h>
#include <Library/BaseLib.h>
#include <Library/DeadManLib.h>
#include <Library/DebugLib.h>
#include <Library/HobLib.h>
#include <Library/PcdLib.h>
#include <Library/UefiBootServicesTableLib.h>

#define DEAD_MAN_PERIOD_SECONDS  2
#define DEAD_MAN_PERIOD          (DEAD_MAN_PERIOD_SECONDS * 10000000ULL)
#define BITE_PROBE_SECONDS       120

STATIC CONST CHAR8  *mSteps[DeadManStepCount] = {
  "done",
  "not run",
  "arbiter version",
  "apid count",
  "ppid 0x071",
  "owner",
  "type",
  "cell read",
  "cell write",
  "read back",
  "watchdog status",
  "watchdog set time",
  "watchdog enable"
};

STATIC EFI_EVENT  mPingEvent;
STATIC EFI_EVENT  mExitEvent;
STATIC UINT32     mPings;
STATIC UINT32     mPingLimit;
STATIC BOOLEAN    mPingFailed;

STATIC
CONST CHAR8 *
StepName (
  IN UINT32  Step
  )
{
  return (Step < DeadManStepCount) ? mSteps[Step] : "unknown";
}

STATIC
UINTN
Level (
  IN RETURN_STATUS  Status
  )
{
  return RETURN_ERROR (Status) ? DEBUG_ERROR : DEBUG_WARN;
}

STATIC
VOID
LogSdam (
  IN CONST CHAR8          *Stage,
  IN CONST DEAD_MAN_SDAM  *Sdam
  )
{
  DEBUG ((
    Level (Sdam->Status),
    "DeadMan: %a sdam %r at %a, arbiter 0x%08x, apids %u, apid %u, owner %u, type 0x%02x/0x%02x, cell 0x%02x -> 0x%02x\n",
    Stage,
    Sdam->Status,
    StepName (Sdam->Step),
    Sdam->Version,
    Sdam->Count,
    Sdam->Apid,
    Sdam->Owner,
    Sdam->Type,
    Sdam->Subtype,
    Sdam->Before,
    Sdam->After
    ));
}

STATIC
VOID
Ping (
  VOID
  )
{
  RETURN_STATUS  Status;

  Status = DeadManWatchdogPing ();
  if (RETURN_ERROR (Status) && !mPingFailed) {
    mPingFailed = TRUE;
    DEBUG ((DEBUG_ERROR, "DeadMan: ping failed (%r) after %u pings\n", Status, mPings));
  }
}

STATIC
VOID
EFIAPI
DeadManPing (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  if (mPings >= mPingLimit) {
    gBS->SetTimer (mPingEvent, TimerCancel, 0);
    DEBUG ((
      DEBUG_WARN,
      "DeadMan: firmware budget spent after %u pings, the watchdog bites %u ms after the last one\n",
      mPings,
      FixedPcdGet32 (PcdDeadManTimeoutMs)
      ));
    return;
  }

  Ping ();
  mPings++;
}

STATIC
VOID
EFIAPI
DeadManExitBootServices (
  IN EFI_EVENT  Event,
  IN VOID       *Context
  )
{
  Ping ();
}

STATIC
VOID
BiteProbe (
  VOID
  )
{
  ARM_MONITOR_ARGS  Args;
  UINT64            Start;
  UINT64            Ticks;

  DEBUG ((
    DEBUG_WARN,
    "DeadMan: bite probe, interrupts masked, the watchdog bites %u ms after the last ping, else PSCI SYSTEM_RESET in %u s\n",
    FixedPcdGet32 (PcdDeadManTimeoutMs),
    BITE_PROBE_SECONDS
    ));

  ArmDisableInterrupts ();
  Ticks = MultU64x32 (ArmGenericTimerGetTimerFreq (), BITE_PROBE_SECONDS);
  Start = ArmGenericTimerGetSystemCount ();
  while (ArmGenericTimerGetSystemCount () - Start < Ticks) {
  }

  DEBUG ((DEBUG_ERROR, "DeadMan: bite probe, no bite in %u s, PSCI SYSTEM_RESET\n", BITE_PROBE_SECONDS));
  Args.Arg0 = ARM_SMC_ID_PSCI_SYSTEM_RESET;
  ArmMonitorCall (&Args);
  DEBUG ((DEBUG_ERROR, "DeadMan: PSCI SYSTEM_RESET returned %d\n", (INT32)Args.Arg0));
  CpuDeadLoop ();
}

EFI_STATUS
EFIAPI
Tb321fuDeadManDxeEntry (
  IN EFI_HANDLE        ImageHandle,
  IN EFI_SYSTEM_TABLE  *SystemTable
  )
{
  EFI_STATUS           Status;
  EFI_HOB_GUID_TYPE    *Hob;
  DEAD_MAN_SEC_RECORD  *Sec;
  DEAD_MAN_SDAM        Sdam;
  RETURN_STATUS        WatchdogStatus;
  UINT32               Since;

  Hob = GetFirstGuidHob (&gTb321fuDeadManSecHobGuid);
  if ((Hob == NULL) || (GET_GUID_HOB_DATA_SIZE (Hob) != sizeof (DEAD_MAN_SEC_RECORD))) {
    DEBUG ((DEBUG_ERROR, "DeadMan: no SEC record\n"));
  } else {
    Sec = GET_GUID_HOB_DATA (Hob);
    LogSdam ("SEC", &Sec->Sdam);
    DEBUG ((
      Level (Sec->Watchdog.Status),
      "DeadMan: SEC watchdog %r at %a (smc %d), %u ms, last ping %u ms before\n",
      Sec->Watchdog.Status,
      StepName (Sec->Watchdog.Step),
      Sec->Watchdog.Result,
      Sec->TimeoutMs,
      Sec->Watchdog.SinceLastPingMs
      ));
    DEBUG ((
      ((Sec->Shim.DloadResult != 0) || (Sec->Shim.SdiResult != 0) || (Sec->Shim.ArmResult != 0) ||
       (Sec->DloadResult != 0) || ((Sec->Dload & DEAD_MAN_DLOAD_MASK) != 0)) ? DEBUG_ERROR : DEBUG_WARN,
      "DeadMan: download mode word 0x%08x from the ABL, 0x%08x in SEC (shim smc 0x%x, SEC smc %d), SDI smc 0x%x, shim arm smc 0x%x\n",
      Sec->Shim.Dload,
      Sec->Dload,
      Sec->Shim.DloadResult,
      Sec->DloadResult,
      Sec->Shim.SdiResult,
      Sec->Shim.ArmResult
      ));
  }

  DeadManSdamRead (&Sdam);
  LogSdam ("DXE", &Sdam);

  Since          = 0;
  WatchdogStatus = DeadManWatchdogStatus (&Since);
  DEBUG ((Level (WatchdogStatus), "DeadMan: DXE watchdog %r, last ping %u ms ago\n", WatchdogStatus, Since));
  Ping ();

  if (FixedPcdGetBool (PcdDeadManBiteProbe)) {
    BiteProbe ();
  }

  mPingLimit = FixedPcdGet32 (PcdDeadManBudgetSeconds) / DEAD_MAN_PERIOD_SECONDS;

  Status = gBS->CreateEvent (EVT_TIMER | EVT_NOTIFY_SIGNAL, TPL_CALLBACK, DeadManPing, NULL, &mPingEvent);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "DeadMan: no ping timer (%r)\n", Status));
    return Status;
  }

  Status = gBS->SetTimer (mPingEvent, TimerPeriodic, DEAD_MAN_PERIOD);
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "DeadMan: ping timer not set (%r)\n", Status));
    gBS->CloseEvent (mPingEvent);
    return Status;
  }

  Status = gBS->CreateEventEx (
                  EVT_NOTIFY_SIGNAL,
                  TPL_CALLBACK,
                  DeadManExitBootServices,
                  NULL,
                  &gEfiEventExitBootServicesGuid,
                  &mExitEvent
                  );
  if (EFI_ERROR (Status)) {
    DEBUG ((DEBUG_ERROR, "DeadMan: no ExitBootServices ping (%r)\n", Status));
    gBS->CloseEvent (mPingEvent);
    return Status;
  }

  DEBUG ((
    DEBUG_WARN,
    "DeadMan: pinging every %u s for %u s, then at ExitBootServices\n",
    DEAD_MAN_PERIOD_SECONDS,
    FixedPcdGet32 (PcdDeadManBudgetSeconds)
    ));
  return EFI_SUCCESS;
}
