// SPDX-License-Identifier: GPL-2.0-or-later
#undef NDEBUG
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>
#include "SmmuTakeover.h"
#include "ArmSmmu4KContext.h"
#include "ArmSmmu4K.c"
#include "ArmSmmu4KContext.c"
#include "DmaWords.h"

static_assert (kWifiIova == wifi::kWindowIova && kWifiWindowBytes == wifi::kWindowBytes, "one window");
static_assert (kWifiTablePages * 512 == wifi::kFirstLeaf + wifi::kWindowPages, "one table layout");

static const uint64_t kArea = 0x8d0000000ULL, kMemory = 0x890000000ULL;
static uint64_t tables[kWifiTablePages * 512], built[kWifiTablePages * 512];
static std::vector<uint32_t> registers (0xd0000 / 4);

static uint32_t get (unsigned at)
{
  return registers.at (at / 4);
}

static void put (unsigned at, uint32_t value)
{
  if (at >= 0x80000 && (at & 0xfff) == 0x58) {
    value = registers.at (at / 4) & ~value;
  }
  registers.at (at / 4) = value;
}

static uint64_t load (uint64_t at)
{
  assert (at >= kArea && at < kArea + sizeof (tables) && !(at & 7));
  return tables[(at - kArea) / 8];
}

static uint64_t physicalOf (uint32_t iova)
{
  uint64_t table = kArea;
  for (unsigned level = 1; level <= 3; level++) {
    const uint64_t entry = load (table + 8 * (iova >> (39 - 9 * level) & 511));
    if ((entry & 3) != 3) {
      return 0;
    }
    table = entry & 0xffffff000ULL;
  }
  return table | (iova & 0xfff);
}

int main ()
{
  registers[0x20 / 4] = 0x4c017e6b;
  registers[0x24 / 4] = 0x60000047;
  registers[0x28 / 4] = 0x00005111;
  const uint32_t streams[] = {0x40, 0x60, 0xb6, 0xa3};
  for (unsigned index = 0; index < 4; index++) {
    registers[0x800 / 4 + 106 - index] = 0x80000000 | streams[index];
    registers[0xc00 / 4 + 106 - index] = 70 - index;
  }
  const UfsSmmuPlan plan = planTouchStream (kWifiStream, kWifiIova, kWifiWindowBytes, get);
  assert (!plan.error && plan.slot == 102 && plan.bank == 66 && !plan.reuse && !touchAsidCheck (plan, get));

  buildWifiTables (tables, kArea);
  ArmSmmu4KConfig config = {};
  config.input_bits = 36;
  config.output_bits = 36;
  config.table_physical = kArea;
  config.leaf_budget = kWifiWindowBytes / 4096;
  ArmSmmu4KResult result = {};
  result.root_physical = kArea;
  result.mair = 0xff44;
  result.table_pages = kWifiTablePages;
  result.start_level = 1;
  ArmSmmu4KContextConfig context = {};
  context.lower = &config;
  context.lower_tables = &result;
  context.id0 = get (0x20);
  context.id2 = get (0x28);
  context.asid = plan.bank;
  context.coherent_walk = 1;
  ArmSmmu4KContextImage words = {}, seen = {};
  assert (ArmSmmu4KEncodeContext (&context, &words) == ArmSmmu4KSuccess);
  TouchBank bank = {};
  const std::vector<uint32_t> before = registers;
  assert (!translateTouchBank (plan, kWifiStream, words, seen, bank, get, put, [] {}));
  assert (ArmSmmu4KValidateContextReadback (&context, &seen) == ArmSmmu4KSuccess);
  assert (get (0x800 + 4 * 102) == 0x80001401 && get (0xc00 + 4 * 102) == 66 && bank.smr == 1);
  const unsigned bankPage = (128 + 66) * 4096;
  for (unsigned at = 0; at < 0xd0000; at += 4) {
    const bool own = (at & ~0xfffu) == bankPage || at == 0x800 + 4 * 102 || at == 0xc00 + 4 * 102 ||
                     at == 0x1000 + 4 * 66 || at == 0x1800 + 4 * 66;
    assert (own || get (at) == before[at / 4]);
  }
  uint32_t leaves = 0;
  assert (!walkWifiTables (seen.ttbr0, kArea, load, leaves) && leaves == wifi::kWindowPages);
  assert (walkWifiTables (seen.ttbr0 + 4096, kArea, load, leaves) && !leaves);
  for (unsigned at : {0u, 1u, 512u, 512u + 127, 512u + 128, 512u + 175, 512u + 176, 1024u, 50u * 512 - 1}) {
    tables[at] ^= 1ull << 12;
    assert (walkWifiTables (seen.ttbr0, kArea, load, leaves));
    tables[at] ^= 1ull << 12;
  }
  for (uint32_t offset : {0u, 0x1fffffu, 0x5ffffffu}) {
    assert (!physicalOf (kWifiIova + offset));
  }
  assert (planTouchStream (kWifiStream, kWifiIova, kWifiWindowBytes, get).error);

  ArmSmmu4KRange range = {};
  range.iova = kWifiIova;
  range.physical = kMemory;
  range.bytes = kWifiWindowBytes;
  range.permissions = ArmSmmu4KRead | ArmSmmu4KWrite | ArmSmmu4KExecute;
  range.writeback = 1;
  range.shareability = 3;
  ArmSmmu4KResult kit = {};
  assert (ArmSmmu4KBuild (&config, &range, 1, built, kWifiTablePages, &kit) == ArmSmmu4KSuccess);
  assert (kit.table_pages == result.table_pages && kit.start_level == result.start_level && kit.mair == result.mair);
  for (uint32_t page = 0; page < wifi::kWindowPages; page++) {
    tables[wifi::kFirstLeaf + page] = wifi::leafWord (kMemory + page * 4096ULL);
  }
  assert (!memcmp (tables, built, sizeof (tables)));
  for (uint32_t offset : {0u, 0x1fffffu, 0x200000u, 0x5ffffffu}) {
    assert (physicalOf (kWifiIova + offset) == kMemory + offset);
  }
  assert (!physicalOf (kWifiIova - 1) && !physicalOf (kWifiIova + kWifiWindowBytes));
  puts ("PASS: wifi stream 0x1401 at group 102 and bank 66 after the storage's and touch's three, no register of "
        "another written; 50 table pages with 24576 empty leaves, each changed link refused; filled they equal the "
        "kit's own tables for the window and end at its edges");
}
