// SPDX-License-Identifier: GPL-2.0-or-later
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <initializer_list>
#include "BootLogOpen.h"

int main ()
{
  assert (!boot_log_open_refusal (8192, 0));
  for (uint32_t gpt : {1U, 2U, 3U, 4U, 5U}) assert (boot_log_open_refusal (8192, gpt));
  for (uint64_t blocks : {0ULL, 1ULL, 33ULL, 48ULL, 49ULL, 8191ULL, 8193ULL, 16384ULL})
    assert (boot_log_open_refusal (blocks, 0));
  puts ("PASS: log open: the 8192 block window with the GPT check at 0 opens; a GPT check of 1 to 5 and "
        "any other window size are refused before the first write");
}
