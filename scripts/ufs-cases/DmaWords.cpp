// SPDX-License-Identifier: GPL-2.0-or-later
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include "DmaWords.h"

static uint32_t remainder (uint32_t device)
{
  uint32_t value = device << 8;
  for (int bit = 23; bit >= 8; bit--) {
    if (value & 1u << bit) {
      value ^= 0x107u << (bit - 8);
    }
  }
  return value;
}

int main ()
{
  for (uint32_t device = 0; device < 0x10000; device++) {
    assert (wifi::streamHash (device) == remainder (device));
  }
  assert (wifi::streamHash (0x0000) == 0 && wifi::streamHash (0x0100) == 0x15);
  unsigned filled = 0;
  for (uint32_t slot = 0; slot < wifi::kStreamSlots; slot++) {
    const uint32_t value = wifi::streamValue (slot);
    filled += value != 0;
    assert (value == (slot == 0x15 ? 0x01000100 : 0));
  }
  assert (filled == 1);
  assert (wifi::kStreamTable + 4 * wifi::kStreamSlots <= wifi::kStreamBypass.offset);
  assert (wifi::kStreamBypass.offset < wifi::kParfBytes);
  assert (wifi::pageRight (0x880000000) && !wifi::pageRight (0) && !wifi::pageRight (0x880000800));
  assert (wifi::pageRight (0xffffff000) && !wifi::pageRight (0x1000000000));
  assert (wifi::leafWord (0x8cff00000) == 0x8cff00f47);
  assert (wifi::kWindowPages == 24576 && !(wifi::kWindowIova & 0x1fffff) && !(wifi::kWindowBytes & 0x1fffff));
  assert (wifi::kWindowIova + wifi::kWindowBytes <= wifi::kConfig);
  assert (wifi::kMessageLine == 173 && wifi::kLinePending == 0x214);
  assert (wifi::kLineClear == 0x294 && wifi::kLineBit == 0x2000);
  assert (wifi::kMessageTarget == wifi::kConfig && !(wifi::kMessageOpen.value & wifi::kMessageVectors));
  assert (wifi::kMessageSet[0].offset == wifi::kMessageMask && wifi::kMessageSet[0].value == wifi::kWhole);
  assert (wifi::lineArmed (0xa003) && !wifi::lineArmed (0xa007) && !wifi::lineArmed (0xa001) && !wifi::lineArmed (2));
  puts ("PASS: dma words: the stream table's hash over all 65536 device numbers, the chip at slot 0x15 and the port at "
        "slot 0, page words inside 36 bits, the window clear of the bridge, line 173 level triggered and enabled");
}
