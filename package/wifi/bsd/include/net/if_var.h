// SPDX-License-Identifier: MIT
#pragma once
#include <sys/socket.h>
#include <sys/queue.h>
#include <sys/mbuf.h>
#include <sys/refcnt.h>
#include <sys/task.h>
#include <sys/timeout.h>
#include <net/if.h>

struct netstack;
struct rtentry;

#define IFQ_MAXLEN 256
#define IF_WIRELESS_DEFAULT_PRIORITY 4

struct ifqueue {
	struct mbuf_list ifq_ml;
	unsigned int ifq_maxlen, ifq_oactive, ifq_asked, ifq_serving;
};

struct ifnet {
	void *if_softc;
	char if_xname[IFNAMSIZ];
	unsigned short if_flags;
	short if_timer;
	uint8_t if_type, if_addrlen, if_hdrlen, if_link_state;
	uint8_t if_priority;
	uint32_t if_mtu, if_capabilities;
	uint64_t if_baudrate;
	uint64_t if_ipackets, if_ierrors, if_opackets, if_oerrors, if_ibytes, if_obytes, if_imcasts, if_omcasts;
	unsigned int if_bridgeidx;
	caddr_t if_bpf;
	struct ifqueue if_snd;
	int (*if_output)(struct ifnet *, struct mbuf *, struct sockaddr *, struct rtentry *);
	void (*if_start)(struct ifnet *);
	int (*if_ioctl)(struct ifnet *, u_long, caddr_t);
	void (*if_watchdog)(struct ifnet *);
	struct timeout if_second;
};

int ifq_enqueue(struct ifqueue *, struct mbuf *);
struct mbuf *ifq_dequeue(struct ifqueue *);
void ifq_set_oactive(struct ifqueue *);
void ifq_clr_oactive(struct ifqueue *);
unsigned int ifq_is_oactive(struct ifqueue *);

void if_start(struct ifnet *);
int if_enqueue(struct ifnet *, struct mbuf *);
void if_input(struct ifnet *, struct mbuf_list *);
