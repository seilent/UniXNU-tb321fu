// SPDX-License-Identifier: MIT
#include <sys/param.h>
#include <sys/errno.h>
#include <machine/bus.h>
#include <dev/pci/pcivar.h>
#include "Inner.h"

#define CONFIG_BYTES 0x1000
#define CAPABILITY_POINTER 0x34
#define CAPABILITIES 48
#define MESSAGE_COUNT_BITS 0x00700000
#define BAR_BASE 0x60400000
#define BAR_BYTES 0x200000

static int (*interrupt)(void *);
static void *interrupt_argument;

uint32_t
bus_space_read_4(bus_space_tag_t tag, bus_space_handle_t handle, bus_size_t offset)
{
	if (offset > BAR_BYTES - 4 || (offset & 3)) {
		wifiEnd("a register outside the chip");
	}
	return wifiRegisterGet((uint32_t)offset);
}

void
bus_space_write_4(bus_space_tag_t tag, bus_space_handle_t handle, bus_size_t offset, uint32_t value)
{
	if (offset > BAR_BYTES - 4 || (offset & 3)) {
		wifiEnd("a register outside the chip");
	}
	wifiRegisterPut((uint32_t)offset, value);
}

pcireg_t
pci_conf_read(pci_chipset_tag_t chip, pcitag_t tag, int offset)
{
	if (offset < 0 || offset > CONFIG_BYTES - 4 || (offset & 3)) {
		wifiEnd("a word outside the configuration");
	}
	return wifiConfigGet((uint32_t)offset);
}

void
pci_conf_write(pci_chipset_tag_t chip, pcitag_t tag, int offset, pcireg_t value)
{
	if (offset < 0 || offset > CONFIG_BYTES - 4 || (offset & 3)) {
		wifiEnd("a word outside the configuration");
	}
	wifiConfigPut((uint32_t)offset, value);
}

int
pci_matchbyid(struct pci_attach_args *arguments, const struct pci_matchid *ids, int count)
{
	for (int index = 0; index < count; index++) {
		if (PCI_VENDOR(arguments->pa_id) == ids[index].pm_vid && PCI_PRODUCT(arguments->pa_id) == ids[index].pm_pid) {
			return 1;
		}
	}
	return 0;
}

int
pci_get_capability(pci_chipset_tag_t chip, pcitag_t tag, int id, int *offset, pcireg_t *value)
{
	int at = (int)(pci_conf_read(chip, tag, CAPABILITY_POINTER) & 0xfc);

	for (int seen = 0; at >= 0x40 && seen < CAPABILITIES; seen++) {
		const pcireg_t word = pci_conf_read(chip, tag, at);

		if (word == UINT32_MAX) {
			return 0;
		}
		if ((int)(word & 0xff) == id) {
			if (offset != NULL) {
				*offset = at;
			}
			if (value != NULL) {
				*value = word;
			}
			return 1;
		}
		at = (int)(word >> 8 & 0xfc);
	}
	return 0;
}

pcireg_t
pci_mapreg_type(pci_chipset_tag_t chip, pcitag_t tag, int offset)
{
	return pci_conf_read(chip, tag, offset) & 0xf;
}

int
pci_mapreg_map(struct pci_attach_args *arguments, int offset, pcireg_t type, int flags, bus_space_tag_t *tag,
    bus_space_handle_t *handle, bus_addr_t *base, bus_size_t *size, bus_size_t most)
{
	if (offset != PCI_MAPREG_START || (pci_conf_read(arguments->pa_pc, arguments->pa_tag, offset) & ~0xfU) != BAR_BASE) {
		return EINVAL;
	}
	*tag = NULL;
	*handle = 0;
	*base = BAR_BASE;
	*size = BAR_BYTES;
	return 0;
}

int
pci_set_powerstate(pci_chipset_tag_t chip, pcitag_t tag, int state)
{
	return PCI_PMCSR_STATE_D0;
}

int
pci_intr_enable_msivec(struct pci_attach_args *arguments, int count)
{
	return 1;
}

int
pci_intr_map(struct pci_attach_args *arguments, pci_intr_handle_t *handle)
{
	return 1;
}

int
pci_intr_map_msivec(struct pci_attach_args *arguments, int vector, pci_intr_handle_t *handle)
{
	return 1;
}

int
pci_intr_map_msi(struct pci_attach_args *arguments, pci_intr_handle_t *handle)
{
	pcireg_t word;
	int at;

	if (!pci_get_capability(arguments->pa_pc, arguments->pa_tag, PCI_CAP_MSI, &at, &word)) {
		return 1;
	}
	pci_conf_write(arguments->pa_pc, arguments->pa_tag, at + PCI_MSI_MC, word & ~(MESSAGE_COUNT_BITS | PCI_MSI_MC_MSIE));
	pci_conf_write(arguments->pa_pc, arguments->pa_tag, at + PCI_MSI_MA, WIFI_MESSAGE_TARGET);
	if (word & PCI_MSI_MC_C64) {
		pci_conf_write(arguments->pa_pc, arguments->pa_tag, at + PCI_MSI_MAU32, 0);
		pci_conf_write(arguments->pa_pc, arguments->pa_tag, at + PCI_MSI_MD64, 0);
	} else {
		pci_conf_write(arguments->pa_pc, arguments->pa_tag, at + PCI_MSI_MD32, 0);
	}
	*handle = 0;
	return pci_conf_read(arguments->pa_pc, arguments->pa_tag, at + PCI_MSI_MA) != WIFI_MESSAGE_TARGET;
}

const char *
pci_intr_string(pci_chipset_tag_t chip, pci_intr_handle_t handle)
{
	return "msi";
}

void *
pci_intr_establish(pci_chipset_tag_t chip, pci_intr_handle_t handle, int level, int (*function)(void *), void *argument,
    const char *name)
{
	if (interrupt != NULL) {
		return NULL;
	}
	interrupt = function;
	interrupt_argument = argument;
	return &interrupt;
}

void
pci_intr_disestablish(pci_chipset_tag_t chip, void *cookie)
{
	interrupt = NULL;
}

void
wifiInterrupt(void)
{
	if (interrupt != NULL) {
		(void)interrupt(interrupt_argument);
	}
}
