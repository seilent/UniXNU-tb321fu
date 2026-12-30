// SPDX-License-Identifier: MIT
#include <sys/param.h>
#include <sys/socket.h>
#include <sys/device.h>
#include <sys/mbuf.h>
#include <sys/refcnt.h>
#include <sys/task.h>
#include <sys/timeout.h>
#include <machine/bus.h>
#include <net/if.h>
#include <net/if_var.h>
#include <net/if_media.h>
#include <net/route.h>
#include <netinet/in.h>
#include <netinet/if_ether.h>
#include <dev/pci/pcivar.h>

uint32_t bus_space_read_4(bus_space_tag_t tag, bus_space_handle_t handle, bus_size_t offset) { return 0; }
void bus_space_write_4(bus_space_tag_t tag, bus_space_handle_t handle, bus_size_t offset, uint32_t value) { }
int pci_matchbyid(struct pci_attach_args *arguments, const struct pci_matchid *ids, int count) { return 0; }
pcireg_t pci_conf_read(pci_chipset_tag_t chip, pcitag_t tag, int offset) { return 0; }
void pci_conf_write(pci_chipset_tag_t chip, pcitag_t tag, int offset, pcireg_t value) { }
int pci_get_capability(pci_chipset_tag_t chip, pcitag_t tag, int id, int *offset, pcireg_t *value) { return 0; }
pcireg_t pci_mapreg_type(pci_chipset_tag_t chip, pcitag_t tag, int offset) { return 0; }
int pci_mapreg_map(struct pci_attach_args *arguments, int offset, pcireg_t type, int flags, bus_space_tag_t *tag,
    bus_space_handle_t *handle, bus_addr_t *base, bus_size_t *size, bus_size_t most) { return 0; }
int pci_set_powerstate(pci_chipset_tag_t chip, pcitag_t tag, int state) { return 0; }
int pci_intr_enable_msivec(struct pci_attach_args *arguments, int count) { return 0; }
int pci_intr_map(struct pci_attach_args *arguments, pci_intr_handle_t *handle) { return 0; }
int pci_intr_map_msi(struct pci_attach_args *arguments, pci_intr_handle_t *handle) { return 0; }
int pci_intr_map_msivec(struct pci_attach_args *arguments, int vector, pci_intr_handle_t *handle) { return 0; }
const char *pci_intr_string(pci_chipset_tag_t chip, pci_intr_handle_t handle) { return ""; }
void *pci_intr_establish(pci_chipset_tag_t chip, pci_intr_handle_t handle, int level, int (*function)(void *),
    void *argument, const char *name) { return NULL; }
void pci_intr_disestablish(pci_chipset_tag_t chip, void *cookie) { }
