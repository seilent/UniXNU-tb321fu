// SPDX-License-Identifier: MIT
#include <sys/param.h>
#include <sys/mbuf.h>
#include <sys/socket.h>
#include <net/if.h>
#include <net/if_var.h>
#include "Frames.h"

#define CLUSTER 2048
#define SPACE 128

static struct ifnet *station;

void wifiFramesAttach(struct ifnet *ifp)
{
	station = ifp;
}

bool wifiFrameOut(const void *frame, uint32_t size)
{
	struct mbuf *m;

	if (station == NULL || !LINK_STATE_IS_UP(station->if_link_state) || size < FRAME_LEAST || size > FRAME_MOST)
		return false;
	m = MCLGETL(NULL, M_DONTWAIT, CLUSTER);
	if (m == NULL)
		return false;
	m->m_data += SPACE;
	wifiHostFrameCopy(frame, size, m->m_data);
	m->m_len = m->m_pkthdr.len = (int)size;
	return if_enqueue(station, m) == 0;
}

unsigned int wifiFramesIn(struct mbuf_list *list)
{
	unsigned int given = 0;
	struct mbuf *m;

	while ((m = ml_dequeue(list)) != NULL) {
		const uint32_t size = (uint32_t)m->m_pkthdr.len;
		void *data = NULL;
		void *const frame = size < FRAME_LEAST || size > FRAME_MOST ? NULL : wifiHostFrameMake(size, &data);

		if (frame != NULL) {
			m_copydata(m, 0, size, data);
			wifiHostFrameGive(frame);
			given++;
		}
		m_freem(m);
	}
	return given;
}
