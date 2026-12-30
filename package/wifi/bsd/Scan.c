// SPDX-License-Identifier: MIT
#include <sys/param.h>
#include <sys/mbuf.h>
#include <sys/socket.h>
#include <sys/systm.h>
#include <sys/endian.h>
#include <net/if.h>
#include <net/if_media.h>
#include <netinet/in.h>
#include <netinet/if_ether.h>
#include <net80211/ieee80211_var.h>
#include "Host.h"
#include "Scan.h"

#define ROUNDS 3
#define ROUND_NS 30000000000ULL
#define UP (IFF_UP | IFF_RUNNING)

struct heard {
	unsigned int all, low, high;
	int strongest;
};

static uint64_t since;
static unsigned int rounds;
static uint8_t seen;

static void hear(void *argument, struct ieee80211_node *node)
{
	struct heard *heard = argument;
	const int dbm = (int8_t)node->ni_rssi;

	if (!(node->ni_capinfo & IEEE80211_CAPINFO_ESS) || node->ni_chan == IEEE80211_CHAN_ANYC)
		return;
	heard->all++;
	heard->low += IEEE80211_IS_CHAN_2GHZ(node->ni_chan);
	heard->high += IEEE80211_IS_CHAN_5GHZ(node->ni_chan);
	if (dbm != 0 && (heard->strongest == 0 || dbm > heard->strongest))
		heard->strongest = dbm;
}

void wifiScanSecond(struct ifnet *ifp)
{
	struct ieee80211com *ic = (struct ieee80211com *)ifp;
	struct heard heard = { 0 };
	char line[128];

	if ((ifp->if_flags & UP) != UP) {
		since = 0;
		rounds = 0;
		seen = 0;
		return;
	}
	if (since == 0)
		since = wifiNow();
	if (ic->ic_scan_count < seen)
		seen = 0;
	if (ic->ic_scan_count == seen) {
		if (wifiNow() - since >= ROUND_NS)
			wifiEnd("scan time");
		return;
	}
	seen = ic->ic_scan_count;
	since = wifiNow();
	rounds++;
	ieee80211_iterate_nodes(ic, hear, &heard);
	(void)snprintf(line, sizeof(line),
	    "wifi scan %u: %u access points, %u on 2.4 GHz, %u on 5 GHz, strongest %d dBm", rounds, heard.all, heard.low,
	    heard.high, heard.strongest);
	wifiHostSay(line);
	wifiHostNote(line);
	if (rounds >= ROUNDS)
		wifiScanDown();
}
