// SPDX-License-Identifier: MIT
#include <sys/param.h>
#include <sys/errno.h>
#include <sys/mbuf.h>
#include "Shim.h"

#define SLAB 65536

struct piece {
	struct piece *next;
	struct store *store;
	void *memory;
};

struct store {
	uint32_t size;
	struct piece *free;
};

static struct mbuf *mbufs;
static struct store clusters[] = { { 2048, NULL }, { 4096, NULL }, { 8192, NULL }, { 16384, NULL }, { SLAB, NULL } };

static struct piece *take(struct store *store)
{
	struct piece *piece = store->free;
	uint32_t iova;
	char *slab;

	if (piece == NULL) {
		piece = mallocarray(SLAB / store->size, sizeof(*piece), M_DEVBUF, M_NOWAIT);
		if (piece == NULL)
			return NULL;
		slab = wifiWindowTake(SLAB, PAGE_SIZE, &iova);
		if (slab == NULL) {
			free(piece, M_DEVBUF, 0);
			return NULL;
		}
		for (uint32_t at = 0; at < SLAB / store->size; at++) {
			piece[at].next = at + 1 < SLAB / store->size ? &piece[at + 1] : NULL;
			piece[at].store = store;
			piece[at].memory = slab + at * store->size;
		}
	}
	store->free = piece->next;
	memset(piece->memory, 0, store->size);
	return piece;
}

static void give(struct piece *piece)
{
	piece->next = piece->store->free;
	piece->store->free = piece;
}

static struct mbuf *unused(void)
{
	struct mbuf *m = mbufs;
	uint32_t iova;

	if (m == NULL) {
		m = wifiWindowTake(SLAB, PAGE_SIZE, &iova);
		if (m == NULL)
			return NULL;
		for (uint32_t at = 0; at < SLAB / MSIZE; at++)
			m[at].m_next = at + 1 < SLAB / MSIZE ? &m[at + 1] : NULL;
	}
	mbufs = m->m_next;
	memset(m, 0, MSIZE);
	return m;
}

static struct mbuf *fresh(int how, int type, int flags)
{
	struct mbuf *m = unused();

	if (m == NULL) {
		if (!(how & M_NOWAIT))
			panic("no memory for an mbuf");
		return NULL;
	}
	m->m_type = type;
	m->m_flags = flags;
	m->m_data = flags & M_PKTHDR ? m->m_pktdat : m->m_dat;
	return m;
}

static char *start(struct mbuf *m)
{
	return m->m_flags & M_EXT ? m->m_ext.ext_buf : m->m_flags & M_PKTHDR ? m->m_pktdat : m->m_dat;
}

static uint32_t room(struct mbuf *m)
{
	return m->m_flags & M_EXT ? m->m_ext.ext_size : m->m_flags & M_PKTHDR ? MHLEN : MLEN;
}

static void drop(struct mbuf *m)
{
	if (m->m_flags & M_EXT) {
		give(m->m_ext.ext_arg);
		m->m_flags &= ~(M_EXT | M_EXTWR);
	}
}

struct mbuf *m_get(int how, int type)
{
	return fresh(how, type, 0);
}

struct mbuf *m_gethdr(int how, int type)
{
	return fresh(how, type, M_PKTHDR);
}

struct mbuf *m_clget(struct mbuf *m, int how, u_int size)
{
	struct store *store = clusters;
	struct mbuf *made = NULL;
	struct piece *piece;

	while (store < clusters + nitems(clusters) && store->size < size)
		store++;
	if (store == clusters + nitems(clusters))
		panic("no cluster of that size");
	if (m == NULL) {
		m = made = m_gethdr(how, MT_DATA);
		if (m == NULL)
			return NULL;
	}
	if (m->m_flags & M_EXT)
		panic("a second cluster for an mbuf");
	piece = take(store);
	if (piece == NULL) {
		if (!(how & M_NOWAIT))
			panic("no memory for a cluster");
		m_freem(made);
		return NULL;
	}
	MEXTADD(m, piece->memory, store->size, M_EXTWR, MEXTFREE_POOL, piece);
	return m;
}

struct mbuf *m_free(struct mbuf *m)
{
	struct mbuf *next;

	if (m == NULL)
		return NULL;
	if (m->m_type == MT_FREE)
		panic("an mbuf is freed twice");
	next = m->m_next;
	drop(m);
	m->m_type = MT_FREE;
	m->m_next = mbufs;
	mbufs = m;
	return next;
}

struct mbuf *m_freem(struct mbuf *m)
{
	struct mbuf *following = m == NULL ? NULL : m->m_nextpkt;

	while (m != NULL)
		m = m_free(m);
	return following;
}

int m_trailingspace(struct mbuf *m)
{
	return start(m) + room(m) - (m->m_data + m->m_len);
}

void m_align(struct mbuf *m, int size)
{
	if (m->m_data != start(m) || size < 0 || size > (int)room(m))
		panic("m_align of an mbuf in use");
	m->m_data += (room(m) - size) & ~(sizeof(long) - 1);
}

struct mbuf *m_prepend(struct mbuf *m, int size, int how)
{
	struct mbuf *head;

	if (size > (int)MHLEN)
		panic("m_prepend of more than an mbuf");
	if (m->m_data - start(m) >= size) {
		m->m_data -= size;
		m->m_len += size;
	} else {
		head = m_get(how, m->m_type);
		if (head == NULL) {
			m_freem(m);
			return NULL;
		}
		if (m->m_flags & M_PKTHDR)
			M_MOVE_PKTHDR(head, m);
		head->m_nextpkt = m->m_nextpkt;
		m->m_nextpkt = NULL;
		head->m_next = m;
		m_align(head, size);
		head->m_len = size;
		m = head;
	}
	if (m->m_flags & M_PKTHDR)
		m->m_pkthdr.len += size;
	return m;
}

static void pull(struct mbuf *m, int size)
{
	struct mbuf *next;
	int count;

	while (m->m_len < size) {
		next = m->m_next;
		count = MIN(size - m->m_len, (int)next->m_len);
		memcpy(m->m_data + m->m_len, next->m_data, count);
		m->m_len += count;
		next->m_data += count;
		next->m_len -= count;
		if (next->m_len == 0)
			m->m_next = m_free(next);
	}
}

struct mbuf *m_pullup(struct mbuf *m, int size)
{
	struct mbuf *head, *n;
	int all = 0, shift;

	if ((int)m->m_len >= size)
		return m;
	for (n = m; n != NULL && all < size; n = n->m_next)
		all += n->m_len;
	if (all < size) {
		m_freem(m);
		return NULL;
	}
	for (n = m; n->m_len == 0 && n->m_next != NULL;)
		n = n->m_next;
	shift = (uintptr_t)n->m_data & (sizeof(long) - 1);
	if (start(m) + room(m) - m->m_data >= size) {
		pull(m, size);
		return m;
	}
	if ((int)room(m) >= size + shift) {
		memmove(start(m) + shift, m->m_data, m->m_len);
		m->m_data = start(m) + shift;
		pull(m, size);
		return m;
	}
	head = m_get(M_NOWAIT, m->m_type);
	if (head == NULL || (size + shift > (int)MHLEN && m_clget(head, M_NOWAIT, size + shift) == NULL)) {
		m_freem(head);
		m_freem(m);
		return NULL;
	}
	if (m->m_flags & M_PKTHDR)
		M_MOVE_PKTHDR(head, m);
	head->m_nextpkt = m->m_nextpkt;
	m->m_nextpkt = NULL;
	head->m_data += shift;
	head->m_next = m;
	pull(head, size);
	return head;
}

void m_adj(struct mbuf *m, int size)
{
	struct mbuf *n;
	int all = 0, left;

	if (m == NULL)
		return;
	if (size >= 0) {
		for (n = m, left = size; n != NULL && left > 0; n = n->m_next) {
			int count = MIN(left, (int)n->m_len);

			n->m_data += count;
			n->m_len -= count;
			left -= count;
		}
		if (m->m_flags & M_PKTHDR)
			m->m_pkthdr.len -= size - left;
		return;
	}
	for (n = m; n != NULL; n = n->m_next)
		all += n->m_len;
	left = MAX(all + size, 0);
	if (m->m_flags & M_PKTHDR)
		m->m_pkthdr.len = left;
	for (n = m; n != NULL; n = n->m_next) {
		n->m_len = MIN((int)n->m_len, left);
		left -= n->m_len;
	}
}

void m_copydata(struct mbuf *m, int offset, int size, void *to)
{
	char *out = to;

	if (offset < 0 || size < 0)
		panic("m_copydata before an mbuf");
	for (; m != NULL && offset >= (int)m->m_len && size > 0; m = m->m_next)
		offset -= m->m_len;
	for (; size > 0; m = m->m_next, offset = 0) {
		int count;

		if (m == NULL)
			panic("m_copydata past an mbuf");
		count = MIN((int)m->m_len - offset, size);
		memcpy(out, m->m_data + offset, count);
		out += count;
		size -= count;
	}
}

int m_copyback(struct mbuf *first, int offset, int size, const void *from, int how)
{
	const char *in = from;
	struct mbuf *m = first;
	int before = 0, end = offset + size;

	if (first == NULL)
		return 0;
	if (offset < 0 || size < 0)
		panic("m_copyback before an mbuf");
	for (;;) {
		if (m->m_next == NULL && before + (int)m->m_len < end) {
			int count = MIN(end - before - (int)m->m_len, m_trailingspace(m));

			memset(m->m_data + m->m_len, 0, count);
			m->m_len += count;
		}
		if (before + (int)m->m_len > offset && size > 0) {
			int at = offset - before, count = MIN((int)m->m_len - at, size);

			memcpy(m->m_data + at, in, count);
			in += count;
			offset += count;
			size -= count;
		}
		before += m->m_len;
		if (before >= end)
			break;
		if (m->m_next == NULL) {
			m->m_next = m_get(how, m->m_type);
			if (m->m_next == NULL)
				break;
			if (end - before > (int)MLEN && m_clget(m->m_next, how, MIN(end - before, MAXMCLBYTES)) == NULL) {
				m->m_next = m_free(m->m_next);
				break;
			}
		}
		m = m->m_next;
	}
	if ((first->m_flags & M_PKTHDR) && first->m_pkthdr.len < before)
		first->m_pkthdr.len = before;
	return before < end ? ENOBUFS : 0;
}

int m_dup_pkthdr(struct mbuf *to, struct mbuf *from, int how)
{
	to->m_flags = (to->m_flags & (M_EXT | M_EXTWR)) | (from->m_flags & M_COPYFLAGS);
	to->m_pkthdr = from->m_pkthdr;
	SLIST_INIT(&to->m_pkthdr.ph_tags);
	to->m_pkthdr.pf.statekey = NULL;
	if (!(to->m_flags & M_EXT))
		to->m_data = to->m_pktdat;
	return 0;
}

struct mbuf *m_dup_pkt(struct mbuf *from, unsigned int align, int how)
{
	int size = from->m_pkthdr.len;
	struct mbuf *m;

	if (size + align > MAXMCLBYTES)
		return NULL;
	m = m_get(how, MT_DATA);
	if (m == NULL)
		return NULL;
	m_dup_pkthdr(m, from, how);
	if (size + align > MHLEN && m_clget(m, how, size + align) == NULL) {
		m_free(m);
		return NULL;
	}
	m->m_data += align;
	m->m_len = size;
	m_copydata(from, 0, size, m->m_data);
	return m;
}

int m_defrag(struct mbuf *m, int how)
{
	int size = m->m_pkthdr.len;
	struct mbuf *whole;

	if (m->m_next == NULL)
		return 0;
	if (size > MAXMCLBYTES)
		return ENOBUFS;
	whole = m_gethdr(how, m->m_type);
	if (whole == NULL)
		return ENOBUFS;
	if (size > (int)MHLEN && m_clget(whole, how, size) == NULL) {
		m_free(whole);
		return ENOBUFS;
	}
	m_copydata(m, 0, size, whole->m_data);
	m_freem(m->m_next);
	m->m_next = NULL;
	drop(m);
	if (whole->m_flags & M_EXT) {
		m->m_ext = whole->m_ext;
		m->m_flags |= whole->m_flags & (M_EXT | M_EXTWR);
		m->m_data = whole->m_data;
		whole->m_flags &= ~(M_EXT | M_EXTWR);
	} else {
		m->m_data = m->m_pktdat;
		memcpy(m->m_data, whole->m_data, size);
	}
	m->m_len = size;
	m_free(whole);
	return 0;
}

static struct mbuf *behind(struct mbuf *m, int offset, int how)
{
	int size = m->m_len - offset;
	struct mbuf *rest = m_get(how, m->m_type);

	if (rest == NULL)
		return NULL;
	if (size > (int)MLEN && m_clget(rest, how, size) == NULL) {
		m_free(rest);
		return NULL;
	}
	memcpy(rest->m_data, m->m_data + offset, size);
	rest->m_len = size;
	return rest;
}

struct mbuf *m_split(struct mbuf *first, int size, int how)
{
	int left = size, all = first->m_pkthdr.len;
	struct mbuf *m = first, *head, *rest = NULL;

	while (m != NULL && left > (int)m->m_len) {
		left -= m->m_len;
		m = m->m_next;
	}
	if (m == NULL)
		return NULL;
	head = m_gethdr(how, first->m_type);
	if (head == NULL)
		return NULL;
	if (left < (int)m->m_len) {
		rest = behind(m, left, how);
		if (rest == NULL) {
			m_free(head);
			return NULL;
		}
		m->m_len = left;
		rest->m_next = m->m_next;
	} else
		rest = m->m_next;
	m->m_next = NULL;
	m_dup_pkthdr(head, first, how);
	if (rest != NULL && rest->m_len <= MHLEN) {
		memcpy(head->m_data, rest->m_data, rest->m_len);
		head->m_len = rest->m_len;
		rest = m_free(rest);
	}
	head->m_next = rest;
	head->m_pkthdr.len = all - size;
	first->m_pkthdr.len = size;
	return head;
}

struct mbuf *m_makespace(struct mbuf *first, int offset, int size, int *at)
{
	struct mbuf *m = first, *space, *rest = NULL;

	if (size > (int)MHLEN)
		panic("m_makespace of more than an mbuf");
	while (m != NULL && offset > (int)m->m_len) {
		offset -= m->m_len;
		m = m->m_next;
	}
	if (m == NULL)
		return NULL;
	if (offset == (int)m->m_len && m_trailingspace(m) >= size) {
		*at = offset;
		m->m_len += size;
		first->m_pkthdr.len += size;
		return m;
	}
	space = m_get(M_NOWAIT, m->m_type);
	if (space == NULL)
		return NULL;
	if (offset < (int)m->m_len) {
		rest = behind(m, offset, M_NOWAIT);
		if (rest == NULL) {
			m_free(space);
			return NULL;
		}
		m->m_len = offset;
		rest->m_next = m->m_next;
		m->m_next = rest;
	}
	space->m_len = size;
	space->m_next = m->m_next;
	m->m_next = space;
	first->m_pkthdr.len += size;
	*at = 0;
	return space;
}

struct m_tag *m_tag_find(struct mbuf *m, int type, struct m_tag *after)
{
	return NULL;
}

void ml_enqueue(struct mbuf_list *list, struct mbuf *m)
{
	m->m_nextpkt = NULL;
	if (list->ml_tail == NULL)
		list->ml_head = m;
	else
		list->ml_tail->m_nextpkt = m;
	list->ml_tail = m;
	list->ml_len++;
}

struct mbuf *ml_dequeue(struct mbuf_list *list)
{
	struct mbuf *m = list->ml_head;

	if (m != NULL) {
		list->ml_head = m->m_nextpkt;
		if (list->ml_head == NULL)
			list->ml_tail = NULL;
		m->m_nextpkt = NULL;
		list->ml_len--;
	}
	return m;
}

unsigned int ml_purge(struct mbuf_list *list)
{
	unsigned int count = 0;
	struct mbuf *m;

	for (; (m = ml_dequeue(list)) != NULL; count++)
		m_freem(m);
	return count;
}

void mq_init(struct mbuf_queue *queue, u_int most, int ipl)
{
	memset(queue, 0, sizeof(*queue));
	queue->mq_maxlen = most;
}

int mq_enqueue(struct mbuf_queue *queue, struct mbuf *m)
{
	if (mq_full(queue)) {
		queue->mq_drops++;
		m_freem(m);
		return 1;
	}
	ml_enqueue(&queue->mq_list, m);
	return 0;
}

struct mbuf *mq_dequeue(struct mbuf_queue *queue)
{
	return ml_dequeue(&queue->mq_list);
}

unsigned int mq_purge(struct mbuf_queue *queue)
{
	return ml_purge(&queue->mq_list);
}
