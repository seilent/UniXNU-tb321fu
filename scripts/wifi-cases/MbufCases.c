// SPDX-License-Identifier: MIT
#include <sys/param.h>
#include <sys/mbuf.h>

#define MOST 9000
#define SPARE 1200
#define PACKETS 12
#define ROUNDS 200000
#define MARKS (M_BCAST | M_LINK0)

void caseFails(int line, unsigned int round) __attribute__((noreturn));
void casePanic(const char *format) __attribute__((noreturn));
unsigned int caseRandom(unsigned int bound);
void *caseTake(size_t bytes);
void caseGive(void *memory);
#define CHECK(good) ((good) ? (void)0 : caseFails(__LINE__, round))

struct packet {
	struct mbuf *m;
	int size;
	unsigned char bytes[MOST + SPARE];
};

static struct packet packets[PACKETS];
static unsigned char spare[MOST + SPARE];
static struct mbuf following;
static unsigned int round;

void panic(const char *format, ...)
{
	casePanic(format);
}

void *mallocarray(size_t count, size_t size, int type, int flags)
{
	return caseTake(count * size);
}

void free(void *memory, int type, size_t size)
{
	caseGive(memory);
}

static int least(int a, int b)
{
	return a < b ? a : b;
}

static void compare(struct mbuf *m, const unsigned char *want, int size, struct mbuf *next)
{
	int all = 0;

	CHECK((m->m_flags & (M_PKTHDR | MARKS)) == (M_PKTHDR | MARKS));
	CHECK(m->m_pkthdr.ph_cookie == (void *)packets);
	CHECK(m->m_nextpkt == next);
	CHECK(m->m_pkthdr.len == size);
	for (struct mbuf *n = m; n != NULL; n = n->m_next) {
		CHECK(n->m_type != MT_FREE && m_trailingspace(n) >= 0);
		all += n->m_len;
	}
	CHECK(all == size);
	memset(spare, 0, size);
	m_copydata(m, 0, size, spare);
	CHECK(memcmp(spare, want, size) == 0);
}

static bool build(struct packet *packet)
{
	struct mbuf *m = m_gethdr(M_NOWAIT, MT_DATA), *last = m;
	const int size = caseRandom(caseRandom(2) ? 300 : 6000);
	int filled = 0;

	if (m == NULL)
		return false;
	while (filled < size) {
		const int drawn = caseRandom(caseRandom(3) ? 3000 : 90), count = least(size - filled, drawn);

		if (count > (last == m ? (int)MHLEN : (int)MLEN) && m_clget(last, M_NOWAIT, count) == NULL) {
			m_freem(m);
			return false;
		}
		for (int at = 0; at < count; at++)
			packet->bytes[filled + at] = caseRandom(256);
		if (count < 60)
			m_align(last, count);
		memcpy(last->m_data, packet->bytes + filled, count);
		last->m_len = count;
		filled += count;
		if (filled < size) {
			last->m_next = m_get(M_NOWAIT, MT_DATA);
			last = last->m_next;
			if (last == NULL) {
				m_freem(m);
				return false;
			}
		}
	}
	m->m_pkthdr.len = size;
	m->m_pkthdr.ph_cookie = packets;
	m->m_flags |= MARKS;
	m->m_nextpkt = &following;
	packet->m = m;
	packet->size = size;
	return true;
}

static void step(struct packet *packet)
{
	int size = packet->size, at = caseRandom(size + 1), count = caseRandom(100), offset;
	unsigned char *bytes = packet->bytes, piece[100];
	struct mbuf *m = packet->m, *other;
	uintptr_t shift;
	caddr_t before;

	switch (caseRandom(9)) {
	case 0:
		m = m_prepend(m, count, M_NOWAIT);
		if (m == NULL)
			break;
		CHECK((int)m->m_len >= count);
		memmove(bytes + count, bytes, size);
		memset(bytes, 0x5a, count);
		memset(m->m_data, 0x5a, count);
		size += count;
		break;
	case 1:
		m_adj(m, at);
		memmove(bytes, bytes + at, size - at);
		size -= at;
		break;
	case 2:
		m_adj(m, -at);
		size -= at;
		break;
	case 3:
		for (other = m; other->m_len == 0 && other->m_next != NULL;)
			other = other->m_next;
		shift = (uintptr_t)other->m_data & 7;
		before = m->m_data;
		m = m_pullup(m, at);
		if (m == NULL)
			break;
		CHECK((int)m->m_len >= at);
		CHECK(m->m_data == before || ((uintptr_t)m->m_data & 7) == shift);
		break;
	case 4:
		for (int byte = 0; byte < count; byte++)
			piece[byte] = caseRandom(256);
		at += caseRandom(4) ? 0 : caseRandom(500);
		if (m_copyback(m, at, count, piece, M_NOWAIT) != 0) {
			m_adj(m, -(m->m_pkthdr.len - least(least(at, size), m->m_pkthdr.len)));
			size = m->m_pkthdr.len;
			break;
		}
		if (at > size)
			memset(bytes + size, 0, at - size);
		memcpy(bytes + at, piece, count);
		size = MAX(size, at + count);
		break;
	case 5:
		other = m_split(m, at, M_NOWAIT);
		if (other == NULL)
			break;
		compare(other, bytes + at, size - at, NULL);
		m_freem(other);
		size = at;
		break;
	case 6:
		other = m_makespace(m, at, count, &offset);
		if (other == NULL)
			break;
		CHECK(offset + count <= (int)other->m_len);
		memmove(bytes + at + count, bytes + at, size - at);
		memset(bytes + at, 0xa5, count);
		memset(other->m_data + offset, 0xa5, count);
		size += count;
		break;
	case 7:
		other = m_dup_pkt(m, 2, M_NOWAIT);
		if (other == NULL)
			break;
		CHECK(other->m_next == NULL && ((uintptr_t)other->m_data & 3) == 2);
		compare(other, bytes, size, NULL);
		m_freem(other);
		break;
	default:
		if (m_defrag(m, M_NOWAIT) == 0)
			CHECK(m->m_next == NULL);
	}
	packet->m = m;
	packet->size = size;
	if (m != NULL)
		compare(m, bytes, size, &following);
}

static void clear(struct packet *packet)
{
	if (packet->m != NULL)
		CHECK(m_freem(packet->m) == &following);
	packet->m = NULL;
}

static int held(u_int cluster, struct mbuf **list)
{
	struct mbuf *m;
	int count = 0;

	while ((m = m_gethdr(M_NOWAIT, MT_DATA)) != NULL) {
		if (cluster != 0 && m_clget(m, M_NOWAIT, cluster) == NULL) {
			m_freem(m);
			break;
		}
		m->m_nextpkt = *list;
		*list = m;
		count++;
	}
	return count;
}

static void release(struct mbuf **list, int count)
{
	for (; *list != NULL && count != 0; count--)
		*list = m_freem(*list);
}

static unsigned int capacity(void)
{
	static const u_int sizes[] = { 0xffff, 16384, 8192, 4096, 2048, 0 };
	struct mbuf *list = NULL;
	unsigned int sum = 0;

	for (int index = 0; index < (int)nitems(sizes); index++)
		sum = sum * 31 + held(sizes[index], &list);
	release(&list, -1);
	return sum;
}

static void queues(void)
{
	struct mbuf_queue queue;
	struct mbuf *m;

	mq_init(&queue, 3, 0);
	for (int index = 0; index < 5; index++) {
		m = m_gethdr(M_NOWAIT, MT_DATA);
		m->m_len = index;
		CHECK(mq_enqueue(&queue, m) == (index >= 3));
	}
	CHECK(mq_len(&queue) == 3 && queue.mq_drops == 2);
	for (int index = 0; index < 2; index++) {
		m = mq_dequeue(&queue);
		CHECK((int)m->m_len == index);
		m_freem(m);
	}
	CHECK(mq_purge(&queue) == 1 && mq_dequeue(&queue) == NULL);
	m = m_clget(NULL, M_NOWAIT, 0xffff);
	CHECK(m != NULL && (m->m_flags & M_PKTHDR) && m->m_ext.ext_size == 65536 && m->m_data == m->m_ext.ext_buf);
	memset(m->m_data, 0xff, 0xffff);
	m_freem(m);
}

int runMbufCases(unsigned int *lost)
{
	struct mbuf *hoard = NULL;
	unsigned int whole = 0;

	queues();
	for (round = 0; round < ROUNDS; round++) {
		struct packet *packet = &packets[caseRandom(PACKETS)];

		if (round == ROUNDS / 2) {
			for (int index = 0; index < PACKETS; index++)
				clear(&packets[index]);
			whole = capacity();
			CHECK(whole == capacity());
		}
		if (round >= ROUNDS / 2 && round % 50 == 0) {
			release(&hoard, -1);
			held(4096, &hoard);
			held(2048, &hoard);
			release(&hoard, caseRandom(8));
			held(0, &hoard);
			release(&hoard, caseRandom(12));
		}
		if (packet->m == NULL) {
			if (!build(packet))
				++*lost;
			continue;
		}
		step(packet);
		if (packet->m == NULL)
			++*lost;
		else if (packet->size > MOST - 700 || caseRandom(12) == 0)
			clear(packet);
		packet = &packets[caseRandom(PACKETS)];
		if (packet->m != NULL)
			compare(packet->m, packet->bytes, packet->size, &following);
	}
	release(&hoard, -1);
	for (int index = 0; index < PACKETS; index++)
		clear(&packets[index]);
	CHECK(capacity() == whole);
	CHECK(*lost > 100);
	return ROUNDS;
}
