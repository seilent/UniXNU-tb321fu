// Copyright (c) 2026, UniXNU contributors. All rights reserved.
// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>

enum {LogWindowBlocks = 8192};

static inline const char *boot_log_open_refusal(uint64_t blocks, uint32_t gpt) {
  if (blocks != LogWindowBlocks) return "the window is not 8192 blocks";
  if (gpt) return "the GPT check does not read 0";
  return 0;
}
