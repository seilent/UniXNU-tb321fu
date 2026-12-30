// SPDX-License-Identifier: MIT
#include <sys/param.h>
#include <sys/mbuf.h>
#include <sys/socket.h>
#include <net/if.h>
#include <net/if_var.h>
#include "Frames.h"

#define ROUNDS 20000
#define MOST 2000

void caseFails(int line, unsigned int round) __attribute__((noreturn));
unsigned int caseRandom(unsigned int bound);
#define CHECK(good) ((good) ? (void)0 : caseFails(__LINE__, round))

static struct ifnet station;
static struct mbuf *sent;
static unsigned char wanted[MOST], got[MOST];
static uint32_t made;
static bool full, given;
static unsigned int round;

int if_enqueue(struct ifnet *ifp, struct mbuf *m)
{
	CHECK(ifp == &station && sent == NULL);
	if (full) {
		m_freem(m);
		return 1;
	}
	sent = m;
	return 0;
}

void wifiHostFrameCopy(const void *frame, uint32_t size, void *to)
{
	CHECK(frame == wanted);
	memcpy(to, wanted, size);
}

void *wifiHostFrameMake(uint32_t size, void **data)
{
	CHECK(!given && size >= FRAME_LEAST && size <= FRAME_MOST);
	made = size;
	*data = got;
	return full ? NULL : got;
}

void wifiHostFrameGive(void *frame)
{
	CHECK(frame == got && !given);
	given = true;
}

static bool same(const unsigned char *a, const unsigned char *b, uint32_t size)
{
	while (size != 0 && a[size - 1] == b[size - 1])
		size--;
	return size == 0;
}

static void out(uint32_t size)
{
	const bool taken = wifiFrameOut(wanted, size);

	CHECK(taken == (!full && size >= FRAME_LEAST && size <= FRAME_MOST) && taken == (sent != NULL));
	if (!taken)
		return;
	CHECK(sent->m_next == NULL && sent->m_len == (int)size && sent->m_pkthdr.len == (int)size);
	CHECK(sent->m_data - sent->m_ext.ext_buf >= 64 && same(mtod(sent, unsigned char *), wanted, size));
	m_freem(sent);
	sent = NULL;
}

static struct mbuf *split(uint32_t size)
{
	struct mbuf *m = MCLGETL(NULL, M_DONTWAIT, 2048), *last = m;
	uint32_t at = 0, part = size < 2 ? size : 1 + caseRandom(size - 1);

	CHECK(m != NULL);
	for (;;) {
		memcpy(mtod(last, unsigned char *), wanted + at, part);
		last->m_len = (int)part;
		at += part;
		if (at == size)
			break;
		last->m_next = m_clget(NULL, M_DONTWAIT, 2048);
		last = last->m_next;
		CHECK(last != NULL);
		last->m_flags &= ~M_PKTHDR;
		part = size - at;
	}
	m->m_pkthdr.len = (int)size;
	return m;
}

static void in(uint32_t size)
{
	struct mbuf_list list = MBUF_LIST_INITIALIZER();
	unsigned int taken;

	given = false;
	ml_enqueue(&list, split(size));
	taken = wifiFramesIn(&list);
	CHECK(ml_len(&list) == 0 && taken == given);
	CHECK(given == (!full && size >= FRAME_LEAST && size <= FRAME_MOST));
	CHECK(!given || (made == size && same(got, wanted, size)));
	given = false;
}

unsigned int runFrameCases(void)
{
	CHECK(!wifiFrameOut(wanted, 100));
	wifiFramesAttach(&station);
	for (round = 0; round < ROUNDS; round++) {
		const uint32_t size = 1 + caseRandom(MOST - 1);

		for (uint32_t at = 0; at < size; at++)
			wanted[at] = (unsigned char)(at * 7 + round);
		full = caseRandom(8) == 0;
		out(size);
		in(size);
	}
	full = false;
	station.if_link_state = LINK_STATE_DOWN;
	CHECK(!wifiFrameOut(wanted, 100));
	station.if_link_state = LINK_STATE_UP;
	out(100);
	wifiFramesAttach(NULL);
	CHECK(!wifiFrameOut(wanted, 100));
	return ROUNDS;
}
