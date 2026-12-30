// SPDX-License-Identifier: MIT
#include <sys/param.h>
#include <sys/socket.h>
#include <sys/device.h>
#include <sys/errno.h>
#include <sys/mbuf.h>
#include <sys/malloc.h>
#include <net/if.h>
#include <net/if_var.h>
#include <net/if_media.h>
#include <net/route.h>
#include <netinet/in.h>
#include <netinet/if_ether.h>
#include "Frames.h"
#include "Join.h"
#include "Scan.h"

u_int8_t etherbroadcastaddr[ETHER_ADDR_LEN] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff };
u_int8_t etheranyaddr[ETHER_ADDR_LEN];

int ifq_enqueue(struct ifqueue *queue, struct mbuf *m)
{
	if (queue->ifq_ml.ml_len >= queue->ifq_maxlen) {
		m_freem(m);
		return ENOBUFS;
	}
	ml_enqueue(&queue->ifq_ml, m);
	return 0;
}

struct mbuf *ifq_dequeue(struct ifqueue *queue)
{
	return ml_dequeue(&queue->ifq_ml);
}

void ifq_set_oactive(struct ifqueue *queue)
{
	queue->ifq_oactive = 1;
}

void ifq_clr_oactive(struct ifqueue *queue)
{
	queue->ifq_oactive = 0;
}

unsigned int ifq_is_oactive(struct ifqueue *queue)
{
	return queue->ifq_oactive;
}

static void second(void *argument)
{
	struct ifnet *ifp = argument;

	if (ifp->if_timer != 0 && --ifp->if_timer == 0 && ifp->if_watchdog != NULL)
		ifp->if_watchdog(ifp);
	if (wifiLevel() == WIFI_SCAN)
		wifiScanSecond(ifp);
	else if (wifiLevel() == WIFI_JOIN)
		wifiJoinSecond(ifp);
	timeout_add_sec(&ifp->if_second, 1);
}

void if_attach(struct ifnet *ifp)
{
	ifp->if_snd.ifq_maxlen = IFQ_MAXLEN;
	wifiFramesAttach(ifp);
	timeout_set_proc(&ifp->if_second, second, ifp);
	timeout_add_sec(&ifp->if_second, 1);
}

void if_deactivate(struct ifnet *ifp)
{
	wifiFramesAttach(NULL);
	timeout_del(&ifp->if_second);
	ml_purge(&ifp->if_snd.ifq_ml);
}

void if_start(struct ifnet *ifp)
{
	struct ifqueue *queue = &ifp->if_snd;

	queue->ifq_asked = 1;
	if (queue->ifq_serving)
		return;
	queue->ifq_serving = 1;
	while (queue->ifq_asked) {
		queue->ifq_asked = 0;
		ifp->if_start(ifp);
	}
	queue->ifq_serving = 0;
}

int if_enqueue(struct ifnet *ifp, struct mbuf *m)
{
	const int error = ifq_enqueue(&ifp->if_snd, m);

	if (error == 0)
		if_start(ifp);
	return error;
}

void if_input(struct ifnet *ifp, struct mbuf_list *list)
{
	ifp->if_ipackets += (uint64_t)ml_len(list);
	(void)wifiFramesIn(list);
}

void if_link_state_change(struct ifnet *ifp)
{
	const bool up = LINK_STATE_IS_UP(ifp->if_link_state);

	if (!up)
		ifp->if_oerrors += ml_purge(&ifp->if_snd.ifq_ml);
	wifiHostLink(up);
}

int if_addgroup(struct ifnet *ifp, const char *name)
{
	return 0;
}

int if_setlladdr(struct ifnet *ifp, const uint8_t *address)
{
	memcpy(((struct arpcom *)ifp)->ac_enaddr, address, ETHER_ADDR_LEN);
	return 0;
}

void rtm_80211info(struct ifnet *ifp, struct if_ieee80211_data *data)
{
}

void ifmedia_init(struct ifmedia *media, uint64_t mask, ifm_change_cb_t change, ifm_stat_cb_t status)
{
	ifmedia_delete_instance(media, IFM_INST_ANY);
	media->ifm_mask = mask;
	media->ifm_change_cb = change;
	media->ifm_stat_cb = status;
}

void ifmedia_add(struct ifmedia *media, uint64_t word, int data, void *aux)
{
	struct ifmedia_entry *entry = malloc(sizeof(*entry), M_DEVBUF, M_WAITOK);

	entry->ifm_media = word;
	entry->ifm_data = data;
	entry->ifm_aux = aux;
	entry->ifm_next = media->ifm_first;
	media->ifm_first = entry;
}

void ifmedia_set(struct ifmedia *media, uint64_t word)
{
	struct ifmedia_entry *entry = media->ifm_first;

	while (entry != NULL && ((entry->ifm_media ^ word) & ~media->ifm_mask) != 0)
		entry = entry->ifm_next;
	if (entry == NULL) {
		ifmedia_add(media, IFM_IEEE80211 | IFM_NONE, 0, NULL);
		entry = media->ifm_first;
	}
	media->ifm_cur = entry;
	media->ifm_media = entry->ifm_media;
}

int ifmedia_ioctl(struct ifnet *ifp, struct ifreq *request, struct ifmedia *media, u_long command)
{
	return ENOTTY;
}

void ifmedia_delete_instance(struct ifmedia *media, uint64_t instance)
{
	struct ifmedia_entry *entry;

	while ((entry = media->ifm_first) != NULL) {
		media->ifm_first = entry->ifm_next;
		free(entry, M_DEVBUF, sizeof(*entry));
	}
	media->ifm_cur = NULL;
}

int ether_addmulti(struct ifreq *request, struct arpcom *ac)
{
	return ENOTTY;
}

int ether_delmulti(struct ifreq *request, struct arpcom *ac)
{
	return ENOTTY;
}

void ether_ifattach(struct ifnet *ifp)
{
	ifp->if_addrlen = ETHER_ADDR_LEN;
	ifp->if_hdrlen = ETHER_HDR_LEN;
	ifp->if_mtu = ETHER_MAX_LEN - ETHER_HDR_LEN - ETHER_CRC_LEN;
	LIST_INIT(&((struct arpcom *)ifp)->ac_multiaddrs);
}

void ether_ifdetach(struct ifnet *ifp)
{
}

int ether_ioctl(struct ifnet *ifp, struct arpcom *ac, u_long command, caddr_t data)
{
	return ENOTTY;
}

int ether_output(struct ifnet *ifp, struct mbuf *m, struct sockaddr *to, struct rtentry *route)
{
	m_freem(m);
	return EAFNOSUPPORT;
}

char *ether_sprintf(u_char *address)
{
	static char text[] = "address";

	return text;
}

u_int32_t ether_crc32_le_update(u_int32_t crc, const u_int8_t *data, size_t size)
{
	for (; size != 0; size--) {
		crc ^= *data++;
		for (int bit = 0; bit < 8; bit++)
			crc = crc >> 1 ^ (crc & 1 ? 0xedb88320 : 0);
	}
	return crc;
}
