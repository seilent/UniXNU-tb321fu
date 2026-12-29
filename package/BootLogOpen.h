// Copyright (c) 2026, UniXNU contributors. All rights reserved.
// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>

enum {LogWindowBlocks = 8192, LogHeadBytes = 65536, LogHeadBlocks = LogHeadBytes / 4096,
      LogHeadFirst = LogWindowBlocks - LogHeadBlocks - 1, LogPanicBytes = 65536,
      LogPanicBlocks = LogPanicBytes / 4096, LogPanicFirst = LogHeadFirst - LogPanicBlocks - 1};

struct boot_log_head {
  char magic[8];
  uint64_t boot_id;
  uint32_t bytes, whole;
};

struct boot_log_panic_record {
  char magic[8];
  uint64_t boot_id;
  uint32_t bytes, uptime_s;
};

static inline uint32_t boot_log_panic_bytes(uintptr_t base, uintptr_t at, uint32_t size) {
  if (!base || at <= base || at - base > size) return 0;
  return at - base < LogPanicBytes ? (uint32_t)(at - base) : LogPanicBytes;
}

static inline uint32_t boot_log_head_bytes(const char *text, int size, int at) {
  if (size <= 0 || at <= 0 || at >= size || !text[0] || text[size - 1]) return 0;
  return at < LogHeadBytes ? (uint32_t)at : LogHeadBytes;
}

static inline const char *boot_log_open_refusal(uint64_t blocks, uint32_t gpt) {
  if (blocks != LogWindowBlocks) return "the window is not 8192 blocks";
  if (gpt) return "the GPT check does not read 0";
  return 0;
}
