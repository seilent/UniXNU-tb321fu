// SPDX-License-Identifier: GPL-2.0-or-later
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <vector>
#include "OwnedPage.h"

static const uint64_t kGib = 1ull << 30, kPage = 4096, kLow = 1ull << 21;

static uint64_t place (uint64_t page, uint64_t base, uint64_t size, uint64_t low = kLow)
{
  uint64_t at = 0;
  return tb321fu::ownedPage (page, base, size, low, &at) ? at : UINT64_MAX;
}

int main ()
{
  const uint64_t base = 0x9ffe04000, size = 8 * kGib, pages = size / kPage;
  assert (place (base, base, size) == 0);
  assert (place (base + size - kPage, base, size) == pages - 1);
  assert (place (base + size, base, size) == UINT64_MAX);
  assert (place (0x9ffdff000, base, size) == pages);
  assert (place (0x8c0000000, base, size) == pages + (5 * kGib - 0x200000) / kPage - 1);
  assert (place (0x7ffe00000, base, size) == pages + kLow - 1);
  assert (place (0x7ffdff000, base, size) == UINT64_MAX);
  for (uint64_t page = 0x9ffe00000; page < base; page += kPage)
    assert (place (page, base, size) == UINT64_MAX);
  assert (place (0xd5100000, base, size) == UINT64_MAX);

  const uint64_t near = 0x40a04000, small = 64 * kPage, low = 1024;
  std::vector<bool> taken (small / kPage + low);
  unsigned found = 0;
  for (uint64_t page = near - 8 * kGib / 1024; page < near + 2 * small; page += kPage) {
    const uint64_t at = place (page, near, small, low);
    if (at == UINT64_MAX) continue;
    assert (at < taken.size () && !taken[at]);
    taken[at] = true;
    found++;
  }
  assert (found == taken.size ());
  puts ("PASS: owned pages: the window, the 8 GiB below it, and one bit a page");
  return 0;
}
