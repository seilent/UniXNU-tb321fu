// SPDX-License-Identifier: GPL-2.0-or-later
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include "TouchProtocol.h"

static void frames (touch::Recovery &state, uint8_t value, unsigned count)
{
  uint8_t frame[touch::kFrameBytes];
  memset (frame, value, sizeof frame);
  for (unsigned at = 0; at < count; at++) touch::recoveryFrame (state, frame);
}

static bool transfer (uint64_t done, unsigned held, uint64_t hold, uint64_t &apart, uint64_t &spent)
{
  uint64_t now = 5000;
  unsigned at = 0;
  auto clock = [&] {
    now += ++at == held ? hold : 1;
    return now;
  };
  apart = 0;
  const bool found =
    touch::lookFor (200, 10, apart, clock, [&] { return done && now >= 5000 + done; }, [&] { now += 2; });
  spent = now - 5000;
  return found;
}

int main ()
{
  uint64_t apart = 0, spent = 0;
  for (unsigned held = 1; held < 60; held++)
    for (uint64_t hold : {1, 199, 201, 1000, 100000}) {
      assert (transfer (9, held, hold, apart, spent) && transfer (150, held, hold, apart, spent));
      assert (!transfer (0, held, hold, apart, spent) && spent >= 200 && spent <= 210 + hold);
      assert (apart >= (held > 1 ? hold : 1));
    }
  assert (!transfer (300, 0, 0, apart, spent) && transfer (200, 0, 0, apart, spent) && apart == 3);
  assert (transfer (203, 0, 0, apart, spent) && transfer (300, 2, 250, apart, spent) && apart == 250);

  touch::Recovery state = {};
  assert (!touch::recoveryDue (state, 1000));
  frames (state, 0xfd, 1);
  assert (!touch::recoveryDue (state, 1000));
  frames (state, 0x77, 1);
  frames (state, 0xfd, 2);
  assert (!touch::recoveryDue (state, 1000));
  frames (state, 0xfe, 1);
  assert (touch::recoveryDue (state, 1000) && state.byte == touch::kResetError);

  uint8_t finger[touch::kFrameBytes] = {1 << 3 | 1, 1, 2, 3, 4, 0, 2 << 3 | 2, 5, 6, 7, 8};
  uint8_t sum = 0, report[touch::kReportBytes];
  for (uint8_t byte : finger) sum = static_cast<uint8_t> (sum + byte);
  finger[touch::kSumBytes - 1] = static_cast<uint8_t> (-sum);
  touch::Frame held = touch::frameParse (finger);
  touch::Slots slots = {};
  state = {};
  assert (held.count == 2 && touch::reportPack (slots, held, report).downs == 2 && slots.down);
  frames (state, 0xfd, 2);
  assert (!touch::recoveryLift (state, false, held) && held.count == 2);
  frames (state, 0xfd, 1);
  assert (touch::recoveryDue (state, 1000) && touch::recoveryLift (state, false, held) && !held.count);
  assert (touch::reportPack (slots, held, report).ups == 2 && !slots.down);
  assert (!touch::recoveryLift (state, false, held));
  held = touch::frameParse (finger);
  touch::recoveryDone (state, true, 1000);
  assert (!touch::recoveryLift (state, false, held) && touch::recoveryLift (state, true, held));
  held = touch::frameParse (finger);
  frames (state, 0xfd, 3);
  assert (!touch::recoveryDue (state, 1500) && touch::recoveryLift (state, false, held));

  for (uint8_t good : {0x77, 0x00}) {
    frames (state, 0xfd, 3);
    frames (state, good, 1);
    assert (!state.faults && !touch::recoveryDue (state, 1000));
  }
  uint8_t mixed[touch::kFrameBytes];
  memset (mixed, 0xfd, sizeof mixed);
  mixed[5] = 0;
  frames (state, 0xfd, 3);
  touch::recoveryFrame (state, mixed);
  assert (!touch::recoveryDue (state, 1000));

  for (uint32_t start : {5000U, UINT32_MAX - 3000U}) {
    state = {};
    uint32_t now = start;
    for (unsigned tries = 1; tries < touch::kQuickReloads; tries++) {
      frames (state, 0xfd, 3);
      assert (touch::recoveryDue (state, now));
      touch::recoveryDone (state, true, now);
      assert (state.tries == tries && !touch::recoveryDue (state, now + 1999));
      frames (state, 0xfd, 3);
      assert (!touch::recoveryDue (state, now + 1999) && touch::recoveryDue (state, now + 2000));
      now += 2000;
    }
    touch::recoveryDone (state, true, now);
    frames (state, 0xfd, 3);
    assert (!touch::recoveryDue (state, now + 59999) && touch::recoveryDue (state, now + 60000));
    touch::recoveryDone (state, true, now + 60000);
    now += 60000;
    assert (!touch::recoveryDue (state, now + 9999) && state.tries);
    assert (!touch::recoveryDue (state, now + 10000) && !state.tries);
    frames (state, 0xfd, 3);
    assert (touch::recoveryDue (state, now + 10001));
    touch::recoveryDone (state, false, now + 10001);
    assert (!touch::recoveryDue (state, now + 12000) && touch::recoveryDue (state, now + 12001));
    frames (state, 0x00, 1);
    assert (touch::recoveryDue (state, now + 12001));
    touch::recoveryFrame (state, finger);
    assert (!touch::recoveryDue (state, now + 12001));
  }
  const uint8_t across[8] = {0x26, 0xff, 0x63, 0x46, 0x6c, 0x07, 0x65, 0x11};
  const uint8_t down[8] = {0x26, 0x7f, 0x3e, 0x46, 0x9c, 0x04, 0x09, 0x31};
  unsigned ranges = 0, same = 0;
  for (unsigned at = 0; at + 8 <= sizeof touch::kDescriptor; at++)
    ranges += !memcmp (touch::kTurned.bytes + at, across, 8) + !memcmp (touch::kTurned.bytes + at, down, 8);
  for (unsigned at = 0; at < sizeof touch::kDescriptor; at++) same += touch::kTurned.bytes[at] == touch::kDescriptor[at];
  assert (ranges == 2 * touch::kContacts && same == sizeof touch::kDescriptor - 8 * touch::kContacts);
  puts ("PASS: touch recovery: one or two reset frames ask for nothing, the third in a row asks for a "
        "firmware load and lifts the fingers that were down, any other frame clears the count; "
        "a load that failed is due again after 2 s unless a finger comes, the sixth in a row after 60 s, and 10 s without a reset frame "
        "start the count again; a transfer that ended is found after a hold of any length at any look, and one that "
        "never ends is given up after the time spent looking");
}
