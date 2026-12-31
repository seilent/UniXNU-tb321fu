// SPDX-License-Identifier: GPL-2.0-or-later
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <deque>
#include <random>
#include <vector>
#include "FrameCount.h"
#include "FrameList.h"
#include "LinkRule.h"

struct Frame {
  Frame *next;
  unsigned number;
};

struct Sized {
  static Frame *next (Frame *frame)
  {
    return frame->next;
  }
  static void set (Frame *frame, Frame *next)
  {
    frame->next = next;
  }
  static uint32_t length (Frame *frame)
  {
    return 60 + frame->number;
  }
};

struct Interface {
  uint32_t held, frames, counts, pushes;
  uint64_t bytes, given;
  void queue (Frame *frame)
  {
    assert (!frame->next && frame->number == held);
    held++;
    given += Sized::length (frame);
    frame->number = 0;
    frame->next = frame;
  }
  void count (uint32_t more, uint32_t length)
  {
    frames += more;
    bytes += length;
    counts++;
  }
  void push ()
  {
    pushes++;
    assert (counts == pushes && frames == held && bytes == given);
  }
};

struct Chain {
  static void set (Frame *frame, Frame *next)
  {
    frame->next = next;
  }
};

static void lists ()
{
  static const unsigned kMost = 5;
  network::FrameList<Frame *, Chain, kMost> list;
  assert (!list.begin () && !list.take () && list.end ());
  std::vector<Frame> frames (200000);
  std::deque<unsigned> plain;
  std::mt19937 random (20261231);
  unsigned added = 0, got = 0, lost = 0, spilled = 0;
  bool busy = false;
  for (unsigned round = 0; round < frames.size (); round++) {
    frames[round] = {&frames[0], round};
    switch (random () % 8) {
    case 0:
      assert (list.begin () == (!busy && !plain.empty ()));
      busy = busy || !plain.empty ();
      break;
    case 1:
    case 2:
      list.settle (list.count, 0);
      for (Frame *frame = list.take (); frame; frame = frame->next, got++) {
        assert (!plain.empty () && plain.front () == frame->number);
        plain.pop_front ();
      }
      assert (plain.empty ());
      assert (list.end ());
      busy = false;
      break;
    case 3:
      if (random () % 50 == 0) {
        for (Frame *frame = list.spill (); frame; frame = frame->next, spilled++) {
          assert (plain.front () == frame->number);
          plain.pop_front ();
        }
        assert (plain.empty ());
        busy = false;
      } else {
        const bool ended = list.end ();
        assert (ended == plain.empty ());
        busy = busy && !ended;
        if (random () % 8 == 0) {
          list.rest ();
          busy = false;
        }
      }
      break;
    default:
      if (list.add (&frames[round])) {
        assert (plain.size () < kMost);
        plain.push_back (round);
        added++;
      } else {
        assert (plain.size () == kMost);
        lost++;
      }
    }
    assert (list.count == plain.size ());
  }
  assert (added == got + spilled + plain.size () && list.passed == got && list.dropped == lost + spilled);
  assert (got > 1000 && lost > 1000 && spilled > 100);
}

static void links ()
{
  using network::LinkStep;
  using network::linkStep;
  using network::linkTold;
  const uint32_t down = network::kLinkDown, up = network::kLinkUp;
  assert (linkTold (0, true) == up && linkTold (up, true) == up && linkTold (up, false) == down);
  assert (linkTold (down, true) == (down | up) && linkTold (down | up, false) == down);
  assert (network::kSettingsRead == 3 && (network::kUpdatesRead & network::kSwitchesRead) == 0);
  for (unsigned word = 0; word < 32; word++) {
    const uint32_t told = word & 3;
    const bool open = word & 4, gone = word & 8, allowed = word & 16;
    const LinkStep step = linkStep (told, open, gone, allowed);
    assert (step != LinkStep::Up || (allowed && !gone && told == up));
    assert (step != LinkStep::Wait || (!allowed && !gone && told == up));
    assert (!(gone && open) || step == LinkStep::Down);
    assert (!(told & down) || step == LinkStep::Down);
    assert (told || gone || step == LinkStep::None);
  }
}

static void ends ()
{
  using network::LinkStep;
  using network::linkFirst;
  using network::linkShown;
  using network::linkStep;
  const uint32_t enabled = network::kEnabled, silent = network::kNoRadio;
  for (unsigned level = 0; level < 10; level++) {
    const bool radio = level >= 6;
    uint32_t state = linkFirst (level);
    assert (!linkShown (state));
    state |= enabled;
    assert (linkShown (state) == !radio);
    if (!radio) {
      continue;
    }
    assert (linkStep (0, false, true, true) == LinkStep::None && !linkShown (state));
    assert (linkStep (network::kLinkUp, false, true, true) == LinkStep::None && !linkShown (state));
    assert (linkStep (network::kLinkUp, false, false, false) == LinkStep::Wait && !linkShown (state));
    assert (linkStep (network::kLinkUp, false, false, true) == LinkStep::Up);
    state &= ~silent;
    assert (linkShown (state) && !linkShown (state & ~enabled));
    assert (linkStep (0, true, true, true) == LinkStep::Down);
    state |= silent;
    assert (!linkShown (state) && !linkShown ((state & ~enabled) | enabled));
  }
}

static void counts ()
{
  Interface interface = {0, 0, 0, 0, 0, 0};
  std::vector<Frame> frames (1000);
  uint64_t bytes = 0;
  unsigned given = 0, pushes = 0;
  for (unsigned most : {0u, 1u, 2u, 256u, 741u}) {
    Frame *chain = nullptr;
    for (unsigned at = most; at-- > 0;) {
      frames[given + at] = {chain, given + at};
      chain = &frames[given + at];
      bytes += 60 + given + at;
    }
    given += most;
    network::framesGive<Sized> (interface, chain);
    assert (interface.frames == given && interface.bytes == bytes && interface.pushes == ++pushes);
  }
  assert (given == 1000 && interface.held == 1000);
}

int main ()
{
  lists ();
  counts ();
  links ();
  ends ();
  puts ("PASS: frames: 200000 steps on a frame list against a plain queue, none lost without a count; 1000 frames "
        "in chains given to an interface one by one and counted with their bytes before each push; a join "
        "raises en0 only after both settings notes, en0 has no link before it and after a failed start, and the end of "
        "the driver takes it down");
}
