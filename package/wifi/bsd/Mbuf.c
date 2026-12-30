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

struct mbuf *m_get(int how, int type) { return NULL; }
struct mbuf *m_gethdr(int how, int type) { return NULL; }
struct mbuf *m_clget(struct mbuf *m, int how, u_int size) { return NULL; }
struct mbuf *m_free(struct mbuf *m) { return NULL; }
struct mbuf *m_freem(struct mbuf *m) { return NULL; }
struct mbuf *m_prepend(struct mbuf *m, int size, int how) { return NULL; }
struct mbuf *m_pullup(struct mbuf *m, int size) { return NULL; }
struct mbuf *m_pulldown(struct mbuf *m, int offset, int size, int *at) { return NULL; }
struct mbuf *m_split(struct mbuf *m, int size, int how) { return NULL; }
struct mbuf *m_makespace(struct mbuf *m, int offset, int size, int *at) { return NULL; }
struct mbuf *m_dup_pkt(struct mbuf *m, unsigned int align, int how) { return NULL; }
int m_dup_pkthdr(struct mbuf *to, struct mbuf *from, int how) { return 0; }
int m_defrag(struct mbuf *m, int how) { return 0; }
int m_copyback(struct mbuf *m, int offset, int size, const void *from, int how) { return 0; }
int m_trailingspace(struct mbuf *m) { return 0; }
void m_align(struct mbuf *m, int size) { }
void m_adj(struct mbuf *m, int size) { }
void m_cat(struct mbuf *m, struct mbuf *n) { }
void m_copydata(struct mbuf *m, int offset, int size, void *to) { }
struct m_tag *m_tag_find(struct mbuf *m, int type, struct m_tag *after) { return NULL; }
void ml_enqueue(struct mbuf_list *l, struct mbuf *m) { }
struct mbuf *ml_dequeue(struct mbuf_list *l) { return NULL; }
unsigned int ml_purge(struct mbuf_list *l) { return 0; }
void mq_init(struct mbuf_queue *q, u_int most, int ipl) { }
int mq_enqueue(struct mbuf_queue *q, struct mbuf *m) { return 0; }
struct mbuf *mq_dequeue(struct mbuf_queue *q) { return NULL; }
unsigned int mq_purge(struct mbuf_queue *q) { return 0; }
