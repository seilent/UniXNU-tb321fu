// Copyright (c) 2026, UniXNU contributors. All rights reserved.
// SPDX-License-Identifier: MIT
#include <sys/systm.h>

int sheng_boot_watchdog_policy(void *process, uint64_t scratch);
void native_tb321fu_clock_set(void);
void native_tb321fu_beat_start(void);

int sheng_boot_watchdog_policy(void *process, uint64_t scratch) {
 (void)process;
 (void)scratch;
 native_tb321fu_clock_set();
 native_tb321fu_beat_start();
 return 0;
}
