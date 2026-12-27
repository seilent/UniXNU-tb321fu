// SPDX-License-Identifier: GPL-2.0-or-later
#include <cassert>
#include <cstdint>
#include <cstdio>
#include "kern/tb321fu_leave.h"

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
  everyState (0);
  everyState (1);
  everyState (7);
  assert (left && left < looked);
  printf ("PASS: avoided cores: %zu cases; of %u states a core leaves the queue in %u, each with a core for every "
          "thread\n", sizeof (kRows) / sizeof (kRows[0]), looked, left);
}
