// SPDX-License-Identifier: MIT
#pragma once
#include "Shim.h"

struct ifnet;

WIFI_WORKER_LOCKED void wifiScanSecond(struct ifnet *ifp);
WIFI_WORKER_LOCKED void wifiScanDown(void);
