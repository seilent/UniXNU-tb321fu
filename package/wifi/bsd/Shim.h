// SPDX-License-Identifier: MIT
#pragma once

#ifdef WIFI_BSD_SIDE
#include <shim/kern.h>
#else
#include <stdbool.h>
#include <stddef.h>
#include <stdint.h>
#endif

#define WIFI_WORKER_LOCKED
#define WIFI_DRIVER_LOCKED
#define WIFI_ANY_THREAD
#define WIFI_DRIVER_UNLOCKED
#define WIFI_STARTER
#define WIFI_STARTER_BOUNDED_OWN_FLAGS_ONLY

#define WIFI_POSTS 32
#define WIFI_LONGEST_WAIT_NS 30000000000ULL
#ifndef WIFI_START_NS
#define WIFI_START_NS 30000000000ULL
#endif

#ifdef __cplusplus
extern "C" {
#endif

enum wifi_level {
	WIFI_MHI = 4,
	WIFI_QMI = 5,
	WIFI_STATION = 6,
	WIFI_SCAN = 7,
	WIFI_JOIN = 8,
};

struct wifi_result {
	int error;
	uint32_t channels, window_peak, chip, board, soc, firmware;
};

WIFI_DRIVER_LOCKED bool wifiOnWorker(void);
WIFI_ANY_THREAD bool wifiPost(void (*function)(void *), void *argument);
WIFI_ANY_THREAD bool wifiGone(void);
WIFI_ANY_THREAD enum wifi_level wifiLevel(void);
WIFI_ANY_THREAD uint64_t wifiNow(void);
WIFI_DRIVER_LOCKED void wifiPause(uint32_t microseconds);
WIFI_DRIVER_LOCKED void wifiEnd(const char *reason) __attribute__((noreturn));

WIFI_DRIVER_LOCKED void *wifiWindowTake(size_t bytes, size_t align, uint32_t *iova);
WIFI_DRIVER_LOCKED void wifiWindowGive(void *memory, size_t bytes);
WIFI_DRIVER_LOCKED bool wifiWindowAddress(const void *memory, size_t bytes, uint32_t *iova);

WIFI_WORKER_LOCKED void wifiAddress(uint8_t address[6]);
WIFI_STARTER bool wifiFirmwareRead(void);
WIFI_STARTER void wifiFirmwareDrop(void);
WIFI_STARTER void wifiForget(void);

#ifdef __cplusplus
}
#endif
