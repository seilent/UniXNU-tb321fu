// SPDX-License-Identifier: GPL-2.0-or-later
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <random>
#include <vector>
#include "WindowPool.h"

int main ()
{
  typedef wifi::WindowPool<256> Pool;
  static Pool pool;
  assert (pool.take (0, 1) == Pool::kNone && pool.take (257 * 4096, 1) == Pool::kNone);
  assert (pool.take (4096, 3) == Pool::kNone && pool.take (SIZE_MAX, 1) == Pool::kNone);
  assert (pool.take (1, 0) == 0 && pool.take (4097, 1) == 4096 && pool.used == 3);
  assert (pool.take (8192, 0x10000) == 0x10000 && pool.take (4096, 1) == 0x3000);
  assert (!pool.give (1, 4096) && !pool.give (0, 0) && !pool.give (0, 257 * 4096) && !pool.give (0x5000, 4096));
  assert (!pool.give (0x3000, 8192) && pool.give (0x3000, 100) && !pool.give (0x3000, 100));
  assert (pool.give (0, 1) && pool.give (4096, 4097) && pool.give (0x10000, 8192) && !pool.used && pool.peak == 6);
  assert (pool.take (256 * 4096, 4096) == 0 && pool.take (1, 1) == Pool::kNone && pool.give (0, 256 * 4096));

  struct Part {
    uint32_t offset;
    size_t bytes;
  };
  std::vector<Part> held;
  std::vector<bool> owner (256);
  std::mt19937 random (20261230);
  for (unsigned round = 0; round < 200000; round++) {
    if (!held.empty () && random () % 2) {
      const size_t pick = random () % held.size ();
      for (size_t page = 0; page * 4096 < held[pick].bytes; page++) owner[held[pick].offset / 4096 + page] = false;
      assert (pool.give (held[pick].offset, held[pick].bytes));
      held[pick] = held.back ();
      held.pop_back ();
      continue;
    }
    const size_t bytes = 1 + random () % (random () % 8 ? 9000 : 200000), align = size_t (1) << random () % 18;
    const uint32_t offset = pool.take (bytes, align);
    if (offset == Pool::kNone) {
      const size_t pages = (bytes + 4095) / 4096, step = align > 4096 ? align / 4096 : 1;
      for (size_t first = 0; first + pages <= 256; first += step) {
        size_t free = 0;
        while (free < pages && !owner[first + free]) free++;
        assert (free < pages);
      }
      continue;
    }
    assert (offset % 4096 == 0 && offset % align == 0 && offset + bytes <= 256 * 4096);
    for (size_t page = 0; page * 4096 < bytes; page++) {
      assert (!owner[offset / 4096 + page]);
      owner[offset / 4096 + page] = true;
    }
    held.push_back ({offset, bytes});
  }
  for (const Part &part : held) assert (pool.give (part.offset, part.bytes));
  assert (!pool.used);
  puts ("PASS: window pool: 200000 takes and gives without an overlap, each refusal checked page by page, a wrong give "
        "refused");
}
