// SPDX-License-Identifier: MIT
#pragma once
#include <shim/kern.h>

typedef uint32_t pcireg_t;

#define PCI_VENDOR(id) ((id) & 0xffff)
#define PCI_PRODUCT(id) (((id) >> 16) & 0xffff)
#define PCI_COMMAND_STATUS_REG 0x04
#define PCI_COMMAND_MASTER_ENABLE 0x00000004
#define PCI_MAPREG_START 0x10
#define PCI_SUBSYS_ID_REG 0x2c
#define PCI_CAP_MSI 0x05
#define PCI_CAP_PCIEXPRESS 0x10
#define PCI_MSI_MC 0x00
#define PCI_MSI_MC_MSIE 0x00010000
#define PCI_MSI_MC_C64 0x00800000
#define PCI_MSI_MA 0x04
#define PCI_MSI_MAU32 0x08
#define PCI_MSI_MD32 0x08
#define PCI_MSI_MD64 0x0c
#define PCI_PCIE_LCSR 0x10
#define PCI_PCIE_LCSR_ASPM_L0S 0x00000001
#define PCI_PCIE_LCSR_ASPM_L1 0x00000002
#define PCI_PMCSR_STATE_D0 0
