// SPDX-License-Identifier: GPL-2.0-or-later
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <set>
#include <vector>
#include "arm64/tb321fu_memory_test.h"

int main ()
{
  const uint64_t start = 0x8c0000000;
  const uint32_t bytes = 4096, pages = 64, words = bytes / 8;
  std::vector<uint64_t> memory (pages * words);
  for (uint32_t page = 0; page < pages; page++)
    tb321fu_memory_fill (&memory[page * words], start + page * bytes, bytes);
  for (uint32_t page = 0; page < pages; page++)
    assert (tb321fu_memory_wrong (&memory[page * words], start + page * bytes, bytes) == 0);
  assert (std::set<uint64_t> (memory.begin (), memory.end ()).size () == memory.size ());

  memory[5 * words + 511] ^= 1ull << 63;
  assert (tb321fu_memory_wrong (&memory[5 * words], start + 5 * bytes, bytes) == 1);
  assert (tb321fu_memory_wrong (&memory[4 * words], start + 4 * bytes, bytes) == 0);
  assert (tb321fu_memory_wrong (&memory[6 * words], start + 7 * bytes, bytes) == words);

  tb321fu_memory_fill (&memory[0], start, bytes);
  tb321fu_memory_fill (&memory[0], start + 0x100000000, bytes);
  assert (tb321fu_memory_wrong (&memory[0], start, bytes) == words);
  assert (tb321fu_memory_wrong (&memory[0], start + 0x100000000, bytes) == 0);
  puts ("PASS: memory test: every word has its own value, one wrong bit and two addresses of one page are found");
  return 0;
}
