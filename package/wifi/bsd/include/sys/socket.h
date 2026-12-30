// SPDX-License-Identifier: MIT
#pragma once
#include <shim/kern.h>
#include <netinet/in.h>

#define AF_UNSPEC 0
#define AF_INET 2
#define AF_LINK 18
#define AF_INET6 24

struct sockaddr {
	uint8_t sa_len;
	sa_family_t sa_family;
	char sa_data[14];
};

struct sockaddr_storage {
	uint8_t ss_len;
	sa_family_t ss_family;
	uint8_t ss_data[6];
	uint64_t ss_align;
	uint8_t ss_more[240];
};
