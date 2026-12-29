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
  static_assert (LogHeadFirst == 8175 && LogHeadFirst + 1 + LogHeadBlocks == LogWindowBlocks);
  static_assert (LogPanicFirst == 8158 && LogPanicFirst + 1 + LogPanicBlocks == LogHeadFirst);
  static_assert (LogSpanFirst == 7901 && LogSpanFirst + 1 + LogSpanBlocks == LogPanicFirst);
  assert (boot_log_span_new (131072, 10, 10) == 0 && boot_log_span_new (131072, 10, 4106) == 4096);
  assert (boot_log_span_new (131072, 131000, 28) == 100 && boot_log_span_new (131072, 0, 131071) == 131071);
  assert (!boot_log_span_new (0, 0, 0) && !boot_log_span_new (4096, 4096, 1) && !boot_log_span_new (4096, 1, 4096));
  assert (!boot_log_span_new (4096, -1, 1) && !boot_log_span_new (4096, 1, -1));
  static char lines[131072];
  assert (boot_log_span_from (lines, sizeof lines, 0) == -1 && boot_log_span_from (lines, sizeof lines, 65535) == -1);
  assert (boot_log_span_from (lines, sizeof lines, 65536) == 65536);
  assert (boot_log_span_from (lines, sizeof lines, 131071) == 65536 && boot_log_span_from (lines, 0, 0) == -1);
  assert (boot_log_span_from (lines, sizeof lines, -1) == -1 && boot_log_span_from (lines, 4096, 4096) == -1);
  lines[sizeof lines - 1] = 'x';
  assert (boot_log_span_from (lines, sizeof lines, 9) == 10 && boot_log_span_from (lines, sizeof lines, 131071) == 0);
  assert (boot_log_span_new (sizeof lines, boot_log_span_from (lines, sizeof lines, 9), 9) == 131071);
  assert (!boot_log_panic_bytes (0, 4096, 8192) && !boot_log_panic_bytes (4096, 0, 8192));
  assert (!boot_log_panic_bytes (4096, 4096, 8192) && !boot_log_panic_bytes (4096, 4095, 8192));
  assert (boot_log_panic_bytes (4096, 4097, 8192) == 1 && boot_log_panic_bytes (4096, 12288, 8192) == 8192);
  assert (!boot_log_panic_bytes (4096, 12289, 8192));
  assert (boot_log_panic_bytes (4096, 4096 + 65536, 131072) == 65536);
  assert (boot_log_panic_bytes (4096, 4096 + 131072, 131072) == 65536);
  static char text[131072] = {'x'};
  assert (!boot_log_head_bytes (text, 0, 1) && !boot_log_head_bytes (text, sizeof text, 0));
  assert (!boot_log_head_bytes (text, sizeof text, sizeof text) && !boot_log_head_bytes (text, sizeof text, -1));
  for (int at : {1, 4096, 65535, 65536, 65537, 131071}) {
    __builtin_memset (text, 'x', at);
    assert (boot_log_head_bytes (text, sizeof text, at) == static_cast<uint32_t> (at < 65536 ? at : 65536));
  }
  __builtin_memset (text, 'x', sizeof text);
  for (int at : {0, 1, 4096, 65536, 131071}) assert (!boot_log_head_bytes (text, sizeof text, at));
  __builtin_memset (text, 0, sizeof text);
  __builtin_memset (text, 'x', 4097);
  assert (boot_log_head_bytes (text, sizeof text, 4096) == 4096);
  assert (boot_log_head_bytes (text, 8192, 4096) == 4096 && !boot_log_head_bytes (text, 4096, 4095));
  __builtin_memset (text, 0, sizeof text);
  __builtin_memset (text + 60000, 'x', 6000);
  assert (!boot_log_head_bytes (text, sizeof text, 66000));
  puts ("PASS: log open: the 8192 block window with the GPT check at 0 opens; a GPT check of 1 to 5 and "
        "any other window size are refused before the first write; the first 64 KiB of the kernel log are kept until "
        "the buffer wraps, the lines after them or, once it has wrapped, all it holds, and a panic's text, its first "
        "64 KiB at most");
}
