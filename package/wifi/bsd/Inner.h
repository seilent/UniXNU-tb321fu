// SPDX-License-Identifier: MIT
#pragma once
#include "Shim.h"

#define WIFI_MESSAGE_TARGET 0x60100000U

struct wifi_known {
	uint8_t bytes;
	uint8_t name[32], key[32];
};

#ifdef __cplusplus
extern "C" {
#endif

WIFI_DRIVER_UNLOCKED void wifiLock(void);
WIFI_DRIVER_LOCKED void wifiUnlock(void);
WIFI_WORKER_LOCKED bool wifiBlock(const volatile void *channel, uint64_t nanoseconds);
WIFI_DRIVER_LOCKED void wifiRouse(const volatile void *channel);
WIFI_DRIVER_LOCKED void wifiWorkerCall(void);
WIFI_DRIVER_LOCKED void wifiEventCall(void);
WIFI_DRIVER_LOCKED uint32_t wifiRegisterGet(uint32_t offset);
WIFI_DRIVER_LOCKED void wifiRegisterPut(uint32_t offset, uint32_t value);
WIFI_DRIVER_LOCKED uint32_t wifiConfigGet(uint32_t offset);
WIFI_DRIVER_LOCKED void wifiConfigPut(uint32_t offset, uint32_t value);
WIFI_DRIVER_LOCKED void *wifiWindowMemory(uint32_t iova);

WIFI_WORKER_LOCKED bool wifiRunTasks(void);
WIFI_DRIVER_LOCKED uint64_t wifiRunTimeouts(uint64_t now);
WIFI_DRIVER_LOCKED void wifiInterrupt(void);
WIFI_DRIVER_LOCKED void wifiReport(void);
WIFI_DRIVER_LOCKED const char *wifiFault(void);
WIFI_WORKER_LOCKED void wifiStart(enum wifi_level level, struct wifi_result *result);
WIFI_WORKER_LOCKED void wifiStop(void);
WIFI_WORKER_LOCKED void wifiStationDown(void);
WIFI_WORKER_LOCKED int wifiStationUp(void);
WIFI_WORKER_LOCKED const struct wifi_known *wifiKnown(unsigned int index);
WIFI_WORKER_LOCKED void wifiKnownForget(void);

#ifdef __cplusplus
}
#endif
