// SPDX-License-Identifier: MIT
#include <sys/param.h>
#include <sys/errno.h>
#include <sys/mbuf.h>
#include <machine/bus.h>
#include "Inner.h"

struct dma_map {
	struct shim_dmamap map;
	bus_size_t most;
};

static void
dma_barrier(void)
{
#ifdef __aarch64__
	__asm__ volatile("dmb osh" ::: "memory");
#else
	__sync_synchronize();
#endif
}

int
bus_dmamap_create(bus_dma_tag_t tag, bus_size_t size, int segments, bus_size_t most, bus_size_t boundary, int flags,
    bus_dmamap_t *map)
{
	struct dma_map *const made = malloc(sizeof(*made), M_DEVBUF, M_NOWAIT | M_ZERO);

	*map = NULL;
	if (made == NULL) {
		return ENOMEM;
	}
	made->most = MIN(size, most);
	*map = &made->map;
	return 0;
}

void
bus_dmamap_destroy(bus_dma_tag_t tag, bus_dmamap_t map)
{
	if (map != NULL) {
		free(map, M_DEVBUF, sizeof(struct dma_map));
	}
}

int
bus_dmamap_load(bus_dma_tag_t tag, bus_dmamap_t map, void *data, bus_size_t size, struct proc *p, int flags)
{
	uint32_t iova;

	map->dm_mapsize = 0;
	map->dm_nsegs = 0;
	if (size == 0 || size > ((struct dma_map *)map)->most) {
		return EINVAL;
	}
	if (!wifiWindowAddress(data, size, &iova)) {
		return EFAULT;
	}
	map->dm_mapsize = size;
	map->dm_nsegs = 1;
	map->dm_segs[0] = (bus_dma_segment_t){.ds_addr = iova, .ds_len = size};
	return 0;
}

int
bus_dmamap_load_mbuf(bus_dma_tag_t tag, bus_dmamap_t map, struct mbuf *m, int flags)
{
	struct mbuf *full = NULL;

	map->dm_mapsize = 0;
	map->dm_nsegs = 0;
	for (; m != NULL; m = m->m_next) {
		if (m->m_len == 0) {
			continue;
		}
		if (full != NULL) {
			return EFBIG;
		}
		full = m;
	}
	return full != NULL ? bus_dmamap_load(tag, map, full->m_data, full->m_len, NULL, flags) : EINVAL;
}

int
bus_dmamap_load_raw(bus_dma_tag_t tag, bus_dmamap_t map, bus_dma_segment_t *segments, int count, bus_size_t size,
    int flags)
{
	map->dm_mapsize = 0;
	map->dm_nsegs = 0;
	if (count != 1 || size == 0 || size > segments[0].ds_len || size > ((struct dma_map *)map)->most) {
		return EINVAL;
	}
	map->dm_mapsize = size;
	map->dm_nsegs = 1;
	map->dm_segs[0] = (bus_dma_segment_t){.ds_addr = segments[0].ds_addr, .ds_len = size};
	return 0;
}

void
bus_dmamap_unload(bus_dma_tag_t tag, bus_dmamap_t map)
{
	map->dm_mapsize = 0;
	map->dm_nsegs = 0;
}

void
bus_dmamap_sync(bus_dma_tag_t tag, bus_dmamap_t map, bus_addr_t offset, bus_size_t size, int operation)
{
	dma_barrier();
}

int
bus_dmamem_alloc_range(bus_dma_tag_t tag, bus_size_t size, bus_size_t align, bus_size_t boundary,
    bus_dma_segment_t *segments, int most, int *count, int flags, bus_addr_t low, bus_addr_t high)
{
	uint32_t iova;
	void *const memory = wifiWindowTake(size, align, &iova);

	*count = 0;
	if (memory == NULL) {
		return ENOMEM;
	}
	if (flags & BUS_DMA_ZERO) {
		memset(memory, 0, size);
	}
	segments[0] = (bus_dma_segment_t){.ds_addr = iova, .ds_len = size};
	*count = 1;
	return 0;
}

int
bus_dmamem_alloc(bus_dma_tag_t tag, bus_size_t size, bus_size_t align, bus_size_t boundary,
    bus_dma_segment_t *segments, int most, int *count, int flags)
{
	return bus_dmamem_alloc_range(tag, size, align, boundary, segments, most, count, flags, 0, UINT32_MAX);
}

void
bus_dmamem_free(bus_dma_tag_t tag, bus_dma_segment_t *segments, int count)
{
	if (count == 1) {
		wifiWindowGive(wifiWindowMemory((uint32_t)segments[0].ds_addr), segments[0].ds_len);
	}
}

int
bus_dmamem_map(bus_dma_tag_t tag, bus_dma_segment_t *segments, int count, size_t size, caddr_t *at, int flags)
{
	*at = count == 1 && size <= segments[0].ds_len ? wifiWindowMemory((uint32_t)segments[0].ds_addr) : NULL;
	return *at != NULL ? 0 : EINVAL;
}

void
bus_dmamem_unmap(bus_dma_tag_t tag, caddr_t at, size_t size)
{
}
