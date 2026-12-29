##
#
#  Copyright (c) 2011 - 2022, ARM Limited. All rights reserved.
#  Copyright (c) 2014, Linaro Limited. All rights reserved.
#  Copyright (c) 2015 - 2020, Intel Corporation. All rights reserved.
#  Copyright (c) 2018, Bingxing Wang. All rights reserved.
#  Copyright (c) Microsoft Corporation.
#
#  SPDX-License-Identifier: BSD-2-Clause-Patent
#
##

[Defines]
  PLATFORM_NAME                  = tb321fu
  PLATFORM_GUID                  = 8FE9FD09-6D59-4EAB-B66A-208AA3AF1E30
  PLATFORM_VERSION               = 0.1
  DSC_SPECIFICATION              = 0x00010005
  OUTPUT_DIRECTORY               = Build/tb321fuPkg
  SUPPORTED_ARCHITECTURES        = AARCH64
  BUILD_TARGETS                  = DEBUG
  SKUID_IDENTIFIER               = DEFAULT
  FLASH_DEFINITION               = tb321fuPkg/tb321fu.fdf
  USE_CUSTOM_DISPLAY_DRIVER      = 0
  SOC_TYPE                       = 2

!if $(USE_CUSTOM_DISPLAY_DRIVER) != 0
  !error tb321fu builds with the ABL scanout only
!endif
!if $(ENABLE_SECUREBOOT) != 0
  !error tb321fu has no UEFI Secure Boot keys
!endif

!include LanaiPkg/LanaiPkg.dsc.inc

[PcdsFixedAtBuild]
  gArmTokenSpaceGuid.PcdSystemMemoryBase|0x80000000

  gArmPlatformTokenSpaceGuid.PcdCPUCoresStackBase|0xA760D000
  gArmPlatformTokenSpaceGuid.PcdCPUCorePrimaryStackSize|0x40000

  gSiliciumPkgTokenSpaceGuid.PcdSmbiosSystemManufacturer|"Lenovo"
  gSiliciumPkgTokenSpaceGuid.PcdSmbiosSystemModel|"Legion Y700 (2025)"
  gSiliciumPkgTokenSpaceGuid.PcdSmbiosSystemRetailModel|"TB321FU"
  gSiliciumPkgTokenSpaceGuid.PcdSmbiosSystemRetailSku|"TB321FU"
  gSiliciumPkgTokenSpaceGuid.PcdSmbiosSystemBoardModel|"TB321FU"

  gSiliciumPkgTokenSpaceGuid.PcdFrameBufferWidth|1600
  gSiliciumPkgTokenSpaceGuid.PcdFrameBufferHeight|2560
  gSiliciumPkgTokenSpaceGuid.PcdFrameBufferColorDepth|32

  gQcomPkgTokenSpaceGuid.PcdPlatformType|"LA"
  gQcomPkgTokenSpaceGuid.PcdBuildXblHobs|FALSE

  gUniXNUPkgTokenSpaceGuid.PcdUniXNUDeviceModel|"TB321FU"

  gTb321fuPkgTokenSpaceGuid.PcdDeadManTimeoutMs|30000
  gTb321fuPkgTokenSpaceGuid.PcdDeadManBudgetSeconds|$(DEAD_MAN_BUDGET)
  gTb321fuPkgTokenSpaceGuid.PcdDeadManBiteProbe|$(DEAD_MAN_BITE_PROBE)
  gTb321fuPkgTokenSpaceGuid.PcdDeadManLandSystem|$(DEAD_MAN_LAND_SYSTEM)

[LibraryClasses]
  MemoryMapLib|tb321fuPkg/Library/MemoryMapLib/MemoryMapLib.inf
  DeadManLib|tb321fuPkg/Library/DeadManLib/DeadManLib.inf
  UniXNULib|UniXNUPkg/Library/UniXNULib/UniXNULib.inf
  FdtLib|MdePkg/Library/BaseFdtLib/BaseFdtLib.inf
!if $(DEAD_MAN_LAND_SYSTEM) == TRUE
  SerialPortLib|MdePkg/Library/BaseSerialPortLibNull/BaseSerialPortLibNull.inf
!endif

[LibraryClasses.common.SEC]
  PlatformSecLib|tb321fuPkg/Library/PlatformSecLib/PlatformSecLib.inf
  PlatformPeiLib|tb321fuPkg/Library/PlatformPeiLib/PlatformPeiLib.inf

[Components]
  UniXNUPkg/Application/UniXNU/UniXNU.inf
  UniXNUPkg/Driver/UniXNUDxe/UniXNUDxe.inf
  UniXNUPkg/Driver/UniXNURamDiskDxe/UniXNURamDiskDxe.inf
  DarwinBootPkg/Driver/DarwinBoot.inf {
    <LibraryClasses>
      NULL|MdeModulePkg/Library/LzmaCustomDecompressLib/LzmaCustomDecompressLib.inf
      ExtractGuidedSectionLib|MdePkg/Library/DxeExtractGuidedSectionLib/DxeExtractGuidedSectionLib.inf
!if $(DEAD_MAN_LAND_SYSTEM) == TRUE
      SerialPortLib|SiliciumPkg/Library/FrameBufferSerialPortLib/FrameBufferSerialPortLib.inf
    <PcdsFixedAtBuild>
      gEfiMdePkgTokenSpaceGuid.PcdDebugPrintErrorLevel|0x80000000
    <BuildOptions>
      *_*_*_CC_FLAGS = -DDARWINBOOT_REFUSAL_WAIT -DDARWINBOOT_CALM
!else
    <BuildOptions>
      *_*_*_CC_FLAGS = -DDARWINBOOT_REFUSAL_WAIT
!endif
  }
  shengPkg/Drivers/ShengKeyInputDxe/ShengKeyInputDxe.inf
!if $(DEAD_MAN_LAND_SYSTEM) == TRUE
  tb321fuPkg/Drivers/Tb321fuDeadManDxe/Tb321fuDeadManDxe.inf {
    <LibraryClasses>
      SerialPortLib|SiliciumPkg/Library/FrameBufferSerialPortLib/FrameBufferSerialPortLib.inf
    <PcdsFixedAtBuild>
      gEfiMdePkgTokenSpaceGuid.PcdDebugPrintErrorLevel|0x80000000
  }
!else
  tb321fuPkg/Drivers/Tb321fuDeadManDxe/Tb321fuDeadManDxe.inf
!endif
