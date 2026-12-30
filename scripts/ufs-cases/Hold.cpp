// SPDX-License-Identifier: GPL-2.0-or-later
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <string>
#include "arm64/tb321fu_hold.h"

static tb321fu_hold hold_with (uint32_t deadline, uint32_t heatTest = 0)
{
  tb321fu_hold hold = {};
  hold.deadline = deadline;
  hold.heat_test = heatTest;
  return hold;
}

static tb321fu_look look_at (uint32_t now, uint32_t beats, int cpu = 600, int gpu = 500)
{
  tb321fu_look look = {};
  look.now = now;
  look.beats = beats;
  look.cpu = cpu;
  look.gpu = gpu;
  return look;
}

static tb321fu_hold_end step (tb321fu_hold &hold, const tb321fu_look &look)
{
  return tb321fu_hold_step (&hold, &look);
}

static void heat ()
{
  tb321fu_hold hold = hold_with (0);
  assert (step (hold, look_at (10, 0, 1099)) == TB321FU_HOLD_ON);
  assert (step (hold, look_at (12, 0, 1100)) == TB321FU_HOLD_ON);
  assert (tb321fu_hold_next (&hold, 12) == 13);
  assert (step (hold, look_at (13, 0, 1099)) == TB321FU_HOLD_ON);
  assert (tb321fu_hold_next (&hold, 13) == 15);
  assert (step (hold, look_at (15, 0, 1200)) == TB321FU_HOLD_ON);
  assert (step (hold, look_at (16, 0, 1100)) == TB321FU_HOLD_END_HEAT);
  hold = hold_with (900);
  assert (step (hold, look_at (12, 0, 500, 1100)) == TB321FU_HOLD_ON);
  assert (step (hold, look_at (13, 0, 1100, 500)) == TB321FU_HOLD_END_HEAT);
  hold = hold_with (900, 600);
  assert (step (hold, look_at (600, 0)) == TB321FU_HOLD_ON && step (hold, look_at (601, 0)) == TB321FU_HOLD_ON);
}

static tb321fu_hold_leave warm_at (tb321fu_hold &hold, uint32_t now, int cpu, int gpu = 500, bool shutting = false)
{
  tb321fu_look look = look_at (now, 0, cpu, gpu);
  look.shutting = shutting;
  return tb321fu_hold_warm (&hold, &look);
}

static void warm_for (tb321fu_hold &hold, uint32_t first, uint32_t last, int cpu, int gpu = 500, bool shutting = false)
{
  for (uint32_t now = first; now <= last; now++) {
    assert (warm_at (hold, now, cpu, gpu, shutting) == TB321FU_LEAVE_NOT);
    assert (hold.leaving || tb321fu_hold_next (&hold, now) == now + 1);
  }
}

static void warm ()
{
  tb321fu_hold hold = hold_with (0);
  assert (warm_at (hold, 10, 999) == TB321FU_LEAVE_NOT && tb321fu_hold_next (&hold, 10) == 12);
  warm_for (hold, 12, 21, 1000);
  assert (warm_at (hold, 22, 999) == TB321FU_LEAVE_NOT && tb321fu_hold_next (&hold, 22) == 24);
  assert (hold.over.longest == 9);
  warm_for (hold, 24, 28, 1050);
  assert (warm_at (hold, 29, 999) == TB321FU_LEAVE_NOT);
  warm_for (hold, 31, 34, 500, 1000);
  warm_for (hold, 35, 40, 1000);
  assert (warm_at (hold, 41, 1000) == TB321FU_LEAVE_RESTART && hold.over.longest == 10);
  warm_for (hold, 42, 52, 1050, 500, true);
  assert (warm_at (hold, 53, 400) == TB321FU_LEAVE_RESET && warm_at (hold, 54, 1050) == TB321FU_LEAVE_NOT);
  hold = hold_with (0);
  warm_for (hold, 10, 40, 1000, 500, true);
  hold = hold_with (0);
  warm_for (hold, 10, 15, 1000);
  assert (warm_at (hold, 16, TB321FU_HOLD_NO_HEAT, TB321FU_HOLD_NO_HEAT) == TB321FU_LEAVE_NOT && !hold.warm.on);
  warm_for (hold, 18, 27, 1000);
  assert (warm_at (hold, 28, 1000) == TB321FU_LEAVE_RESTART);
  hold = hold_with (0);
  warm_for (hold, 10, 15, 1000);
  warm_for (hold, 16, 19, 1000, TB321FU_HOLD_NO_HEAT);
  assert (warm_at (hold, 20, 1000) == TB321FU_LEAVE_RESTART);
  hold = hold_with (0);
  for (const uint32_t now : {10u, 11u, 12u}) {
    const tb321fu_look look = look_at (now, 0, now == 10 ? 1050 : 1100);
    assert (step (hold, look) == (now == 12 ? TB321FU_HOLD_END_HEAT : TB321FU_HOLD_ON));
    assert (warm_at (hold, now, look.cpu) == TB321FU_LEAVE_NOT);
  }
  for (const uint32_t test : {200u, 600u}) {
    hold = hold_with (1200, test);
    for (uint32_t now = 0; now < test; now = tb321fu_hold_next (&hold, now))
      assert (step (hold, look_at (now, 0, 400)) == TB321FU_HOLD_ON && warm_at (hold, now, 400) == TB321FU_LEAVE_NOT);
    assert (warm_at (hold, test, TB321FU_HOLD_NO_HEAT, TB321FU_HOLD_NO_HEAT) == TB321FU_LEAVE_NOT);
    warm_for (hold, test + 1, test + 10, 400);
    assert (step (hold, look_at (test + 11, 0, 400)) == TB321FU_HOLD_ON);
    assert (warm_at (hold, test + 11, 400) == TB321FU_LEAVE_RESTART && hold.over.longest == 0);
  }
}

static void blind ()
{
  tb321fu_hold hold = hold_with (900);
  for (uint32_t now = 0; now < 120; now += 2)
    assert (step (hold, look_at (now, 0, TB321FU_HOLD_NO_HEAT)) == TB321FU_HOLD_ON);
  assert (step (hold, look_at (120, 0, TB321FU_HOLD_NO_HEAT)) == TB321FU_HOLD_END_NO_HEAT);
  hold = hold_with (900);
  assert (step (hold, look_at (300, 0, 600, TB321FU_HOLD_NO_HEAT)) == TB321FU_HOLD_ON);
  assert (step (hold, look_at (358, 0, 600, TB321FU_HOLD_NO_HEAT)) == TB321FU_HOLD_ON);
  assert (step (hold, look_at (359, 0)) == TB321FU_HOLD_ON);
  assert (step (hold, look_at (360, 0, TB321FU_HOLD_NO_HEAT)) == TB321FU_HOLD_ON);
  assert (step (hold, look_at (419, 0, TB321FU_HOLD_NO_HEAT)) == TB321FU_HOLD_ON);
  assert (step (hold, look_at (420, 0, TB321FU_HOLD_NO_HEAT)) == TB321FU_HOLD_END_NO_HEAT);
}

static void beats ()
{
  tb321fu_hold hold = hold_with (0);
  assert (step (hold, look_at (899, 0)) == TB321FU_HOLD_ON);
  assert (step (hold, look_at (900, 0)) == TB321FU_HOLD_END_BEAT_FIRST);
  hold = hold_with (0);
  assert (step (hold, look_at (899, 1)) == TB321FU_HOLD_ON && hold.gap == 0);
  assert (step (hold, look_at (1498, 1)) == TB321FU_HOLD_ON);
  assert (step (hold, look_at (1499, 1)) == TB321FU_HOLD_END_BEAT_LAST);
  hold = hold_with (0);
  assert (step (hold, look_at (100, 1)) == TB321FU_HOLD_ON);
  assert (step (hold, look_at (699, 2)) == TB321FU_HOLD_ON && hold.gap == 599);
  assert (step (hold, look_at (759, 3)) == TB321FU_HOLD_ON && hold.gap == 599);
  assert (step (hold, look_at (1358, 3)) == TB321FU_HOLD_ON);
  assert (step (hold, look_at (1359, 3)) == TB321FU_HOLD_END_BEAT_LAST);
  hold = hold_with (1200);
  assert (step (hold, look_at (100, 1)) == TB321FU_HOLD_ON);
  assert (step (hold, look_at (1199, 1)) == TB321FU_HOLD_ON);
  assert (step (hold, look_at (1200, 1)) == TB321FU_HOLD_END_DEADLINE);
  hold = hold_with (1200);
  assert (step (hold, look_at (1199, 0)) == TB321FU_HOLD_ON);
}

static void ends ()
{
  tb321fu_hold hold = hold_with (0);
  tb321fu_look look = look_at (1000, 1);
  look.shutting = true;
  assert (step (hold, look) == TB321FU_HOLD_ON);
  look.now = 1119;
  assert (step (hold, look) == TB321FU_HOLD_ON);
  look.now = 1120;
  assert (step (hold, look) == TB321FU_HOLD_END_SHUTDOWN);
  hold = hold_with (0);
  look = look_at (50, 0);
  look.sleeping = true;
  assert (step (hold, look) == TB321FU_HOLD_END_SLEEP);
  look.returned = true;
  assert (step (hold, look) == TB321FU_HOLD_END_RETURNED);
  hold = hold_with (0);
  assert (step (hold, look_at (100, 1)) == TB321FU_HOLD_ON);
  look = look_at (690, 1);
  look.shutting = true;
  assert (step (hold, look) == TB321FU_HOLD_ON);
  look.now = 809;
  assert (step (hold, look) == TB321FU_HOLD_ON);
  look.now = 810;
  assert (step (hold, look) == TB321FU_HOLD_END_SHUTDOWN);
  hold = hold_with (0);
  tb321fu_hold_answer (&hold, -1);
  tb321fu_hold_answer (&hold, -1);
  tb321fu_hold_answer (&hold, 0);
  tb321fu_hold_answer (&hold, 5);
  tb321fu_hold_answer (&hold, 5);
  assert (step (hold, look_at (50, 0)) == TB321FU_HOLD_ON);
  tb321fu_hold_answer (&hold, 5);
  assert (step (hold, look_at (60, 0)) == TB321FU_HOLD_END_REFUSED);
}

static void access ()
{
  const uint64_t second = 19200000, mark = 40 * second + 7;
  assert (tb321fu_hold_open (0, mark, second) == 0 && tb321fu_hold_open (mark, mark, second) == 0);
  assert (tb321fu_hold_open (mark, mark - 1, second) == 0 && tb321fu_hold_open (UINT64_MAX, mark, second) == 0);
  assert (tb321fu_hold_open (mark, mark + 10 * second - 1, second) == 9);
  assert (tb321fu_hold_open (mark, mark + 10 * second, second) == 10);
  for (const uint32_t deadline : {0u, 1200u}) {
    tb321fu_hold hold = hold_with (deadline);
    tb321fu_look look = look_at (50, 1);
    for (const uint32_t open : {0u, 9u, 0u, 9u}) {
      look.open_s = open;
      assert (step (hold, look) == TB321FU_HOLD_ON);
    }
    look.open_s = 10;
    assert (step (hold, look) == TB321FU_HOLD_END_ACCESS);
    look.shutting = true;
    assert (step (hold, look) == TB321FU_HOLD_END_ACCESS);
    look.open_s = 0;
    assert (step (hold, look) == TB321FU_HOLD_ON);
  }
}

static void pings ()
{
  tb321fu_hold hold = hold_with (0);
  uint32_t count = 0, beats = 0;
  for (uint32_t now = 0; now < 5000; now = tb321fu_hold_next (&hold, now)) {
    beats += now % 60 == 0;
    assert (step (hold, look_at (now, beats)) == TB321FU_HOLD_ON);
    count += tb321fu_hold_ping (&hold, now);
  }
  assert (count == 500 && hold.gap == 60);
  assert (tb321fu_hold_gap (&hold, 5000) == 60 && tb321fu_hold_gap (&hold, 5200) == 220);
  assert (tb321fu_hold_slot (59) == 0 && tb321fu_hold_slot (2399) == 39 && tb321fu_hold_slot (2400) == 40);
  assert (tb321fu_hold_slot (2999) == 40 && tb321fu_hold_slot (3000) == 41);
  hold = hold_with (0);
  assert (tb321fu_hold_ping (&hold, 0) && !tb321fu_hold_ping (&hold, 9) && tb321fu_hold_ping (&hold, 37));
  assert (!tb321fu_hold_ping (&hold, 39) && tb321fu_hold_ping (&hold, 40));
}

static void power ()
{
  assert (tb321fu_power_call (false, true, false) == 0x84000008U);
  assert (tb321fu_power_call (false, false, true) == 0x84000009U);
  assert (tb321fu_power_call (true, false, true) == 0);
  assert (tb321fu_power_call (true, true, false) == 0);
  assert (tb321fu_power_call (false, false, false) == 0);
}

static void server ()
{
  tb321fu_server one = {}, two = {};
  std::string beats;
  for (const int pid : {11, 11, 0, 12, 13, 13, 13, 0, 13}) {
    if (pid)
      tb321fu_server_see (&one, pid);
    beats += tb321fu_server_alive (&one) ? '1' : '2';
  }
  assert (beats == "212221122");
  for (const bool first : {false, true, true, false}) {
    for (const int pid : {first ? 20 : 21, first ? 21 : 20})
      tb321fu_server_see (&two, pid);
    beats += tb321fu_server_alive (&two) ? '1' : '2';
  }
  assert (beats == "2122211222111");
}

static uint64_t kept (uint64_t now, const char *text)
{
  return tb321fu_clock_next (now, text, static_cast<uint32_t> (strlen (text)));
}

static void kept_clock ()
{
  assert (kept (1798000000, "1798000000\n") == 1798000240);
  assert (kept (1798000239, "1798000000\n") == 1798000240);
  assert (kept (1798000240, "1798000000\n") == 0);
  for (const char *tail : {"1798000000\n\n", "1798000000\n00\n", "1798000000\nx"})
    assert (kept (1798000000, tail) == 1798000240);
  assert (kept (1799000000, "1798000000\n") == 0);
  for (const char *odd : {"", "\n", "1798000000", "179800000x\n", "-1798000000\n", " 1798000000\n", "17980000000000\n",
                          "99999999999\n", "1798000000 \n"})
    assert (kept (1798000000, odd) == 0);
}

int main ()
{
  heat ();
  warm ();
  blind ();
  beats ();
  ends ();
  access ();
  pings ();
  power ();
  server ();
  kept_clock ();
  puts ("PASS: hold: heat, a restart after 10 s below it, no heat, both beat limits, a deadline, a shutdown, a sleep, "
        "a returned call, refused pings, an access open for 10 s, a mark later than the clock, the ping lines, "
        "the restart hook in a panic, the process id of WindowServer, the kept clock");
}
