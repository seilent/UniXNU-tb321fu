// SPDX-License-Identifier: GPL-2.0-or-later
#include <cassert>
#include <cstdint>
#include <cstdio>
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
  const unsigned asked = takeOver ();
  if (!asked)
    return 1;
  everyState (0);
  everyState (1);
  everyState (7);
  assert (left && left < looked);
  printf ("PASS: avoided cores: %zu cases; of %u states a core leaves the queue in %u, each with a core for every "
          "thread\n", sizeof (kRows) / sizeof (kRows[0]), looked, left);
  printf ("PASS: take over: %zu cases; in %u states an idle preferred core asks a small one\n",
          sizeof (kAsks) / sizeof (kAsks[0]) + sizeof (kLooks) / sizeof (kLooks[0]), asked);
}
