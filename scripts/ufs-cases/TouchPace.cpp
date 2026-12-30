// SPDX-License-Identifier: GPL-2.0-or-later
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <initializer_list>
#include "FrameReports.h"
#include "touch/TouchProtocol.h"

static touch::Frame fingers (std::initializer_list<touch::Contact> contacts)
{
  touch::Frame frame = {};
  for (const touch::Contact &contact : contacts) frame.contacts[frame.count++] = contact;
  return frame;
}

static uint16_t place (const touch::Pace &pace, unsigned index)
{
  return pace.held.contacts[index].x;
}

static unsigned scroll (uint32_t period, uint32_t every, bool hold, unsigned &empty, uint32_t &oldest)
{
  touch::Pace pace = {};
  touch::Swaps swaps = {1, 1000};
  unsigned sent = 1, before = 0;
  uint32_t taken = 1000;
  empty = oldest = 0;
  assert (touch::paceFrame (pace, fingers ({{1, 0, 0}}), hold, swaps, 1000, 1000) == touch::kSendFrame);
  for (uint32_t now = 1001; now <= 2000; now++) {
    if ((now - 1000) % period == 0) {
      empty += sent == before;
      before = sent;
      swaps = {swaps.count + 1, now};
    }
    if ((now - 1000) % every == 0) {
      const unsigned send = touch::paceFrame (pace, fingers ({{1, (uint16_t)now, 0}}), hold, swaps, now, now);
      assert (send == (hold ? 0u : (unsigned)touch::kSendFrame));
      sent += send == touch::kSendFrame;
      taken = now;
    }
    if (touch::paceDue (pace, swaps, now)) {
      assert (hold && place (pace, 0) == taken && pace.at == taken);
      oldest = now - pace.since > oldest ? now - pace.since : oldest;
      sent++;
    }
  }
  return sent;
}

int main ()
{
  unsigned empty = 0;
  uint32_t oldest = 0;
  assert (scroll (17, 8, false, empty, oldest) == 126 && !empty);
  assert (scroll (17, 8, true, empty, oldest) == 59 && !empty && oldest <= touch::kPaceMs);
  assert (scroll (400, 8, true, empty, oldest) > 100 && oldest <= touch::kPaceMs);

  touch::Pace pace = {};
  touch::Swaps swaps = {7, 100};
  assert (touch::paceFrame (pace, fingers ({{1, 10, 0}}), true, swaps, 101, 1) == touch::kSendFrame && !pace.waiting);
  assert (!touch::paceDue (pace, swaps, 500));
  assert (!touch::paceFrame (pace, fingers ({{1, 11, 0}}), true, swaps, 102, 2) && !touch::paceDue (pace, swaps, 102));
  assert (!touch::paceFrame (pace, fingers ({{1, 12, 0}}), true, swaps, 110, 3) && !touch::paceDue (pace, swaps, 117));
  assert (pace.since == 102 && place (pace, 0) == 12 && pace.at == 3);
  assert (touch::paceDue (pace, swaps, 118) && !touch::paceDue (pace, swaps, 119));

  assert (!touch::paceFrame (pace, fingers ({{1, 13, 0}}), true, swaps, 119, 4));
  swaps = {8, 119};
  assert (touch::paceDue (pace, swaps, 119) && place (pace, 0) == 13 && !touch::paceDue (pace, swaps, 119));

  assert (!touch::paceFrame (pace, fingers ({{1, 14, 0}}), true, swaps, 120, 5));
  assert (touch::paceFrame (pace, fingers ({}), true, swaps, 121, 6) == (touch::kSendHeld | touch::kSendFrame));
  assert (place (pace, 0) == 14 && pace.at == 5 && !touch::paceDue (pace, swaps, 500));
  assert (touch::paceFrame (pace, fingers ({}), true, swaps, 122, 7) == touch::kSendFrame);

  assert (touch::paceFrame (pace, fingers ({{1, 20, 0}}), true, swaps, 123, 8) == touch::kSendFrame);
  assert (!touch::paceFrame (pace, fingers ({{1, 21, 0}}), true, swaps, 124, 9));
  assert (touch::paceFrame (pace, fingers ({{1, 22, 0}, {2, 30, 0}}), true, swaps, 125, 10)
          == touch::kSendFrame);
  assert (!pace.waiting && !touch::paceFrame (pace, fingers ({{2, 31, 0}, {1, 23, 0}}), true, swaps, 126, 11));
  assert (touch::paceFrame (pace, fingers ({{2, 32, 0}}), true, swaps, 127, 12)
          == (touch::kSendHeld | touch::kSendFrame));
  assert (place (pace, 0) == 31 && place (pace, 1) == 23);

  assert (!touch::paceFrame (pace, fingers ({{2, 33, 0}}), true, swaps, 143, 13));
  assert (!touch::paceDue (pace, swaps, 143) && touch::paceDue (pace, swaps, 144));

  assert (!touch::paceFrame (pace, fingers ({{2, 34, 0}}), true, {9, 145}, 145, 14));
  assert (touch::paceFrame (pace, fingers ({{2, 35, 0}}), false, {9, 145}, 146, 15) == touch::kSendFrame);
  assert (!pace.waiting && !touch::paceFrame (pace, fingers ({{2, 36, 0}}), true, {10, 150}, 153, 16));
  assert (touch::paceDue (pace, {10, 150}, 153));
  assert (!touch::paceFrame (pace, fingers ({{2, 37, 0}}), true, {10, 150}, 154, 17));
  assert (touch::paceFrame (pace, fingers ({}), false, {10, 150}, 155, 0) == (touch::kSendHeld | touch::kSendFrame));

  swaps = {11, UINT32_MAX - 2};
  assert (touch::paceFrame (pace, fingers ({{1, 40, 0}}), true, swaps, UINT32_MAX - 1, 18) == touch::kSendFrame);
  assert (!touch::paceFrame (pace, fingers ({{1, 41, 0}}), true, swaps, UINT32_MAX, 19));
  assert (touch::paceLeft (pace, UINT32_MAX, 4) == 4 && touch::paceLeft (pace, 11, 4) == 4);
  assert (touch::paceLeft (pace, 12, 4) == 3 && touch::paceLeft (pace, 14, 4) == 1);
  assert (touch::paceLeft (pace, 40, 4) == 1);
  assert (!touch::paceDue (pace, swaps, 14) && touch::paceDue (pace, swaps, 15));

  const frame_times times = {5, 17, 100};
  assert (frame_reports_of (1000, 0, 0, &times) == FRAME_NO_FINGER);
  assert (frame_reports_of (1000, 900, 1001, &times) == FRAME_NO_FINGER);
  assert (frame_reports_of (1000, 901, 0, &times) == FRAME_WITHOUT_REPORT);
  assert (frame_reports_of (1000, 988, 1005, &times) == FRAME_WITHOUT_REPORT);
  assert (frame_reports_of (1000, 989, 1005, &times) == FRAME_WITH_REPORT);
  assert (frame_reports_of (1000, 988, 1004, &times) == FRAME_WITH_REPORT);
  assert (frame_reports_of (1000, 988, 999, &times) == FRAME_WITH_REPORT);
  assert (frame_reports_of (1000, 1001, 1001, &times) == FRAME_WITH_REPORT);
  puts ("PASS: touch pace: a held move goes with the next frame, 16 ms later or at once without frames, the newest "
        "place each time and one report a frame; a finger down or up goes at once, a lift after the held place; a "
        "frame without a report is one with none from 12 ms before its start to 5 ms after it");
}
