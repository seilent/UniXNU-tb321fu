// SPDX-License-Identifier: GPL-2.0-or-later
#include <cassert>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <vector>
#include "PanelWords.h"

static const panel::Wanted kWanted = {0xd5100000, 0xd60a0000, 0xfa0000, 6400, 1600, 2560, 0xb8000000};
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
  for (uint32_t buffers : {2u, 3u}) {
    uint32_t seen[panel::kBuffers][panel::kParts] = {}, shown = 0, leaving = buffers - 1;
    uint64_t compared = 0, at = 0, copy = 0;
    while (compared < buffers * panel::kParts) {
      copy++;
      const uint32_t buffer = panel::nextBuffer (buffers, shown, leaving);
      if (copy % 97) leaving = shown, shown = buffer;
      if (!panel::compareDue (copy - at, 64, buffer, compared, buffers)) continue;
      assert (copy - at >= 64 && copy - at <= 66 + buffers);
      at = copy;
      seen[buffer][compared++ % panel::kParts]++;
    }
    for (uint32_t i = 0; i < panel::kBuffers; i++) {
      for (uint32_t times : seen[i]) assert (times == (i < buffers ? 1u : 0u));
    }
  }
  assert (!panel::compareDue (64, 0, 0, 0) && !panel::compareDue (63, 64, 0, 0) && !panel::compareDue (64, 64, 1, 0));
}

static void places ()
{
  using Runs = std::vector<panel::Run>;
  const auto claim = [] (const Runs &runs, const Runs &kept = {}) {
    return panel::claimRun (runs.data (), static_cast<uint32_t> (runs.size ()), kept.data (),
                            static_cast<uint32_t> (kept.size ()), kWanted.bytes);
  };
  const auto free = [&claim] (const Runs &runs, const Runs &kept = {}) {
    const panel::Claim one = claim (runs, kept);
    return !one.absent && !one.fault && one.owner.base == 0xb8000000;
  };
  const auto absent = [&claim] (const Runs &runs, const char *why, const Runs &kept = {}) {
    const panel::Claim one = claim (runs, kept);
    return one.absent && !one.fault && !strcmp (one.absent, why);
  };
  const auto taken = [&claim] (const Runs &runs, uint64_t base) {
    const panel::Claim one = claim (runs);
    return !one.absent && one.fault && one.owner.base == base &&
           !strcmp (one.fault, "another run overlaps the free run");
  };
  const panel::Run good = {0xb8000000, 0x192a0000}, none = {}, high = {0x8c0000000, 0x13fe00000};
  const char *const nowhere = "no free run begins at the place", *const back = "the loader keeps the place back";
  const char *const tight = "the free run is too short";
  assert (free ({good}) && free ({none, high, good, none}) && free ({{0xb8000000, 0xfa0000}}));
  assert (free ({{0xb7000000, 0x1000000}, good}) && free ({{0xb8000000, 0xfa0000}, {0xb8fa0000, 0x1000}}));
  assert (absent ({}, nowhere) && absent ({none, none}, nowhere) && absent ({high}, nowhere));
  assert (absent ({{0xb8fa0000, 0x1000000}}, nowhere) && absent ({{0xb7000000, 0x1000000}}, nowhere));
  assert (absent ({{0xb8001000, 0x1000000}}, nowhere) && absent ({{0xb7000000, 0x3000000}}, nowhere));
  assert (absent ({{0xb7000000, 0x3000000}, {0xb8001000, 0x1000000}}, nowhere));
  assert (absent ({{0xb8000000, 0xf9f000}}, tight));
  assert (absent ({{0xb8000000, 0x400000}, {0xb8401000, 0x1000000}}, tight));
  assert (absent ({{0xb8401000, 0x1000000}, {0xb8000000, 0x400000}}, tight));
  assert (absent ({{0xb8001000, 0x1000000}, {0xb7000000, 0x3000000}}, nowhere));
  assert (absent ({good}, back, {{0xb8f9f000, 0x1000}}) && absent ({good}, back, {none, {0xb7fff000, 0x1001}}));
  assert (absent ({good}, back, {{0xb8000000, 0x1000}}) && free ({good}, {{0xb8fa0000, 0x1000}, {0xb7fff000, 0x1000}}));
  assert (taken ({good, good}, 0xb8000000) && taken ({good, {0xb8f9f000, 0x1000}}, 0xb8f9f000));
  assert (taken ({good, {0xd129f000, 0x1000}}, 0xd129f000) && free ({good, {0xd12a0000, 0x1000}}));
  assert (taken ({{0xb8000000, 0x400000}, {0xb83ff000, 0x1000}}, 0xb83ff000));
  assert (taken ({{0xb83ff000, 0x1000}, {0xb8000000, 0x400000}}, 0xb83ff000));
  assert (taken ({{0xb8f9f000, 0x1000}, good}, 0xb8f9f000) && taken ({good, {0xb7000000, 0x1000001}}, 0xb7000000));
  assert (taken ({good, {0, UINT64_MAX}}, 0) && free ({{0xd12a0000, 0x1000}, good}));
  assert (taken ({{0xb7000000, 0x1000001}, good}, 0xb7000000) && taken ({{0, UINT64_MAX}, good}, 0));

  panel::Reads reads = whole ();
  reads.third[0] = reads.third[1] = 9;
  const auto fault = [&reads] { return panel::claimReads (reads, kWanted).fault; };
  const char *const points = "a pipe points into the place";
  assert (!fault ());
  reads.pipe[9].second = kWanted.third + 6400;
  reads.pipe[9].stride = 6400u << 16;
  reads.pipe[9].secondSize = 2u << 16;
  assert (!fault ());
  reads.pipe[9].rects = 2;
  assert (!strcmp (fault (), points));
  assert (panel::claimReads (reads, kWanted).owner.base == 0xb8001900);
  assert (panel::claimReads (reads, kWanted).owner.bytes == 12800);
  reads.pipe[9] = {};
  reads.pipe[3].source = kWanted.third + kWanted.bytes;
  assert (!fault ());
  reads.pipe[3].source--;
  assert (!strcmp (fault (), points));
  reads.pipe[3] = {};
  reads.third[1]++;
  assert (!strcmp (fault (), "the memory of the place changes") && !panel::claimReads (reads, kWanted).absent);
  assert (panel::baseOf (kWanted, 0) == kWanted.first && panel::baseOf (kWanted, 1) == kWanted.other);
  assert (panel::baseOf (kWanted, 2) == kWanted.third);
  for (uint32_t shown = 0; shown < 3; shown++) {
    for (uint32_t leaving = 0; leaving < 3; leaving++) {
      if (shown == leaving) continue;
      const uint32_t next = panel::nextBuffer (3, shown, leaving);
      assert (next < 3 && next != shown && next != leaving);
    }
  }
  assert (panel::nextBuffer (2, 0, 1) == 1 && panel::nextBuffer (2, 1, 0) == 0);
}

struct Glass
{
  uint64_t now;
  uint32_t active, waiting, flush, latched, miss, chances;

  uint32_t frame () const { return static_cast<uint32_t> (now / 8333); }
  uint32_t line () const { return static_cast<uint32_t> (now % 8333 * kLines / 8333); }
  bool uses (uint32_t buffer) const { return buffer == active || (flush && buffer == waiting); }
  void pass (uint32_t us)
  {
    const uint32_t before = frame ();
    now += us;
    if (frame () == before || !flush || (miss && ++chances % 7 < miss)) return;
    active = waiting;
    flush = 0;
    latched++;
  }
};

struct Shown
{
  uint32_t copies, wrong, lost, shortest, longest;
};

static Shown glass (uint32_t buffers, bool rule, uint32_t least, uint32_t most, uint32_t miss = 0)
{
  Glass glass = {100 * 8333, 0, 0, 0, 0, miss, 0};
  Shown result = {0, 0, 0, ~0u, 0};
  uint32_t shown = 0, leaving = buffers - 1, shownAt = 0, random = 1;
  const auto free = [&] { return panel::freed (glass.flush, 1, glass.frame (), shownAt); };
  const auto turn = [&] {
    const bool stayed = panel::stayed (glass.frame (), shownAt + 1, 2) && glass.line () < 2766;
    return panel::turnCome (rule ? buffers : 2, free (), stayed);
  };
  for (const uint64_t end = glass.now + 10000000; glass.now < end; result.copies++) {
    while (buffers == 2 && rule && !free ()) glass.pass (50);
    const uint32_t target = panel::nextBuffer (buffers, shown, leaving);
    random = random * 1103515245 + 12345;
    bool wrong = glass.uses (target);
    for (uint32_t left = (least + (random >> 16) % (most - least + 1)) / 50; left; left--) {
      glass.pass (50);
      wrong = wrong || glass.uses (target);
    }
    while (!turn ()) glass.pass (50);
    result.wrong += wrong || glass.uses (target);
    result.lost += glass.flush;
    if (result.copies) {
      const uint32_t stayed = glass.frame () - shownAt;
      result.shortest = stayed < result.shortest ? stayed : result.shortest;
      result.longest = stayed > result.longest ? stayed : result.longest;
    }
    glass.waiting = target;
    glass.flush = 1;
    leaving = shown;
    shown = target;
    shownAt = glass.frame ();
  }
  assert (glass.latched + glass.flush + result.lost == result.copies);
  return result;
}

static void glasses ()
{
  for (uint32_t buffers : {2u, 3u}) {
    for (uint32_t least : {100u, 3000u, 8300u, 14000u, 16500u, 20000u, 40000u}) {
      const Shown one = glass (buffers, true, least, least), mixed = glass (buffers, true, least, 2 * least);
      assert (!one.wrong && !one.lost && one.shortest >= 2 && !mixed.wrong && !mixed.lost && mixed.shortest >= 2);
      assert (one.copies <= 602 && mixed.copies <= 602);
      for (uint32_t miss : {1u, 2u, 3u, 5u}) {
        const Shown late = glass (buffers, true, least, 2 * least, miss);
        assert (!late.wrong && !late.lost && late.shortest >= 2);
      }
    }
  }
  const Shown two = glass (2, true, 15000, 15000), three = glass (3, true, 15000, 15000);
  assert (two.copies >= 595 && three.copies >= 595 && two.longest == 2 && three.longest == 2);
  const Shown slowTwo = glass (2, true, 18000, 18000), slowThree = glass (3, true, 18000, 18000);
  assert (slowTwo.copies <= 405 && slowThree.copies >= 520 && slowThree.longest == 3);
  assert (glass (2, false, 15000, 15000).wrong > 100);
  const Shown over = glass (3, false, 15000, 15000, 3);
  assert (over.lost > 20 && over.wrong > 20);
}

int main ()
{
  compares ();
  places ();
  glasses ();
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
  puts ("PASS: panel words: three lit layouts planned, each wrong word refused, the free rule, the signature counts, "
        "the third buffer's place, no copy into a buffer in use with two and with three");
}
