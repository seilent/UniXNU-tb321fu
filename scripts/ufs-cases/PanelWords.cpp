// SPDX-License-Identifier: GPL-2.0-or-later
#include <cassert>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include "PanelWords.h"

static const panel::Wanted kWanted = {0xd5100000, 0xd60a0000, 0xfa0000, 6400, 1600, 2560};
static const uint32_t kLines = 2850, kAcross = 2314;

static panel::Reads lit ()
{
  panel::Reads reads = {};
  reads.bank = {true, 3, 0x80021c00, 3, 0x10000, 0xe0, 0};
  for (panel::Link &link : reads.link) link = {0, kAcross << 16 | 40, kLines * kAcross, 0, 1, 0, 0, 0, 184, true};
  reads.control[0].links = 6;
  reads.milliHertz = 120004;
  reads.half[0] = reads.half[1] = 7;
  return reads;
}

static panel::Pipe pipe (uint32_t source, uint32_t width, uint32_t place)
{
  panel::Pipe one = {};
  one.source = one.reading = source;
  one.stride = 6400;
  one.format = 3u << 9 | 3u << 12;
  one.size = 2560u << 16 | width;
  one.place = place;
  return one;
}

static panel::Reads whole ()
{
  panel::Reads reads = lit ();
  reads.pipe[0] = pipe (kWanted.first, 1600, 0);
  reads.control[0].stage[0][0] = reads.control[0].stage[1][0] = 1u << 24 | 1;
  return reads;
}

static panel::Reads halves ()
{
  panel::Reads reads = lit ();
  reads.pipe[4] = pipe (kWanted.first, 800, 0);
  reads.pipe[5] = pipe (kWanted.first, 800, 800);
  reads.control[0].stage[0][0] = 1u << 18;
  reads.control[0].stage[1][0] = 1u << 21;
  return reads;
}

static panel::Reads rects ()
{
  panel::Reads reads = lit ();
  reads.pipe[1] = pipe (kWanted.first, 800, 0);
  reads.pipe[1].second = reads.pipe[1].secondReading = kWanted.first + 3200;
  reads.pipe[1].secondSize = reads.pipe[1].size;
  reads.pipe[1].stride |= 6400u << 16;
  reads.pipe[1].secondFormat = reads.pipe[1].format;
  reads.pipe[1].rects = 3;
  reads.control[0].stage[0][0] = 1u << 3;
  reads.control[0].stage[1][3] = 1u << 4;
  return reads;
}

static void refused (const panel::Reads &reads, const char *why)
{
  panel::Plan plan;
  const char *fault = panel::judge (reads, kWanted, plan);
  if (!fault || strcmp (fault, why)) {
    printf ("wanted \"%s\", got \"%s\"\n", why, fault ? fault : "as expected");
    assert (false);
  }
}

template <typename Change> static void broken (const char *why, Change change)
{
  for (panel::Reads reads : {whole (), halves (), rects ()}) {
    change (reads);
    refused (reads, why);
  }
}

static panel::Pipe &first (panel::Reads &reads)
{
  for (panel::Pipe &one : reads.pipe) if (one.source) return one;
  return reads.pipe[0];
}

static void plans ()
{
  panel::Plan plan;
  assert (!panel::judge (whole (), kWanted, plan));
  assert (plan.count == 1 && plan.flush == 0x15018 && plan.mask == 1 && plan.lit == 1 && plan.reads);
  assert (plan.registers[0].offset == 0x4014 && plan.registers[0].reading == 0x40a4 && !plan.registers[0].add);
  assert (!panel::judge (halves (), kWanted, plan));
  assert (plan.count == 2 && plan.mask == (1u << 11 | 1u << 12) && plan.lit == 0x30);
  assert (plan.registers[0].offset == 0x24014 && plan.registers[1].offset == 0x26014 && !plan.registers[1].add);
  assert (!panel::judge (rects (), kWanted, plan));
  assert (plan.count == 2 && plan.mask == 2 && plan.registers[1].offset == 0x6018 && plan.registers[1].add == 3200);
  panel::Reads reads = whole ();
  reads.pipe[0].reading = 0;
  assert (!panel::judge (reads, kWanted, plan) && !plan.reads);
  reads = whole ();
  reads.milliHertz = 165010;
  assert (!panel::judge (reads, kWanted, plan));
  reads = whole ();
  reads.link[1].passed++;
  assert (!panel::judge (reads, kWanted, plan));
  reads.link[1].passed -= 2;
  assert (!panel::judge (reads, kWanted, plan));
  reads = whole ();
  reads.pipe[7] = pipe (kWanted.first, 1600, 0);
  assert (!panel::judge (reads, kWanted, plan) && plan.lit == 1);
  reads.control[0].stage[2][2] = 2u << 4;
  refused (reads, "a lit pipe has another size or place");
  reads.control[0].stage[2][2] = 0;
  reads.control[0].fetch = 1u << 3;
  refused (reads, "a staged pipe is not fetched");
  reads.control[0].fetch = 1u << 16;
  assert (!panel::judge (reads, kWanted, plan) && plan.lit == 1);
  reads.control[0].stage[0][0] = reads.control[0].stage[1][0] = 0;
  reads.control[0].stage[0][1] = 1;
  assert (!panel::judge (reads, kWanted, plan) && plan.lit == 1);
  reads.control[0].flush = 1u << 25;
  assert (!panel::judge (reads, kWanted, plan));
  reads.control[2] = reads.control[0];
  reads.control[0] = {};
  assert (!panel::judge (reads, kWanted, plan) && plan.flush == 0x17018);
}

static void measured ()
{
  panel::Reads reads = {};
  reads.bank = {true, 3, 0x80021c00, 0x00000003, 0x0001f000, 0x000000e0, 0x00000400};
  for (panel::Link &link : reads.link) link = {0x80800000, 0x02700014, 0x001b22e0, 0, 1, 0, 0, 0, 184, true};
  reads.control[0].links = 0x00000006;
  reads.control[0].fetch = 0x00030000;
  reads.control[0].stage[0][0] = reads.control[0].stage[1][0] = 0x0100002d;
  for (uint32_t i = 0; i < 2; i++) {
    reads.pipe[i] = pipe (0xd5100000, 0x320, i * 0x320);
    reads.pipe[i].format = 0x000237ff;
  }
  reads.milliHertz = 119999;
  reads.half[0] = reads.half[1] = 0x8485e2b59d732325;
  panel::Plan plan;
  assert (!panel::judge (reads, kWanted, plan));
  assert (plan.count == 2 && plan.flush == 0x15018 && plan.mask == 3 && plan.lit == 3 && plan.reads);
  assert (plan.registers[0].offset == 0x4014 && !plan.registers[0].add && plan.registers[0].reading == 0x40a4);
  assert (plan.registers[1].offset == 0x6014 && !plan.registers[1].add && plan.registers[1].reading == 0x60a4);
  assert (panel::lastLine (reads.link) == 2500 && panel::stayFor (reads.milliHertz) == 2);
  assert (panel::clocksRun (0x80000003, 0xf822f800, 1, 1));
}

static void refusals ()
{
  using panel::Reads;
  broken ("no stream entry for the display", [] (Reads &r) { r.bank.found = false; });
  broken ("the display's stream goes to no bank", [] (Reads &r) { r.bank.route = 1u << 16; });
  broken ("the display's bank translates", [] (Reads &r) { r.bank.control |= 1; });
  broken ("a link does not run", [] (Reads &r) { r.link[1].running = 0; });
  broken ("a link does not count its refreshes", [] (Reads &r) { r.link[1].passed = 0; });
  broken ("a link does not count its refreshes", [] (Reads &r) { r.link[0].moves = false; });
  broken ("a link does not count its refreshes", [] (Reads &r) {
    for (panel::Link &link : r.link) link.passed = 0, link.moves = false;
  });
  broken ("the links differ in their times", [] (Reads &r) { r.link[1].down++; });
  broken ("the links differ in their refreshes", [] (Reads &r) { r.link[1].passed += 2; });
  broken ("the links differ in their refreshes", [] (Reads &r) { r.link[1].passed -= 2; });
  broken ("the lines of a refresh are too few", [] (Reads &r) { r.link[0].down = r.link[1].down = 2560 * kAcross; });
  broken ("the lines of a refresh are too few", [] (Reads &r) { r.link[0].across = r.link[1].across = 0; });
  broken ("the early fetch begins inside the picture", [] (Reads &r) {
    r.link[1].config = 1u << 31;
    r.link[1].fetchFrom = 2559 * kAcross;
  });
  broken ("the early fetch begins inside the picture", [] (Reads &r) {
    for (panel::Link &link : r.link) {
      link.config = 1u << 31;
      link.first = 260 * kAcross;
      link.end = 2820 * kAcross - 1;
      link.fetchFrom = 2700 * kAcross;
    }
  });
  broken ("the refresh rate is neither 120 nor 165 Hz", [] (Reads &r) { r.milliHertz = 60000; });
  broken ("the refresh rate is neither 120 nor 165 Hz", [] (Reads &r) { r.milliHertz = 0; });
  broken ("a control drives one link alone", [] (Reads &r) { r.control[0].links = 2; });
  broken ("not one control for both links", [] (Reads &r) { r.control[0].links = 0; });
  broken ("not one control for both links", [] (Reads &r) { r.control[1].links = 6; });
  broken ("a pipe points into the free half", [] (Reads &r) { r.pipe[9].source = kWanted.other + 6400; });
  broken ("a lit pipe reads another format", [] (Reads &r) { first (r).format = 2u << 9; });
  broken ("a lit pipe reads another format", [] (Reads &r) { first (r).format |= 1u << 30; });
  broken ("a lit pipe starts elsewhere", [] (Reads &r) { first (r).source += 6400; });
  broken ("a lit pipe has another stride", [] (Reads &r) { first (r).stride ^= 128; });
  broken ("a lit pipe has another size or place", [] (Reads &r) { first (r).size -= 1u << 16; });
  broken ("a lit pipe has another size or place", [] (Reads &r) { first (r).place = 1u << 16; });
  broken ("the lit pipes do not cover the panel", [] (Reads &r) {
    for (auto &one : r.control[0].stage) for (uint32_t &word : one) word = 0;
  });
  broken ("a flush is left open", [] (Reads &r) { r.control[0].flush = ~0u; });
  broken ("the free half changes", [] (Reads &r) { r.half[1]++; });
  Reads reads = halves ();
  reads.control[0].stage[1][0] = 0;
  refused (reads, "the lit pipes do not cover the panel");
  reads = rects ();
  reads.control[0].stage[1][3] = 0;
  refused (reads, "a lit pipe has a rectangle that is not staged");
  reads.pipe[1].rects = 0;
  reads.control[0].stage[0][0] = 0;
  reads.control[0].stage[5][3] = 1u << 4;
  refused (reads, "a lit pipe has a rectangle that is not staged");
  reads = rects ();
  reads.pipe[1].secondFormat = 2u << 9;
  refused (reads, "a lit pipe reads another format");
}

struct Run
{
  uint32_t period, copy;
  bool shared, one;
};

static uint32_t pictureOf (const Run &run, uint32_t refresh)
{
  const uint32_t begun = refresh / run.period, at = refresh % run.period;
  if (at >= run.copy) return begun + 1;
  return run.shared ? 1000000 + refresh : begun;
}

static uint64_t grantsBy (const Run &run, uint32_t refresh)
{
  return refresh / run.period + (run.one || refresh % run.period >= run.copy);
}

static panel::Signs signs (const Run &run)
{
  panel::Signs state = {};
  for (uint32_t refresh = 1; refresh <= 1200; refresh++) {
    const uint32_t picture = pictureOf (run, refresh - 1), sign[2] = {picture, picture ^ 5};
    for (int again = 0; again < 2; again++) panel::signStep (state, refresh, sign, grantsBy (run, refresh), run.one);
  }
  return state;
}

static void signatures ()
{
  const panel::Signs clean = signs ({2, 2, false, false});
  assert (!clean.loose[0] && !clean.loose[1] && !clean.missed && clean.changes > 550 && clean.refreshes == 1199);
  const panel::Signs slow = signs ({7, 3, false, false});
  assert (!slow.loose[0] && slow.changes > 160);
  const panel::Signs seamed = signs ({2, 2, true, false});
  assert (seamed.loose[0] > 500);
  const panel::Signs control = signs ({4, 2, true, true});
  assert (control.loose[1] > 250 && !control.loose[0]);
  panel::Signs state = {};
  uint32_t sign[2] = {1, 1};
  panel::signStep (state, 10, sign, 0, false);
  panel::signStep (state, 14, sign, 0, false);
  assert (state.missed == 3 && !state.changes && !state.pairs);
  sign[1] = 2;
  panel::signStep (state, 15, sign, 0, false);
  assert (state.changes == 1 && !state.loose[0]);
  sign[1] = 3;
  panel::signStep (state, 18, sign, 0, false);
  assert (state.changes == 2 && !state.loose[0]);
  sign[1] = 4;
  panel::signStep (state, 19, sign, 0, false);
  assert (state.changes == 3 && state.loose[0] == 1);
  sign[1] = 5;
  panel::signStep (state, 20, sign, 0, true);
  assert (state.changes == 4 && state.loose[0] == 1 && !state.loose[1]);
  panel::signStep (state, 21, sign, 1, true);
  panel::signStep (state, 30, sign, 1, true);
  sign[1] = 6;
  panel::signStep (state, 31, sign, 1, true);
  assert (state.loose[1] == 1);
}

static void turns ()
{
  panel::Turn turn = {};
  turn.frame = 100;
  turn.sign[0] = 7;
  turn.sign[1] = 9;
  uint32_t sign[2] = {7, 9};
  panel::turnStep (turn, 100, sign);
  panel::turnStep (turn, 101, sign);
  assert (turn.refreshes == 1 && !panel::turnFault (turn, 0) && panel::turnFault (turn, 1));
  panel::Turn split = turn;
  sign[0] = 8;
  panel::turnStep (split, 102, sign);
  assert (!strcmp (panel::turnFault (split, 1), "the signature did not change once on each link"));
  sign[1] = 1;
  panel::turnStep (split, 103, sign);
  assert (!strcmp (panel::turnFault (split, 1), "the links changed in different refreshes"));
  panel::turnStep (turn, 102, sign);
  panel::turnStep (turn, 103, sign);
  assert (!panel::turnFault (turn, 1));
  panel::turnStep (turn, 105, sign);
  assert (!strcmp (panel::turnFault (turn, 1), "a refresh was missed"));
}

static void stays ()
{
  assert (panel::stayFor (120004) == 2 && panel::stayFor (165010) == 3);
  assert (!panel::stayed (10, 10, 2) && panel::stayed (11, 10, 2) && !panel::stayed (11, 10, 3));
  assert (panel::stayed (0, 0xffffffff, 2) && !panel::stayed (0xffffffff, 0xffffffff, 2));
  panel::Link link = lit ().link[0];
  assert (panel::lastLine (link) == kLines - 60);
  link.config = 1u << 31;
  link.fetchFrom = 2826 * kAcross + 1;
  assert (panel::lastLine (link) == 2766);
  assert (!panel::lastLine (panel::Link ()));
  panel::Link early = link;
  early.fetchFrom = 0;
  assert (panel::lastLine (early) == 2500);
  for (uint32_t fetch : {0u, 1u, 100 * kAcross, 2559 * kAcross, 2560 * kAcross, kLines * kAcross, ~0u}) {
    early.fetchFrom = fetch;
    assert (panel::lastLine (early) == 2500);
  }
  early.fetchFrom = 2849 * kAcross;
  assert (panel::lastLine (early) == 2789);
  early.first = 260 * kAcross;
  early.end = 2820 * kAcross - 1;
  for (uint32_t fetch : {0u, 1u, 259 * kAcross, 2820 * kAcross, 2849 * kAcross + 1, kLines * kAcross, ~0u}) {
    early.fetchFrom = fetch;
    assert (!panel::fetchInside (early));
  }
  for (uint32_t fetch : {260 * kAcross, 1000 * kAcross, 2820 * kAcross - 1}) {
    early.fetchFrom = fetch;
    assert (panel::fetchInside (early));
  }
  panel::Reads reads = lit ();
  assert (panel::lastLine (reads.link) == kLines - 60);
  reads.link[1] = link;
  assert (panel::lastLine (reads.link) == 2766);
}

static void compares ()
{
  uint32_t seen[2][panel::kParts] = {}, buffer = 1;
  uint64_t compared = 0, at = 0, copy = 0;
  while (compared < 2 * panel::kParts) {
    copy++;
    if (copy % 97) buffer = 1 - buffer;
    if (!panel::compareDue (copy - at, 64, buffer, compared)) continue;
    assert (copy - at >= 64 && copy - at <= 66);
    at = copy;
    seen[buffer][compared++ % panel::kParts]++;
  }
  for (auto &parts : seen) for (uint32_t times : parts) assert (times == 1);
  assert (!panel::compareDue (64, 0, 0, 0) && !panel::compareDue (63, 64, 0, 0) && !panel::compareDue (64, 64, 1, 0));
}

int main ()
{
  compares ();
  turns ();
  stays ();
  plans ();
  measured ();
  refusals ();
  signatures ();
  assert (panel::clocksRun (1, 1u << 31, 1, 1) && !panel::clocksRun (1u << 31, 1u << 31, 1, 1));
  assert (!panel::clocksRun (1, 0, 1, 1) && !panel::clocksRun (1, 1u << 31, 1u << 31, 1));
  assert (!panel::clocksRun (1, 1u << 31, 1, 1u << 31) && panel::clocksRun (1u << 31 | 3, 1u << 31, 1, 1));
  assert (!panel::clocksRun (~0u, 1u << 31, 1, 1));
  assert (panel::stageWord (5, 0) == 0x24 && panel::stageWord (4, 0) == 0x10 && panel::stageWord (5, 4) == 0xcc);
  assert (!panel::freed (2, 2, 5, 4) && !panel::freed (0, 2, 4, 4) && panel::freed (1, 2, 5, 4));
  assert (panel::freed (0, 2, 0, 0xffffffff));
  assert (!panel::oneBuffer (5, 0) && panel::oneBuffer (9, 10));
  assert (!panel::oneBuffer (10, 10) && panel::oneBuffer (20, 10));
  assert (panel::untilRefresh (0, 2850, 8333) == 2000 && panel::untilRefresh (2849, 2850, 8333) == 100);
  assert (panel::untilRefresh (2500, 2850, 8333) == 1023 && panel::untilRefresh (3000, 2850, 8333) == 100);
  puts ("PASS: panel words: three lit layouts planned, each wrong word refused, the free rule, the signature counts");
}
