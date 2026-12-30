// SPDX-License-Identifier: MIT
#pragma once
#include "Shim.h"

struct ifnet;

WIFI_WORKER_LOCKED void wifiJoinSecond(struct ifnet *ifp);
WIFI_WORKER_LOCKED void wifiJoinTry(void);
