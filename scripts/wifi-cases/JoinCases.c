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

#define SECOND 1000000000ULL
#define STATION (IFF_UP | IFF_RUNNING)

void caseFails(int line, unsigned int round) __attribute__((noreturn));
void caseEnd(void) __attribute__((noreturn));
int caseEnded(void (*step)(void));
int caseFormat(char *text, size_t size, const char *format, va_list arguments);
#define CHECK(good) ((good) ? (void)0 : caseFails(__LINE__, checked))

static struct ieee80211com station;
static struct ieee80211_node bss;
static struct ieee80211_channel low = { .ic_flags = IEEE80211_CHAN_2GHZ }, high = { .ic_flags = IEEE80211_CHAN_5GHZ };
static unsigned int says, notes, downs, ups, reports, checked;
static int up_error;
static uint64_t now = SECOND;
static char text_said[256];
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

static bool said(const char *want)
{
	size_t at = 0;

	while (want[at] != '\0' && text_said[at] == want[at])
		at++;
	return want[at] == text_said[at];
}

void wifiHostSay(const char *line)
{
	size_t at = 0;

	for (; line[at] != '\0' && at < sizeof(text_said) - 1; at++)
		text_said[at] = line[at];
	text_said[at] = '\0';
	says++;
}

void wifiHostNote(const char *line)
{
	notes++;
	CHECK(said(line));
}

void wifiHostFrames(uint32_t *in, uint32_t *out, uint32_t *dropped, uint32_t *shut)
{
	*in = 500;
	*out = 60;
	*dropped = 7;
	*shut = 5;
}

void wifiReport(void)
{
	reports++;
}

void wifiStationDown(void)
{
	downs++;
	station.ic_if.if_flags &= ~STATION;
	station.ic_if.if_link_state = LINK_STATE_DOWN;
	station.ic_state = IEEE80211_S_INIT;
}

int wifiStationUp(void)
{
	ups++;
	if (up_error != 0)
		return up_error;
	station.ic_if.if_flags |= STATION;
	station.ic_state = IEEE80211_S_SCAN;
	station.ic_scan_count = 0;
	return 0;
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

static void one(void)
{
	now += SECOND;
	wifiJoinSecond(&station.ic_if);
}

static bool seconds(unsigned int most)
{
	while (most-- != 0)
		if (caseEnded(one))
			return true;
	return false;
}

static void tries(enum ieee80211_state last)
{
	wifiJoinTry();
	station.ic_state = IEEE80211_S_AUTH;
	CHECK(!seconds(2));
	station.ic_state = last;
	CHECK(!seconds(3));
}

static void link(int state)
{
	station.ic_if.if_link_state = state;
	station.ic_state = LINK_STATE_IS_UP(state) ? IEEE80211_S_RUN : IEEE80211_S_SCAN;
}

static void again(unsigned int noted)
{
	CHECK(notes == noted);
	CHECK(!seconds(59) && ups == 0);
	CHECK(!seconds(1) && ups == 1);
	says = notes = downs = ups = reports = 0;
	bss.ni_assoc_fail = 0;
	checked++;
}

unsigned int runJoinCases(void)
{
	station.ic_bss = &bss;
	station.ic_if.if_link_state = LINK_STATE_DOWN;
	bss.ni_chan = &high;
	bss.ni_rssi = (u_int8_t)-48;
	CHECK(!seconds(100) && says == 0 && downs == 0);
	CHECK(wifiStationUp() == 0);
	ups = 0;

	CHECK(!seconds(5));
	station.ic_scan_count++;
	CHECK(!seconds(1) && says == 0);
	tries(IEEE80211_S_RUN);
	link(LINK_STATE_UP);
	CHECK(!seconds(1) && says == 1 && said("wifi joined, keys set, 5 GHz, -48 dBm"));
	CHECK(!seconds(9) && says == 1 && reports == 0);
	CHECK(!seconds(1) && says == 2 && reports == 1 && said("wifi traffic, 10 s, frames in 500 out 60 dropped 7, "
	    "5 of them with the link down"));
	CHECK(!seconds(50) && says == 3 && !seconds(540) && says == 4 && reports == 3);
	CHECK(!seconds(899) && says == 4 && !seconds(1) && says == 5 && !seconds(2700) && says == 8 && reports == 7);
	CHECK(!seconds(1400) && says == 8 && reports == 7);
	link(LINK_STATE_DOWN);
	CHECK(!seconds(1) && says == 9 && said("wifi left, 5601 s, frames in 500 out 60 dropped 7, "
	    "5 of them with the link down"));
	bss.ni_chan = &low;
	tries(IEEE80211_S_ASSOC);
	tries(IEEE80211_S_RUN);
	link(LINK_STATE_UP);
	CHECK(!seconds(1) && says == 10 && said("wifi joined, keys set, 2.4 GHz, -48 dBm") && downs == 0);
	link(LINK_STATE_DOWN);
	CHECK(!seconds(1) && says == 11 && notes == 11);
	says = notes = 0;
	checked++;

	bss.ni_assoc_fail = IEEE80211_NODE_ASSOCFAIL_WPA_KEY;
	for (unsigned int index = 0; index < 3; index++)
		tries(IEEE80211_S_RUN);
	CHECK(says == 0 && downs == 0);
	wifiJoinTry();
	CHECK(!seconds(1) && says == 1 && downs == 1);
	CHECK(said("wifi not joined, wrong key, 3 times, next look in 60 s"));
	again(1);

	for (unsigned int index = 0; index < 2; index++) {
		CHECK(!seconds(20));
		tries(IEEE80211_S_SCAN);
	}
	CHECK(says == 0);
	wifiJoinTry();
	CHECK(!seconds(1) && says == 1 && downs == 1);
	CHECK(said("wifi not joined, no answer or refused, 3 times, next look in 60 s"));
	again(1);

	wifiStationDown();
	downs = 0;
	CHECK(!seconds(100) && wifiStationUp() == 0);
	ups = 0;
	link(LINK_STATE_UP);
	CHECK(!seconds(100) && says == 3);
	says = notes = 0;
	link(LINK_STATE_DOWN);
	station.ic_state = IEEE80211_S_ASSOC;
	CHECK(!seconds(15) && says == 1 && said("wifi left, 100 s, frames in 500 out 60 dropped 7, "
	    "5 of them with the link down"));
	CHECK(!seconds(1) && says == 2 && downs == 1);
	CHECK(said("wifi not joined, no answer or refused, 1 times, next look in 60 s"));
	again(2);

	wifiJoinTry();
	station.ic_state = IEEE80211_S_ASSOC;
	CHECK(!seconds(14) && says == 0);
	CHECK(!seconds(1) && says == 1 && downs == 1);
	CHECK(said("wifi not joined, no answer or refused, 1 times, next look in 60 s"));
	again(0);

	wifiJoinTry();
	station.ic_scan_count = 1;
	CHECK(!seconds(1));
	for (unsigned int index = 1; index < 3; index++) {
		station.ic_scan_count++;
		CHECK(!seconds(20) && says == 0);
	}
	station.ic_scan_count = 0;
	CHECK(!seconds(1) && says == 0);
	station.ic_scan_count = 1;
	CHECK(!seconds(1) && says == 1 && downs == 1);
	CHECK(said("wifi not joined, no known network heard, 3 times, next look in 60 s"));
	again(1);

	CHECK(!seconds(30) && seconds(1) && says == 0 && reason[0] == 's' && reason[1] == 'c');
	checked++;

	station.ic_if.if_flags &= ~IFF_RUNNING;
	CHECK(!seconds(30) && seconds(1) && says == 0 && reason[2] == 'a' && reason[8] == 's');
	checked++;

	wifiStationDown();
	CHECK(wifiStationUp() == 0);
	wifiJoinTry();
	wifiJoinTry();
	wifiJoinTry();
	CHECK(!seconds(1));
	up_error = 5;
	CHECK(!seconds(59) && seconds(1) && reason[0] == 's' && reason[1] == 't');
	return checked + 1;
}
