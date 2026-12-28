// SPDX-License-Identifier: GPL-2.0-or-later
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <map>
#include <string>
#include <vector>
#include "Rtc.h"

struct Arbiter {
  uint32_t version = 0x70000000, count = 512, status = 1, waits = 3, waited = 0, failing = 0;
  std::map<uint32_t, uint32_t> maps {{3, 0x7100}, {9, 0x7100}, {12, 0x7100}, {200, 0x6100}};
  std::map<uint32_t, uint32_t> owners {{3, 2}, {9, 0}, {12, 3}, {200, 0}};
  uint32_t control = 0x80, offset = 1794173691, drift = 0;
  std::vector<uint32_t> counters {4260774, 4260775};
  size_t counted = 0;
  uint32_t place = 0, data = 0, reg = 0, wanted = 9;
};

static uint32_t read (void *context, uint64_t address)
{
  Arbiter &a = *static_cast<Arbiter *> (context);
  assert (address % 4 == 0);
  if (address == TB321FU_RTC_CORE)
    return a.version;
  if (address == TB321FU_RTC_CORE + 4)
    return 0xabc00000 | a.count;
  if (address >= TB321FU_RTC_CORE + 0x2000 && address < TB321FU_RTC_CORE + TB321FU_RTC_CORE_BYTES) {
    const auto at = a.maps.find (static_cast<uint32_t> (address - TB321FU_RTC_CORE - 0x2000) / 4);
    return at == a.maps.end () ? 0 : at->second;
  }
  if (address >= TB321FU_RTC_OWNERS && address < TB321FU_RTC_OWNERS + TB321FU_RTC_OWNERS_BYTES)
    return a.owners.at (static_cast<uint32_t> (address - TB321FU_RTC_OWNERS) / 4);
  assert (address >= TB321FU_RTC_CHANNELS && address < TB321FU_RTC_CHANNELS + TB321FU_RTC_CHANNELS_BYTES);
  assert ((address - TB321FU_RTC_CHANNELS) / 0x20 == a.place);
  if (address % 0x20 == 0x8)
    return a.waited++ < a.waits ? 0 : a.failing == a.reg ? a.status : 1;
  assert (address % 0x20 == 0x18);
  return a.data;
}

static void write (void *context, uint64_t address, uint32_t value)
{
  Arbiter &a = *static_cast<Arbiter *> (context);
  assert (address >= TB321FU_RTC_CHANNELS && address < TB321FU_RTC_CHANNELS + TB321FU_RTC_CHANNELS_BYTES);
  assert (address % 0x20 == 0 && value >> 27 == 1 && (value & 0x07fff008) == 0);
  a.place = static_cast<uint32_t> (address - TB321FU_RTC_CHANNELS) / 0x20;
  a.waited = 0;
  a.reg = value >> 4 & 0xff;
  const uint32_t peripheral = a.maps.at (a.place) >> 8, reg = a.reg, bytes = (value & 7) + 1;
  if (peripheral == 0x61 && reg == 0x46 && bytes == 1)
    a.data = 0xffffff00 | a.control;
  else if (peripheral == 0x61 && reg == 0x48 && bytes == 4)
    a.data = a.counters[a.counted < a.counters.size () ? a.counted++ : a.counters.size () - 1];
  else if (peripheral == 0x71 && reg == 0xbc && bytes == 4) {
    assert (a.place == a.wanted);
    a.data = a.offset;
    a.offset += a.drift;
  } else
    assert (!"another register");
}

static std::string read_with (Arbiter a, uint32_t counter = 0, uint32_t offset = 0)
{
  const tb321fu_rtc_io io = {&a, read, write};
  uint32_t c = 1, o = 1;
  const char *verdict = tb321fu_rtc_read (&io, &c, &o);
  assert (c == counter && o == offset);
  return verdict ? verdict : "ok";
}

static void reads ()
{
  Arbiter a;
  assert (read_with (a, 4260775, 1794173691) == "ok");
  a.counters = {0x0040ffff, 0x00410000};
  assert (read_with (a, 0x00410000, 1794173691) == "ok");
  a.counters = {0x0041ffff, 0x00410000, 0x00410001};
  assert (read_with (a, 0x00410001, 1794173691) == "ok");
  a.counters = {50, 40, 30, 20, 10};
  assert (read_with (a, 10) == "refused (counter unread)");
  a = {};
  a.offset = 0;
  assert (read_with (a, 4260775) == "no offset");
  a.offset = UINT32_MAX;
  assert (read_with (a, 4260775, UINT32_MAX) == "no offset");
  a = {};
  a.control = 0;
  assert (read_with (a) == "refused (counter stopped)");
  a = {};
  a.owners[9] = 1;
  a.wanted = 3;
  assert (read_with (a, 4260775, 1794173691) == "ok");
  a = {};
  a.drift = 1;
  assert (read_with (a, 4260775, 1794173695) == "refused (offset unread)");
  for (const uint32_t version : {0x50000000u, 0x80000000u}) {
    a = {};
    a.version = version;
    assert (read_with (a) == "refused (arbiter version)");
  }
  for (const uint32_t count : {0u, 200u, 1025u}) {
    a = {};
    a.count = count;
    assert (read_with (a) == "refused (peripheral absent)");
  }
  for (const uint32_t status : {0u, 3u, 5u, 9u}) {
    a = {};
    a.status = status;
    a.failing = 0x46;
    assert (read_with (a) == "refused (control unread)");
    a.failing = 0x48;
    assert (read_with (a) == "refused (counter unread)");
    a.failing = 0xbc;
    assert (read_with (a, 4260775) == "refused (offset unread)");
  }
}

static void taken ()
{
  const uint64_t build = 1798344122, right = 1798434465;
  const uint32_t counter = 4260774, offset = 1794173691, sum = counter + offset;
  assert (sum == right);
  for (const uint64_t kept : {uint64_t (0), right + 240, right + 3600})
    assert (tb321fu_rtc_taken (build, kept, sum));
  assert (!tb321fu_rtc_taken (build, right + 3601, sum));
  assert (!tb321fu_rtc_taken (build, right + 240, sum - 86000));
  assert (!tb321fu_rtc_taken (build, 0, offset));
  assert (tb321fu_rtc_taken (right, 0, sum) && !tb321fu_rtc_taken (right + 1, 0, sum));
  assert (!tb321fu_rtc_taken (build, 0, static_cast<uint32_t> (right) + offset));
  assert (!tb321fu_rtc_taken (build, 0, UINT32_MAX));
  assert (tb321fu_rtc_taken (right - 315360000 + 1, 0, sum));
  assert (!tb321fu_rtc_taken (right - 315360000, 0, sum));
}

int main ()
{
  reads ();
  taken ();
  puts ("PASS: rtc: a late answer, the counter over a carry, an unsteady counter or offset, no offset, a stopped "
        "counter, other arbiters, absent peripherals, no answer and errors at each register, the owned mapping "
        "or the first one, a sum before the build, over ten years after it or over an hour behind the kept clock");
}
