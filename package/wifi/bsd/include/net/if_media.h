// SPDX-License-Identifier: MIT
#pragma once
#include <net/if.h>

#define IFM_SUBTYPE_MASK 0x00000000000000ffULL
#define IFM_TYPE_MASK 0x000000000000ff00ULL
#define IFM_MODE_MASK 0x0000000000ff0000ULL
#define IFM_OPTION_MASK 0x0000ffff00000000ULL
#define IFM_INSTANCE_SHIFT 48

#define IFM_SUBTYPE(x) ((x) & IFM_SUBTYPE_MASK)
#define IFM_MODE(x) ((x) & IFM_MODE_MASK)
#define IFM_MAKEWORD(type, subtype, options, instance) \
	((uint64_t)(type) | (uint64_t)(subtype) | (uint64_t)(options) | ((uint64_t)(instance) << IFM_INSTANCE_SHIFT))
#define IFM_INST_ANY (~0ULL)

#define IFM_IEEE80211 0x0400ULL
#define IFM_AVALID 0x1ULL
#define IFM_ACTIVE 0x2ULL

#define IFM_AUTO 0ULL
#define IFM_MANUAL 1ULL
#define IFM_NONE 2ULL
#define IFM_IEEE80211_DS1 3ULL
#define IFM_IEEE80211_DS2 4ULL
#define IFM_IEEE80211_DS5 5ULL
#define IFM_IEEE80211_DS11 6ULL
#define IFM_IEEE80211_DS22 7ULL
#define IFM_IEEE80211_OFDM6 8ULL
#define IFM_IEEE80211_OFDM9 9ULL
#define IFM_IEEE80211_OFDM12 10ULL
#define IFM_IEEE80211_OFDM18 11ULL
#define IFM_IEEE80211_OFDM24 12ULL
#define IFM_IEEE80211_OFDM36 13ULL
#define IFM_IEEE80211_OFDM48 14ULL
#define IFM_IEEE80211_OFDM54 15ULL
#define IFM_IEEE80211_OFDM72 16ULL
#define IFM_IEEE80211_HT_MCS0 32ULL
#define IFM_IEEE80211_HT_MCS76 (IFM_IEEE80211_HT_MCS0 + 76)
#define IFM_IEEE80211_VHT_MCS0 112ULL
#define IFM_IEEE80211_VHT_MCS9 (IFM_IEEE80211_VHT_MCS0 + 9)
#define IFM_IEEE80211_HE_MCS0 128ULL

#define IFM_IEEE80211_11A 0x010000ULL
#define IFM_IEEE80211_11B 0x020000ULL
#define IFM_IEEE80211_11G 0x030000ULL
#define IFM_IEEE80211_11N 0x040000ULL
#define IFM_IEEE80211_11AC 0x050000ULL
#define IFM_IEEE80211_11AX 0x060000ULL

#define IFM_IEEE80211_ADHOC 0x000100000000ULL
#define IFM_IEEE80211_HOSTAP 0x000200000000ULL
#define IFM_IEEE80211_IBSS 0x000400000000ULL
#define IFM_IEEE80211_MONITOR 0x001000000000ULL

struct ifnet;
struct ifmediareq;
struct ifreq;

typedef int (*ifm_change_cb_t)(struct ifnet *);
typedef void (*ifm_stat_cb_t)(struct ifnet *, struct ifmediareq *);

struct ifmedia_entry {
	struct ifmedia_entry *ifm_next;
	uint64_t ifm_media;
	unsigned int ifm_data;
	void *ifm_aux;
};

struct ifmedia {
	uint64_t ifm_mask, ifm_media;
	struct ifmedia_entry *ifm_cur, *ifm_first;
	ifm_change_cb_t ifm_change_cb;
	ifm_stat_cb_t ifm_stat_cb;
};

void ifmedia_init(struct ifmedia *, uint64_t, ifm_change_cb_t, ifm_stat_cb_t);
void ifmedia_add(struct ifmedia *, uint64_t, int, void *);
void ifmedia_set(struct ifmedia *, uint64_t);
int ifmedia_ioctl(struct ifnet *, struct ifreq *, struct ifmedia *, u_long);
void ifmedia_delete_instance(struct ifmedia *, uint64_t);
uint64_t ifmedia_baudrate(uint64_t);
