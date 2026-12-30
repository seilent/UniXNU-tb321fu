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

int bus_dmamap_create(bus_dma_tag_t tag, bus_size_t size, int segments, bus_size_t most, bus_size_t boundary, int flags,
    bus_dmamap_t *map) { return 0; }
void bus_dmamap_destroy(bus_dma_tag_t tag, bus_dmamap_t map) { }
int bus_dmamap_load(bus_dma_tag_t tag, bus_dmamap_t map, void *data, bus_size_t size, struct proc *p, int flags)
{
	return 0;
}
int bus_dmamap_load_mbuf(bus_dma_tag_t tag, bus_dmamap_t map, struct mbuf *m, int flags) { return 0; }
int bus_dmamap_load_raw(bus_dma_tag_t tag, bus_dmamap_t map, bus_dma_segment_t *segments, int count, bus_size_t size,
    int flags) { return 0; }
void bus_dmamap_unload(bus_dma_tag_t tag, bus_dmamap_t map) { }
void bus_dmamap_sync(bus_dma_tag_t tag, bus_dmamap_t map, bus_addr_t offset, bus_size_t size, int operation) { }
int bus_dmamem_alloc(bus_dma_tag_t tag, bus_size_t size, bus_size_t align, bus_size_t boundary,
    bus_dma_segment_t *segments, int most, int *count, int flags) { return 0; }
int bus_dmamem_alloc_range(bus_dma_tag_t tag, bus_size_t size, bus_size_t align, bus_size_t boundary,
    bus_dma_segment_t *segments, int most, int *count, int flags, bus_addr_t low, bus_addr_t high) { return 0; }
void bus_dmamem_free(bus_dma_tag_t tag, bus_dma_segment_t *segments, int count) { }
int bus_dmamem_map(bus_dma_tag_t tag, bus_dma_segment_t *segments, int count, size_t size, caddr_t *at, int flags)
{
	return 0;
}
void bus_dmamem_unmap(bus_dma_tag_t tag, caddr_t at, size_t size) { }
