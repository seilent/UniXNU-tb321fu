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
#include "Inner.h"
#include "Join.h"

#define SECOND_NS 1000000000ULL
#define TRIES 3
#define PASSES 3
#define PASS_NS (30 * SECOND_NS)
#define TRY_NS (15 * SECOND_NS)
#define REST_NS (60 * SECOND_NS)
#define UP (IFF_UP | IFF_RUNNING)

enum why { NONE, WRONG, REFUSED, UNHEARD };

static const unsigned int tellAt[] = {10, 60, 600, 1500, 2400, 3300, 4200};
static uint64_t since, tried, halted, restUntil;
static unsigned int tries, passes, told;
static uint8_t seen;
static bool joined, looking;
static enum why noted;

static void
say(const char *line)
{
	wifiHostSay(line);
	wifiHostNote(line);
}

static void
frames(bool left, uint64_t now)
{
	uint32_t in = 0, out = 0, dropped = 0, shut = 0;
	char line[128];

	wifiHostFrames(&in, &out, &dropped, &shut);
	(void)snprintf(line, sizeof(line), "wifi %s, %u s, frames in %u out %u dropped %u, %u of them with the link down",
	    left ? "left" : "traffic", (unsigned int)((now - since) / SECOND_NS), in, out, dropped,
	    shut);
	say(line);
}

static void
rest(enum why why, unsigned int count, uint64_t now)
{
	char line[128];

	(void)snprintf(line, sizeof(line), "wifi not joined, %s, %u times, next look in 60 s",
	    why == WRONG ? "wrong key" : why == REFUSED ? "no answer or refused" : "no known network heard", count);
	wifiHostSay(line);
	if (why != noted) {
		noted = why;
		wifiHostNote(line);
	}
	restUntil = now + REST_NS;
	wifiStationDown();
}

static void
look_again(void)
{
	tries = 0;
	passes = 0;
	looking = false;
}

void
wifiJoinTry(void)
{
	tries++;
	tried = wifiNow();
	passes = 0;
	looking = false;
}

void
wifiJoinSecond(struct ifnet *ifp)
{
	struct ieee80211com *const ic = (struct ieee80211com *)ifp;
	const uint64_t now = wifiNow();
	char line[128];

	if (restUntil != 0) {
		if (now >= restUntil) {
			restUntil = 0;
			look_again();
			if (wifiStationUp() != 0) {
				wifiEnd("station up");
			}
		}
		return;
	}
	if ((ifp->if_flags & UP) != UP) {
		if (!(ifp->if_flags & IFF_UP) || halted == 0) {
			halted = now;
		} else if (now - halted >= PASS_NS) {
			wifiEnd("station stopped");
		}
		return;
	}
	halted = 0;
	if (LINK_STATE_IS_UP(ifp->if_link_state)) {
		if (!joined) {
			joined = true;
			since = now;
			told = 0;
			noted = NONE;
			look_again();
			(void)snprintf(line, sizeof(line), "wifi joined, keys set, %s, %d dBm",
			    IEEE80211_IS_CHAN_5GHZ(ic->ic_bss->ni_chan) ? "5 GHz" : "2.4 GHz", (int8_t)ic->ic_bss->ni_rssi);
			say(line);
		} else if (told < nitems(tellAt) && now - since >= tellAt[told] * SECOND_NS) {
			told++;
			frames(false, now);
			wifiReport();
		}
		return;
	}
	if (joined) {
		joined = false;
		look_again();
		tries = ic->ic_state > IEEE80211_S_SCAN;
		tried = now;
		frames(true, now);
	}
	if (ic->ic_state > IEEE80211_S_SCAN) {
		if (tries > TRIES || now - tried >= TRY_NS) {
			rest(ic->ic_bss->ni_assoc_fail & IEEE80211_NODE_ASSOCFAIL_WPA_KEY ? WRONG : REFUSED,
			    MIN(tries, TRIES), now);
		}
		return;
	}
	if (tries >= TRIES) {
		rest(ic->ic_bss->ni_assoc_fail & IEEE80211_NODE_ASSOCFAIL_WPA_KEY ? WRONG : REFUSED, tries, now);
		return;
	}
	if (!looking || ic->ic_scan_count != seen) {
		passes += looking && ic->ic_scan_count > seen;
		looking = true;
		seen = ic->ic_scan_count;
		since = now;
	} else if (now - since >= PASS_NS) {
		wifiEnd("scan time");
	}
	if (passes >= PASSES) {
		rest(UNHEARD, passes, now);
	}
}
