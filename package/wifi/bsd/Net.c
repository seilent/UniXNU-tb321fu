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

u_int8_t etherbroadcastaddr[ETHER_ADDR_LEN] = { 0xff, 0xff, 0xff, 0xff, 0xff, 0xff };
u_int8_t etheranyaddr[ETHER_ADDR_LEN];
void if_attach(struct ifnet *ifp) { }
void if_deactivate(struct ifnet *ifp) { }
void if_link_state_change(struct ifnet *ifp) { }
int if_addgroup(struct ifnet *ifp, const char *name) { return 0; }
int if_setlladdr(struct ifnet *ifp, const uint8_t *address) { return 0; }
void if_start(struct ifnet *ifp) { }
int if_enqueue(struct ifnet *ifp, struct mbuf *m) { return 0; }
void if_input(struct ifnet *ifp, struct mbuf_list *l) { }
int ifq_enqueue(struct ifqueue *q, struct mbuf *m) { return 0; }
struct mbuf *ifq_dequeue(struct ifqueue *q) { return NULL; }
void ifq_set_oactive(struct ifqueue *q) { }
void ifq_clr_oactive(struct ifqueue *q) { }
unsigned int ifq_is_oactive(struct ifqueue *q) { return 0; }
void rtm_80211info(struct ifnet *ifp, struct if_ieee80211_data *data) { }
void ifmedia_init(struct ifmedia *media, uint64_t mask, ifm_change_cb_t change, ifm_stat_cb_t status) { }
void ifmedia_add(struct ifmedia *media, uint64_t word, int data, void *aux) { }
void ifmedia_set(struct ifmedia *media, uint64_t word) { }
int ifmedia_ioctl(struct ifnet *ifp, struct ifreq *request, struct ifmedia *media, u_long command) { return 0; }
void ifmedia_delete_instance(struct ifmedia *media, uint64_t instance) { }
uint64_t ifmedia_baudrate(uint64_t word) { return 0; }
int ether_addmulti(struct ifreq *request, struct arpcom *ac) { return 0; }
int ether_delmulti(struct ifreq *request, struct arpcom *ac) { return 0; }
void ether_ifattach(struct ifnet *ifp) { }
void ether_ifdetach(struct ifnet *ifp) { }
int ether_ioctl(struct ifnet *ifp, struct arpcom *ac, u_long command, caddr_t data) { return 0; }
int ether_output(struct ifnet *ifp, struct mbuf *m, struct sockaddr *to, struct rtentry *route) { return 0; }
char *ether_sprintf(u_char *address)
{
	static char text[] = "address";
	return text;
}
u_int32_t ether_crc32_le_update(u_int32_t crc, const u_int8_t *data, size_t size) { return 0; }
