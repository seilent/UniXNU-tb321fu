// SPDX-License-Identifier: GPL-2.0-or-later
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <initializer_list>
#include "BootLogOpen.h"
#include "PictureRecord.h"

static_assert (sizeof (picture_record) == 104, "the TBPIC001 record");

static uint64_t pair (uint32_t left, uint32_t right)
{
  return left | static_cast<uint64_t> (right) << 32;
}

int main ()
{
  assert (offsetof (picture_record, number) == 16 && offsetof (picture_record, crc32) == 48);
  assert (offsetof (picture_record, copies_before) == 56 && offsetof (picture_record, name) == 72);
  assert (picture_pixel (pair (0xffffffff, 0xffffffff), pair (0xffffffff, 0xffffffff)) == 0xffff);
  assert (picture_pixel (pair (0xff000000, 0xff000000), pair (0xff000000, 0xff000000)) == 0);
  assert (picture_pixel (pair (0xffff0000, 0xffff0000), pair (0xffff0000, 0xffff0000)) == 0xf800);
  assert (picture_pixel (pair (0xff00ff00, 0xff00ff00), pair (0xff00ff00, 0xff00ff00)) == 0x07e0);
  assert (picture_pixel (pair (0xff0000ff, 0xff0000ff), pair (0xff0000ff, 0xff0000ff)) == 0x001f);
  for (unsigned corner = 0; corner < 4; ++corner) {
    uint32_t p[4] = {0, 0, 0, 0};
    p[corner] = 0xffffff;
    assert (picture_pixel (pair (p[0], p[1]), pair (p[2], p[3])) == (8 << 11 | 16 << 5 | 8));
  }
  assert (picture_blocks (1057, 8192, 1) == 2 && picture_blocks (1057, 8192, 4096) == 2);
  assert (picture_blocks (1057, 8192, 4097) == 3 && picture_blocks (1057, 8192, 2048000) == 501);
  assert (picture_blocks (8190, 8192, 4096) == 2 && !picture_blocks (8190, 8192, 4097));
  assert (!picture_blocks (8191, 8192, 1) && !picture_blocks (8192, 8192, 1) && !picture_blocks (9000, 8192, 1));
  assert (!picture_blocks (1057, 8192, 0) && !picture_blocks (1057, 8192, UINT32_MAX));
  uint32_t next = 1057, count = 0;
  while (const uint32_t blocks = picture_blocks (next, LogPanicFirst, 2048000)) next += blocks, ++count;
  assert (count == 14 && next <= LogPanicFirst);
  assert (picture_place (0, 0, 800, 1280, 0) == 0 && picture_place (5, 2, 800, 1280, 0) == 1605);
  assert (picture_place (799, 0, 800, 1280, 3) == 0 && picture_place (799, 1279, 800, 1280, 3) == 1279);
  assert (picture_place (0, 1279, 800, 1280, 1) == 0 && picture_place (0, 0, 800, 1280, 1) == 1279);
  for (unsigned turn : {0u, 1u, 3u}) {
    bool seen[6 * 4] = {};
    for (uint32_t y = 0; y < 4; ++y)
      for (uint32_t x = 0; x < 6; ++x) {
        const uint32_t at = picture_place (x, y, 6, 4, turn);
        assert (at < 24 && !seen[at]);
        seen[at] = true;
      }
  }
  puts ("PASS: picture record: a turned panel's picture is upright; 2 by 2 pixels average to one 565 pixel in every "
        "channel and corner; a record and its "
        "data stay inside the log window, 14 pictures of 800 by 1280 fit unpacked");
}
