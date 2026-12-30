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

#define SECOND 1000000000ULL
#define NODES 300

void caseFails(int line, unsigned int round) __attribute__((noreturn));
void caseEnd(void) __attribute__((noreturn));
int caseEnded(void (*step)(void));
int caseFormat(char *text, size_t size, const char *format, va_list arguments);
#define CHECK(good) ((good) ? (void)0 : caseFails(__LINE__, checked))

static struct ieee80211com station;
static struct ieee80211_channel low = { .ic_flags = IEEE80211_CHAN_2GHZ }, high = { .ic_flags = IEEE80211_CHAN_5GHZ };
static struct ieee80211_node nodes[NODES];
static unsigned int count, lines, notes, said_all, downs, checked;
static bool stuck;
static uint64_t now = SECOND;
static char note[256];
static const char *reason;

uint64_t wifiNow(void)
{
	return now;
}

void wifiEnd(const char *why)
{
	reason = why;
	caseEnd();
}

void wifiHostSay(const char *line)
{
	lines++;
}

void wifiHostNote(const char *line)
{
	size_t at = 0;

	for (; line[at] != '\0' && at < sizeof(note) - 1; at++)
		note[at] = line[at];
	note[at] = '\0';
	notes++;
	said_all++;
}

void wifiScanDown(void)
{
	downs++;
	if (!stuck)
		station.ic_if.if_flags &= ~(IFF_UP | IFF_RUNNING);
}

int snprintf(char *text, size_t size, const char *format, ...)
{
	va_list arguments;
	int length;

	__builtin_va_start(arguments, format);
	length = caseFormat(text, size, format, arguments);
	__builtin_va_end(arguments);
	return length;
}

void ieee80211_iterate_nodes(struct ieee80211com *ic, ieee80211_iter_func *function, void *argument)
{
	for (unsigned int index = 0; index < count; index++)
		function(argument, &nodes[index]);
}

static bool said(const char *want)
{
	size_t at = 0;

	while (want[at] != '\0' && note[at] == want[at])
		at++;
	return want[at] == note[at];
}

static void hear(struct ieee80211_channel *channel, int dbm, unsigned int capability)
{
	nodes[count++] = (struct ieee80211_node){ .ni_chan = channel, .ni_rssi = (u_int8_t)dbm,
	    .ni_capinfo = (u_int16_t)capability };
}

static void one(void)
{
	now += SECOND;
	wifiScanSecond(&station.ic_if);
}

static bool seconds(unsigned int most)
{
	while (most-- != 0)
		if (caseEnded(one))
			return true;
	return false;
}

static void up(void)
{
	station.ic_if.if_flags &= ~(IFF_UP | IFF_RUNNING);
	CHECK(!seconds(1));
	station.ic_if.if_flags |= IFF_UP | IFF_RUNNING;
	station.ic_scan_count = 0;
	notes = downs = count = 0;
	reason = NULL;
	checked++;
}

unsigned int runScanCases(void)
{
	CHECK(!seconds(100) && notes == 0 && downs == 0);
	station.ic_if.if_flags = IFF_UP;
	CHECK(!seconds(100) && notes == 0);

	up();
	hear(&low, -71, IEEE80211_CAPINFO_ESS);
	hear(&high, -48, IEEE80211_CAPINFO_ESS | IEEE80211_CAPINFO_PRIVACY);
	hear(&low, -90, IEEE80211_CAPINFO_ESS);
	CHECK(!seconds(6) && notes == 0);
	station.ic_scan_count++;
	CHECK(!seconds(1) && notes == 1 && downs == 0);
	CHECK(said("wifi scan 1: 3 access points, 2 on 2.4 GHz, 1 on 5 GHz, strongest -48 dBm"));
	CHECK(!seconds(28) && notes == 1);
	hear(&high, -30, IEEE80211_CAPINFO_IBSS);
	hear(IEEE80211_CHAN_ANYC, -20, IEEE80211_CAPINFO_ESS);
	hear(&high, 0, IEEE80211_CAPINFO_ESS);
	station.ic_scan_count++;
	CHECK(!seconds(1) && notes == 2 && downs == 0);
	CHECK(said("wifi scan 2: 4 access points, 2 on 2.4 GHz, 2 on 5 GHz, strongest -48 dBm"));
	station.ic_scan_count++;
	CHECK(!seconds(1) && notes == 3 && downs == 1);
	station.ic_scan_count++;
	CHECK(!seconds(100) && notes == 3 && downs == 1 && reason == NULL);

	up();
	station.ic_scan_count++;
	CHECK(!seconds(1) && notes == 1);
	CHECK(said("wifi scan 1: 0 access points, 0 on 2.4 GHz, 0 on 5 GHz, strongest 0 dBm"));
	while (count < NODES)
		hear(&low, -127, IEEE80211_CAPINFO_ESS);
	station.ic_scan_count++;
	CHECK(!seconds(1) && notes == 2);
	CHECK(said("wifi scan 2: 300 access points, 300 on 2.4 GHz, 0 on 5 GHz, strongest -127 dBm"));

	up();
	CHECK(!seconds(30) && seconds(1) && notes == 0);
	CHECK(reason != NULL && reason[0] == 's');

	up();
	station.ic_scan_count = 1;
	CHECK(!seconds(1) && notes == 1);
	station.ic_scan_count = 0;
	CHECK(!seconds(29) && notes == 1 && seconds(1));

	up();
	station.ic_scan_count = 2;
	CHECK(!seconds(1) && notes == 1);
	station.ic_scan_count = 0;
	CHECK(!seconds(1) && notes == 1);
	station.ic_scan_count = 1;
	CHECK(!seconds(1) && notes == 2 && downs == 0);

	up();
	stuck = true;
	for (unsigned int round = 1; round < 6; round++) {
		station.ic_scan_count++;
		CHECK(!seconds(1) && notes == round && downs == (round < 3 ? 0 : round - 2));
	}
	stuck = false;
	CHECK(lines != 0 && lines == said_all);
	return checked;
}
