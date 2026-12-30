// SPDX-License-Identifier: MIT
#pragma once
#include "Host.h"

#define FRAME_LEAST 14
#define FRAME_MOST 1600

#ifdef __cplusplus
extern "C" {
#endif

WIFI_WORKER_LOCKED bool wifiFrameOut(const void *frame, uint32_t size);
WIFI_WORKER_LOCKED void wifiHostFrameCopy(const void *frame, uint32_t size, void *to);
WIFI_DRIVER_LOCKED void *wifiHostFrameMake(uint32_t size, void **data);
WIFI_DRIVER_LOCKED void wifiHostFrameGive(void *frame);

#ifdef __cplusplus
}
#endif

#ifdef WIFI_BSD_SIDE
struct ifnet;
struct mbuf_list;

WIFI_WORKER_LOCKED void wifiFramesAttach(struct ifnet *ifp);
WIFI_DRIVER_LOCKED unsigned int wifiFramesIn(struct mbuf_list *list);
#endif
