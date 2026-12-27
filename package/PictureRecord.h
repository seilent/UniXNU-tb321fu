// Copyright (c) 2026, UniXNU contributors. All rights reserved.
// SPDX-License-Identifier: MIT
#pragma once
#include <stdint.h>

enum {PictureBlock = 4096, PictureFormat565 = 1, PictureStored = 0, PictureDeflated = 1, PictureNameBytes = 32};

struct picture_record {
  char magic[8];
  uint64_t boot_id;
  uint32_t number, uptime_ms, width, height, format, packing, raw_bytes, packed_bytes, crc32, torn;
  uint64_t copies_before, copies_after;
  char name[PictureNameBytes];
};
_Static_assert(sizeof(struct picture_record) == 104, "the TBPIC001 record");

static inline uint32_t picture_blocks(uint32_t next, uint32_t window, uint32_t bytes) {
  if (!bytes || bytes > UINT32_MAX - PictureBlock || next >= window) return 0;
  const uint32_t blocks = 1 + (bytes + PictureBlock - 1) / PictureBlock;
  return blocks <= window - next ? blocks : 0;
}

static inline uint16_t picture_pixel(uint64_t above, uint64_t below) {
  const uint32_t p[4] = {(uint32_t)above, (uint32_t)(above >> 32), (uint32_t)below, (uint32_t)(below >> 32)};
  uint32_t red = 2, green = 2, blue = 2;
  for (unsigned i = 0; i < 4; ++i) {
    red += p[i] >> 16 & 0xff;
    green += p[i] >> 8 & 0xff;
    blue += p[i] & 0xff;
  }
  return (uint16_t)((red >> 5) << 11 | (green >> 4) << 5 | blue >> 5);
}
