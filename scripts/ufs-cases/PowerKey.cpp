// SPDX-License-Identifier: GPL-2.0-or-later
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <map>
#include <string>
#include <vector>
#include "PowerKey.h"

struct Pmic {
  uint32_t version = 0x70000000, peripheral = 0x1300, subtype = 9, status = 0, failing = 0, reg = 0;
};

static uint32_t read (void *context, uint64_t address)
{
  const Pmic &p = *static_cast<Pmic *> (context);
  if (address == TB321FU_RTC_CORE)
    return p.version;
  if (address == TB321FU_RTC_CORE + 4)
    return 8;
  if (address >= TB321FU_RTC_CORE + 0x2000 && address < TB321FU_RTC_CORE + TB321FU_RTC_CORE_BYTES)
    return (address - TB321FU_RTC_CORE - 0x2000) / 4 == 5 ? p.peripheral : 0;
  if (address >= TB321FU_RTC_OWNERS && address < TB321FU_RTC_OWNERS + TB321FU_RTC_OWNERS_BYTES)
    return 0;
  assert ((address - TB321FU_RTC_CHANNELS) / 0x20 == 5);
  if (address % 0x20 == 0x8)
    return p.failing == p.reg ? 3 : 1;
  assert (address % 0x20 == 0x18);
  return 0xffffff00 | (p.reg == 0x05 ? p.subtype : p.status);
}

static void write (void *context, uint64_t address, uint32_t value)
{
  Pmic &p = *static_cast<Pmic *> (context);
  assert (address == TB321FU_RTC_CHANNELS + 0x20 * 5 && value >> 27 == 1 && (value & 0x07fff00f) == 0);
  p.reg = value >> 4 & 0xff;
  assert (p.reg == 0x05 || p.reg == 0x10);
}

static std::string found (Pmic p)
{
  const tb321fu_rtc_io io = {&p, read, write};
  uint32_t place = 9, subtype = 9;
  const char *refusal = tb321fu_key_find (&io, &place, &subtype);
  assert (refusal || (place == 5 && subtype == 9));
  return refusal ? refusal : "ok";
}

static void finds ()
{
  Pmic p;
  assert (found (p) == "ok");
  p.version = 0x50000000;
  assert (found (p) == "refused (arbiter version)");
  p = {};
  p.peripheral = 0x0800;
  assert (found (p) == "refused (peripheral absent)");
  p = {};
  p.failing = 0x05;
  assert (found (p) == "refused (subtype unread)");
  p = {};
  p.subtype = 8;
  assert (found (p) == "refused (another subtype)");
  p = {};
  const tb321fu_rtc_io io = {&p, read, write};
  bool down = true;
  for (const uint32_t status : {0x00u, 0x7fu, 0x80u, 0xffu}) {
    p.status = status;
    assert (tb321fu_key_read (&io, 5, &down) && down == (status >= 0x80));
  }
  p.failing = 0x10;
  assert (!tb321fu_key_read (&io, 5, &down));
}

struct Look {
  uint64_t until;
  char state;
};

static std::string ends (const std::vector<Look> &looks, uint64_t step = 100)
{
  tb321fu_key key = {};
  std::string text;
  uint64_t now = 0;
  for (const Look &look : looks) {
    for (; now < look.until; now += step) {
      const tb321fu_key_end end = tb321fu_key_step (&key, now, look.state != '?', look.state == 'd');
      if (end != TB321FU_PRESS_NONE)
        text += std::string (end == TB321FU_PRESS_SHORT ? "short" : end == TB321FU_PRESS_RESTART ? "restart" : "reset") +
                "@" + std::to_string (now) + " ";
    }
  }
  return text;
}

int main ()
{
  finds ();
  assert (ends ({{1000, 'u'}, {30000, 'd'}}) == "restart@3000 reset@15000 ");
  assert (ends ({{1000, 'u'}, {3100, 'd'}, {60000, 'u'}}) == "restart@3000 reset@15000 ");
  assert (ends ({{1000, 'u'}, {3000, 'd'}, {60000, 'u'}}) == "short@3000 ");
  assert (ends ({{1000, 'u'}, {1100, 'd'}, {1200, 'u'}, {1300, 'd'}, {4000, 'u'}}) == "short@1100 short@1300 ");
  assert (ends ({{60000, 'd'}}).empty ());
  assert (ends ({{5000, 'd'}, {5100, 'u'}, {7200, 'd'}}) == "restart@7100 ");
  assert (ends ({{5000, 'd'}, {6000, '?'}, {60000, 'd'}}).empty ());
  assert (ends ({{1000, 'u'}, {2500, 'd'}, {2600, '?'}, {4600, 'd'}, {4700, 'u'}}) == "short@4600 ");
  assert (ends ({{1000, 'u'}, {2500, 'd'}, {2600, '?'}, {4700, 'd'}}) == "restart@4600 ");
  assert (ends ({{1000, 'u'}, {30000, 'd'}}, 600).empty ());
  puts ("PASS: power key: other arbiters, an absent PON, an unread or another subtype refused; a hold of 2 s asks for "
        "one restart and 12 s later for one reset, held on or not; a shorter press, a key held since the start, an "
        "unread status inside a hold and looks more than 500 ms apart ask for none");
}
