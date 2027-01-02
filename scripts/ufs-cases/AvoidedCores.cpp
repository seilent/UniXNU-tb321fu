// SPDX-License-Identifier: GPL-2.0-or-later
#include <cassert>
#include <cstdint>
#include <cstdio>
#include "kern/tb321fu_front.h"
#include "kern/tb321fu_leave.h"
#include "kern/tb321fu_take.h"

static constexpr uint64_t kAll = 0xff, kAvoided = 0x83;

struct Row
{
  const char *name;
  int core, queued;
  uint64_t dispatching, idle, bound, pending, recommended;
  int wanted;
};

static const Row kRows[] = {
  {"an avoided core was sent, another looks", 1, 1, 0x01, 0x80, 0, 0, kAll, TB321FU_LEAVE},
  {"the sent avoided core itself", 0, 1, 0x01, 0x82, 0, 0, kAll, TB321FU_EXEMPT},
  {"no core is sent and no preferred one is idle", 1, 1, 0, 0x81, 0, 0, kAll, TB321FU_TAKE},
  {"two threads, one core on its way, a preferred one idle", 0, 2, 0x04, 0x18, 0, 0, kAll, 3},
  {"two threads, one core on its way, none idle", 0, 2, 0x04, 0, 0, 0, kAll, TB321FU_TAKE},
  {"two threads, two cores on their way", 0, 2, 0x0c, 0x10, 0, 0, kAll, TB321FU_LEAVE},
  {"three threads, one core on its way", 0, 3, 0x04, 0x18, 0, 0, kAll, TB321FU_TAKE},
  {"a thread put back with no new wake", 7, 1, 0, 0x7c, 0, 0, kAll, 2},
  {"a background thread woke another for core 1", 0, 1, 0x02, 0x7c, 0, 0, kAll, TB321FU_LEAVE},
  {"a bound thread waits for this core", 7, 1, 0x04, 0x18, 0x80, 0, kAll, TB321FU_EXEMPT},
  {"the core on its way has a bound thread", 0, 1, 0x04, 0x18, 0x04, 0, kAll, 3},
  {"a bound thread came later, no preferred core idle", 0, 1, 0x80, 0x02, 0x80, 0, kAll, TB321FU_TAKE},
  {"a signal for this core is pending", 0, 1, 0x04, 0x18, 0, 0x01, kAll, TB321FU_EXEMPT},
  {"a signal for another core is pending", 0, 1, 0x04, 0x18, 0, 0x04, kAll, TB321FU_LEAVE},
  {"the core on its way is not recommended", 0, 1, 0x04, 0, 0, 0, 0xfb, TB321FU_TAKE},
  {"the idle preferred core is not recommended", 0, 1, 0, 0x08, 0, 0, 0xf7, TB321FU_TAKE},
  {"a preferred core", 2, 1, 0x08, 0x10, 0, 0, kAll, TB321FU_EXEMPT},
  {"an empty queue", 0, 0, 0x04, 0x18, 0, 0, kAll, TB321FU_EXEMPT},
};

static unsigned looked, left;

static void everyState (int core)
{
  for (uint64_t dispatching = 0; dispatching <= kAll; dispatching++)
    for (uint64_t idle = 0; idle <= kAll; idle++) {
      if (dispatching & idle)
        continue;
      for (uint64_t bound = dispatching;; bound = (bound - 1) & dispatching) {
        for (int queued = 0; queued <= 9; queued++) {
          const tb321fu_view view = {kAvoided, kAll, dispatching, idle, 0, bound, queued};
          const int chosen = tb321fu_decide (&view, core);
          int coming = 0;
          for (int other = 0; other < 8; other++)
            coming += (dispatching >> other & 1) && !(bound >> other & 1);
          if (chosen >= 0) {
            assert (chosen < 8 && (idle >> chosen & 1) && !(kAvoided >> chosen & 1));
            coming++;
          }
          if (chosen == TB321FU_EXEMPT) {
            assert (((dispatching | bound) >> core & 1) || !queued);
          } else if (chosen == TB321FU_TAKE) {
            assert (coming + 1 < queued || (coming < queued && !(idle & ~kAvoided)));
          } else {
            assert (coming >= queued && !(dispatching >> core & 1));
            left++;
          }
          looked++;
        }
        if (!bound)
          break;
      }
    }
}

static constexpr uint64_t kPreferred = 0x7c, kSmall = 0x03, kAge = 250;

struct Ask
{
  const char *name;
  int core;
  uint64_t running, idle, pending, recommended, sources;
  int asker, taker;
};

static const Ask kAsks[] = {
  {"a preferred core runs dry beside core 0", 4, 0x6d, 0x10, 0, kAll, 0x01, 4, 4},
  {"both small cores are busy", 2, 0xfb, 0x04, 0, kAll, 0x03, 2, 2},
  {"core 0 has a signal already", 4, 0x6f, 0x10, 0x01, kAll, 0x02, 4, 4},
  {"core 1 goes idle beside core 0", 1, 0x7d, 0x02, 0, kAll, 0, 1, TB321FU_NOBODY},
  {"the copier's core goes idle", 7, 0x7f, 0x80, 0, kAll, 0, 7, TB321FU_NOBODY},
  {"the asking core got work, another is idle", 3, 0x4f, 0x30, 0, kAll, 0, 3, 4},
  {"the asking core got work, none is idle", 3, 0x7f, 0, 0, kAll, 0, 3, TB321FU_NOBODY},
  {"the end of a slice with two idle", TB321FU_NOBODY, 0x4f, 0x30, 0, kAll, 0, TB321FU_NOBODY, 4},
  {"an idle core that is not recommended", 4, 0x6f, 0x10, 0, 0xef, 0, 4, TB321FU_NOBODY},
  {"a small core that is not recommended", 4, 0x6f, 0x10, 0, 0xfe, 0x02, 4, 4},
};

struct Look
{
  const char *name;
  uint64_t since, asked;
  int wanted;
};

static const Look kLooks[] = {
  {"no thread that may move", 0, 0, TB321FU_LEFT_ALONE},
  {"no thread that may move, one was asked for", 0, 4600, TB321FU_LEFT_ALONE},
  {"one tick too young", 4751, 0, TB321FU_YOUNG},
  {"just old enough", 4750, 0, TB321FU_RIPE},
  {"begun after this core read its clock", 5001, 0, TB321FU_YOUNG},
  {"asked for one tick less than its age ago", 100, 4751, TB321FU_YOUNG},
  {"asked for its age ago", 100, 4750, TB321FU_RIPE},
  {"asked for after this core read its clock", 100, 5001, TB321FU_YOUNG},
  {"the thread before it was asked for", 4700, 4600, TB321FU_RIPE},
  {"a young one, the thread before it was asked for", 4900, 4850, TB321FU_YOUNG},
};

static unsigned takeOver ()
{
  unsigned asked = 0;
  for (const Ask &ask : kAsks) {
    const tb321fu_cores cores = {kAvoided, kPreferred, ask.recommended, ask.running, ask.idle, ask.pending};
    const uint64_t sources = ask.core < 0 ? 0 : tb321fu_sources (&cores, ask.core);
    if (sources != ask.sources || tb321fu_taker (&cores, ask.asker) != ask.taker) {
      printf ("FAIL: take over: %s\n", ask.name);
      return 0;
    }
  }
  for (uint64_t running = 0; running <= kAll; running++)
    for (uint64_t idle = 0; idle <= kAll; idle++) {
      if (running & idle)
        continue;
      const tb321fu_cores cores = {kAvoided, kPreferred, kAll, running, idle, 0};
      for (int core = 0; core < 8; core++) {
        const uint64_t sources = tb321fu_sources (&cores, core);
        const int taker = tb321fu_taker (&cores, core);
        assert (!(sources & ~kSmall) && !(sources & ~running));
        assert (!sources || ((idle & kPreferred) >> core & 1));
        assert (!sources || taker == core);
        assert (taker == TB321FU_NOBODY ? !(idle & kPreferred) : ((idle & kPreferred) >> taker & 1));
        asked += sources != 0;
      }
    }
  const tb321fu_cores unset = {0, 0, kAll, 0x03, 0xfc, 0};
  assert (!tb321fu_small (&unset) && !tb321fu_sources (&unset, 4) && tb321fu_taker (&unset, 4) == TB321FU_NOBODY);
  for (const Look &look : kLooks)
    if (tb321fu_look (5000, look.since, look.asked, kAge) != look.wanted) {
      printf ("FAIL: take over: %s\n", look.name);
      return 0;
    }
  return asked;
}

struct Front
{
  const char *name;
  uint64_t running, idle, pending, recommended;
  int priorities[8], priority, last, chosen;
};

static const Front kFronts[] = {
  {"every core busy, one fast core with less", 0xff, 0, 0, kAll, {4, 4, 47, 47, 31, 47, 47, 4}, 79, 0, 4},
  {"the small cores idle", 0xfc, 0x03, 0, kAll, {0, 0, 31, 31, 20, 31, 31, 31}, 79, 1, 4},
  {"the copier's core idle", 0x7f, 0x80, 0, kAll, {31, 31, 31, 31, 31, 31, 20, 0}, 79, 7, 6},
  {"a fast core idle", 0xef, 0x10, 0, kAll, {31, 31, 31, 31, 0, 31, 31, 31}, 79, 2, TB321FU_NOBODY},
  {"the same everywhere, last on core 5", 0xff, 0, 0, kAll, {31, 31, 31, 31, 31, 31, 31, 31}, 79, 5, 5},
  {"the same everywhere, last on a small core", 0xff, 0, 0, kAll, {31, 31, 31, 31, 31, 31, 31, 31}, 79, 1, 2},
  {"the same everywhere, no last core", 0xff, 0, 0, kAll, {31, 31, 31, 31, 31, 31, 31, 31}, 79, TB321FU_NOBODY, 2},
  {"less on another core than on the last", 0xff, 0, 0, kAll, {31, 31, 31, 31, 31, 31, 30, 31}, 79, 3, 6},
  {"each fast core at its own priority", 0xff, 0, 0, kAll, {4, 4, 79, 79, 81, 79, 79, 4}, 79, 3, TB321FU_NOBODY},
  {"the lowest has a signal already", 0xff, 0, 0x10, kAll, {31, 31, 47, 46, 4, 47, 47, 31}, 79, 4, 3},
  {"every fast core has a signal", 0xff, 0, 0x7c, kAll, {31, 31, 31, 31, 31, 31, 31, 31}, 79, 4, TB321FU_NOBODY},
  {"the lowest is not recommended", 0xff, 0, 0, 0xfb, {31, 31, 4, 31, 31, 31, 30, 31}, 79, 2, 6},
  {"an idle fast core that is not recommended", 0xef, 0x10, 0, 0xef, {31, 31, 31, 31, 0, 31, 30, 31}, 79, 4, 6},
  {"a core on its way or not started", 0xfb, 0, 0, kAll, {31, 31, 0, 31, 31, 31, 31, 31}, 79, 2, 3},
};

struct Near
{
  const char *name;
  int core;
  uint64_t running, pending, coming;
  bool wanted;
};

static const Near kNears[] = {
  {"a small core ends a turn, one is sent for", 0, 0xff, 0x08, 0x08, true},
  {"the copier's core ends a turn, one is sent for", 7, 0xff, 0x08, 0x08, true},
  {"the small core was idle", 1, 0xfd, 0x08, 0x08, true},
  {"a signal for another thread", 0, 0xff, 0x08, 0, false},
  {"the signal was answered", 0, 0xff, 0, 0x08, false},
  {"this core has a signal too", 0, 0xff, 0x09, 0x08, false},
  {"the core sent for is not running", 0, 0xf7, 0x08, 0x08, false},
  {"a fast core ends a turn", 4, 0xff, 0x08, 0x08, false},
};

struct Turn
{
  const char *name;
  uint64_t coming;
  bool bound, left;
};

static const Turn kTurns[] = {
  {"first look", 0x08, false, true},
  {"second look, the signal still open", 0x08, false, false},
  {"third look, the signal still open", 0x08, false, true},
  {"second look, the signal answered", 0, false, false},
  {"first look at a new signal", 0x08, false, true},
  {"second look, a bound thread waits", 0x08, true, false},
  {"first look, a bound thread waits", 0x08, true, false},
  {"first look after the bound thread", 0x08, false, true},
};

static unsigned inFront ()
{
  unsigned sent = 0;
  for (const Front &front : kFronts) {
    const tb321fu_cores cores = {kAvoided, kPreferred, front.recommended, front.running, front.idle, front.pending};
    if (tb321fu_front (&cores, front.priorities, front.priority, front.last) != front.chosen) {
      printf ("FAIL: in front: %s\n", front.name);
      return 0;
    }
  }
  for (const Near &near : kNears) {
    const tb321fu_cores cores = {kAvoided, kPreferred, kAll, near.running, 0, near.pending};
    if (static_cast<bool> (tb321fu_front_near (&cores, near.coming, near.core)) != near.wanted) {
      printf ("FAIL: in front: %s\n", near.name);
      return 0;
    }
  }
  bool left = false;
  for (const Turn &turn : kTurns) {
    const tb321fu_cores cores = {kAvoided, kPreferred, kAll, kAll, 0, 0x08};
    if (tb321fu_front_look (&cores, turn.coming, 0, turn.bound, &left) != turn.left || left != turn.left) {
      printf ("FAIL: in front: %s\n", turn.name);
      return 0;
    }
  }
  static constexpr int kLevels[] = {4, 31, 47, 79};
  for (uint64_t running = 0; running <= kAll; running++)
    for (uint64_t idle = 0; idle <= kAll; idle++) {
      if (running & idle)
        continue;
      for (uint64_t pending = running & kPreferred;; pending = (pending - 1) & running & kPreferred) {
        tb321fu_cores cores = {kAvoided, kPreferred, kAll, running, idle, pending};
        for (unsigned levels = 0; levels < 1024; levels += 7) {
          int priorities[8] = {4, 4, 0, 0, 0, 0, 0, 4};
          for (int core = 2; core < 7; core++)
            priorities[core] = kLevels[levels >> 2 * (core - 2) & 3];
          const int last = static_cast<int> (levels % 8);
          const int chosen = tb321fu_front (&cores, priorities, 79, last);
          const uint64_t open = running & kPreferred & ~pending;
          bool lower = false;
          for (int core = 2; core < 7; core++)
            lower |= (open >> core & 1) && priorities[core] < (chosen < 0 ? 79 : priorities[chosen]);
          if (chosen < 0) {
            assert (chosen == TB321FU_NOBODY && ((idle & kPreferred) || !lower));
            continue;
          }
          assert (!(idle & kPreferred) && (open >> chosen & 1) && priorities[chosen] < 79 && !lower);
          const int put_off = priorities[chosen];
          priorities[chosen] = 79;
          assert (tb321fu_front (&cores, priorities, put_off, chosen) == TB321FU_NOBODY);
          cores.pending = pending | 1ull << chosen;
          for (int core = 0; core < 8; core++)
            assert ((tb321fu_front_near (&cores, 1ull << chosen, core) != 0) == ((kAvoided >> core & 1) != 0));
          cores.pending = pending;
          sent++;
        }
        if (!pending)
          break;
      }
    }
  const tb321fu_cores unset = {0, 0, kAll, kAll, 0, 0};
  const int none[8] = {};
  assert (tb321fu_front (&unset, none, 79, 4) == TB321FU_NOBODY && !tb321fu_front_near (&unset, kAll, 0));
  return sent;
}

int main ()
{
  for (const Row &row : kRows) {
    const tb321fu_view view = {kAvoided, row.recommended, row.dispatching, row.idle, row.pending, row.bound,
                               row.queued};
    const int chosen = tb321fu_decide (&view, row.core);
    if (chosen != row.wanted) {
      printf ("FAIL: avoided cores: %s: %d, not %d\n", row.name, chosen, row.wanted);
      return 1;
    }
  }
  const unsigned asked = takeOver (), sent = inFront ();
  if (!asked || !sent)
    return 1;
  everyState (0);
  everyState (1);
  everyState (7);
  assert (left && left < looked);
  printf ("PASS: avoided cores: %zu cases; of %u states a core leaves the queue in %u, each with a core for every "
          "thread\n", sizeof (kRows) / sizeof (kRows[0]), looked, left);
  printf ("PASS: take over: %zu cases; in %u states an idle preferred core asks a small one\n",
          sizeof (kAsks) / sizeof (kAsks[0]) + sizeof (kLooks) / sizeof (kLooks[0]), asked);
  printf ("PASS: in front: %zu cases; in %u states a thread goes to the busy fast core of lowest priority, and the one "
          "it puts off to none of them\n",
          sizeof (kFronts) / sizeof (kFronts[0]) + sizeof (kNears) / sizeof (kNears[0]) +
          sizeof (kTurns) / sizeof (kTurns[0]), sent);
}
