// SPDX-License-Identifier: MIT
#ifndef DEAD_MAN_LIB_H_
#define DEAD_MAN_LIB_H_

#include <Base.h>

#define DEAD_MAN_SDAM_BOOTLOADER  0x04

typedef enum {
  DeadManStepDone,
  DeadManStepNotRun,
  DeadManStepArbiterVersion,
  DeadManStepApidCount,
  DeadManStepPpid,
  DeadManStepOwner,
  DeadManStepType,
  DeadManStepCellRead,
  DeadManStepCellWrite,
  DeadManStepReadBack,
  DeadManStepWatchdogStatus,
  DeadManStepWatchdogSetTime,
  DeadManStepWatchdogEnable,
  DeadManStepCount
} DEAD_MAN_STEP;

typedef struct {
  RETURN_STATUS  Status;
  UINT32         Step;
  UINT32         Version;
  UINT32         Count;
  UINT32         Apid;
  UINT32         Owner;
  UINT8          Type;
  UINT8          Subtype;
  UINT8          Before;
  UINT8          After;
} DEAD_MAN_SDAM;

typedef struct {
  RETURN_STATUS  Status;
  UINT32         Step;
  INT32          Result;
  UINT32         SinceLastPingMs;
} DEAD_MAN_WATCHDOG;

typedef struct {
  UINT32  Dload;
  UINT32  DloadResult;
  UINT32  SdiResult;
  UINT32  ArmResult;
} DEAD_MAN_SHIM_RECORD;

typedef struct {
  DEAD_MAN_SDAM         Sdam;
  DEAD_MAN_WATCHDOG     Watchdog;
  UINT32                TimeoutMs;
  INT32                 DloadResult;
  UINT32                Dload;
  DEAD_MAN_SHIM_RECORD  Shim;
} DEAD_MAN_SEC_RECORD;

RETURN_STATUS
EFIAPI
DeadManSdamRead (
  OUT DEAD_MAN_SDAM  *Sdam
  );

RETURN_STATUS
EFIAPI
DeadManWatchdogStatus (
  OUT UINT32  *SinceLastPingMs
  );

RETURN_STATUS
EFIAPI
DeadManWatchdogPing (
  VOID
  );

VOID
EFIAPI
DeadManSecArm (
  IN UINT32                      TimeoutMs,
  IN BOOLEAN                     LandSystem,
  IN CONST DEAD_MAN_SHIM_RECORD  *Shim
  );

RETURN_STATUS
EFIAPI
DeadManDloadClear (
  OUT UINT32  *Value
  );

CONST DEAD_MAN_SEC_RECORD *
EFIAPI
DeadManSecRecord (
  VOID
  );

#endif
