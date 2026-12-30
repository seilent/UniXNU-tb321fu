// SPDX-License-Identifier: MIT
#pragma once
#include <machine/bus.h>
#include <dev/pci/pcireg.h>

struct shim_pci;

typedef struct shim_pci *pci_chipset_tag_t;
typedef uint32_t pcitag_t;
typedef int pci_intr_handle_t;

struct pci_attach_args {
	bus_dma_tag_t pa_dmat;
	pci_chipset_tag_t pa_pc;
	pcitag_t pa_tag;
	pcireg_t pa_id;
};

struct pci_matchid {
	uint16_t pm_vid, pm_pid;
};

int pci_matchbyid(struct pci_attach_args *, const struct pci_matchid *, int);
pcireg_t pci_conf_read(pci_chipset_tag_t, pcitag_t, int);
void pci_conf_write(pci_chipset_tag_t, pcitag_t, int, pcireg_t);
int pci_get_capability(pci_chipset_tag_t, pcitag_t, int, int *, pcireg_t *);
pcireg_t pci_mapreg_type(pci_chipset_tag_t, pcitag_t, int);
int pci_mapreg_map(struct pci_attach_args *, int, pcireg_t, int, bus_space_tag_t *, bus_space_handle_t *, bus_addr_t *,
    bus_size_t *, bus_size_t);
int pci_set_powerstate(pci_chipset_tag_t, pcitag_t, int);
int pci_intr_enable_msivec(struct pci_attach_args *, int);
int pci_intr_map(struct pci_attach_args *, pci_intr_handle_t *);
int pci_intr_map_msi(struct pci_attach_args *, pci_intr_handle_t *);
int pci_intr_map_msivec(struct pci_attach_args *, int, pci_intr_handle_t *);
const char *pci_intr_string(pci_chipset_tag_t, pci_intr_handle_t);
void *pci_intr_establish(pci_chipset_tag_t, pci_intr_handle_t, int, int (*)(void *), void *, const char *);
void pci_intr_disestablish(pci_chipset_tag_t, void *);
