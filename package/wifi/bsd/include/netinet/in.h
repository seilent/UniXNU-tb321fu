// SPDX-License-Identifier: MIT
#pragma once
#include <shim/kern.h>

struct in_addr {
	in_addr_t s_addr;
};

struct in6_addr {
	union {
		uint8_t u8[16];
		uint32_t u32[4];
	} in6_u;
};
