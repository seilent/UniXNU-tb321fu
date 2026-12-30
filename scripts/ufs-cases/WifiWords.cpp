// SPDX-License-Identifier: GPL-2.0-or-later
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <cstring>
#include "Wifi.h"

static wifi::Reading read (uint32_t volts, uint32_t on, uint32_t mode)
{
  const uint32_t words[3] = {volts, on, mode};
  return wifi::reading (words);
}

int main ()
{
  const wifi::Reading good = read (0xffffe354, 0xffffffff, 0xfffffffe);
  assert (good.millivolts == 852 && good.on == 1 && good.mode == 6);
  const wifi::Reading off = read (0x2000, 2, 8);
  assert (!off.millivolts && !off.on && !off.mode);
  unsigned rails = 0;
  for (const wifi::Rail &rail : wifi::kRail) {
    assert (strlen (rail.name) < 8 && rail.millivolts <= 0x1fff);
    assert (!wifi::atVoltage (rail, read (0, 1, 7)));
    if (!rail.millivolts) {
      assert (!strcmp (rail.name, "clka1") && !wifi::atVoltage (rail, read (0x1fff, 1, 7)));
      continue;
    }
    rails++;
    assert (wifi::atVoltage (rail, read (rail.millivolts, 0, 0)) && wifi::atVoltage (rail, read (0x1fff, 1, 7)));
    assert (!wifi::atVoltage (rail, read (rail.millivolts - 1, 1, 7)));
  }
  assert (rails == 9);
  const uint32_t up = 1u << 16;
  assert (wifi::switchOn (wifi::kPcieSwitch, 0, up) && wifi::switchOn (wifi::kPhySwitch, 0, up));
  assert (wifi::switchOn (wifi::kPcieSwitch, 8, up) && !wifi::switchOn (wifi::kPhySwitch, 8, up));
  assert (!wifi::switchOn (wifi::kPcieSwitch, 1, up) && wifi::switchOn (wifi::kPhySwitch, 1, up));
  assert (!wifi::switchOn (wifi::kPcieSwitch, 0, ~up) && !wifi::switchOn (wifi::kPhySwitch, 0, UINT32_MAX));
  puts ("PASS: wifi words: nine rails and the RF clock, a voltage, enable and mode without the bits beside them, a "
        "rail proven at its voltage and not below, a supply switch on by its vote and its status");
}
