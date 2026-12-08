// SPDX-License-Identifier: GPL-2.0-or-later
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <initializer_list>
#include "PersistStop.h"

int main ()
{
  for (uint32_t state : {0U, 4U, 5U, 7U}) assert (persist::storeStop (2, state));
  for (uint32_t state : {1U, 2U, 3U, 6U}) assert (!persist::storeStop (2, state));
  for (unsigned mode : {0U, 1U})
    for (uint32_t state : {0U, 1U, 2U, 3U, 4U, 5U, 6U, 7U}) assert (!persist::storeStop (mode, state));
  puts ("PASS: persistent store: with sheng-data-persist=2 states 0, 4, 5 and 7 stop the boot, states 1, 2, 3 and 6 "
        "do not, and no state stops it in modes 0 and 1");
}
