// SPDX-License-Identifier: MIT
#pragma once
#include "Shim.h"
#ifndef WIFI_BSD_SIDE
#include <stdarg.h>
#endif

#ifdef __cplusplus
extern "C" {
#endif

WIFI_DRIVER_LOCKED void wifiHostSay(const char *line);
WIFI_DRIVER_LOCKED void wifiHostNote(const char *line);
WIFI_DRIVER_LOCKED void wifiHostLink(bool up);
WIFI_STARTER_BOUNDED_OWN_FLAGS_ONLY void wifiHostLinkPass(void);
WIFI_DRIVER_UNLOCKED void wifiHostDeliver(void);
WIFI_STARTER void wifiHostSpill(void);
WIFI_DRIVER_LOCKED void wifiHostFrames(uint32_t *received, uint32_t *sent, uint32_t *dropped, uint32_t *shut);
WIFI_DRIVER_LOCKED int wifiHostFormat(char *text, size_t size, const char *format, va_list arguments);
WIFI_DRIVER_LOCKED void *wifiHostTake(size_t bytes);
WIFI_DRIVER_LOCKED void wifiHostGive(void *memory, size_t bytes);
WIFI_DRIVER_LOCKED void wifiHostRandom(void *to, size_t bytes);
WIFI_DRIVER_LOCKED const void *wifiHostFirmware(const char *name, size_t *bytes);

#ifdef __cplusplus
}
#endif
