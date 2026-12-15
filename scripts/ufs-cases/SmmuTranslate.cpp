// SPDX-License-Identifier: GPL-2.0-or-later
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <map>
#include <vector>
#include "SmmuTakeover.h"
#include "ArmSmmu4KContext.h"
#include "ArmSmmu4K.c"
#include "ArmSmmu4KContext.c"

struct Access {
  char kind;
  unsigned at;
  uint32_t value;
};

struct Registers {
  std::vector<uint32_t> r = std::vector<uint32_t> (0xd0000 / 4);
  std::vector<Access> log;
  std::map<unsigned, uint32_t> flips;
  unsigned actlr = 0, tlbstatus = 0, tlbBusy = 0, fsr = 0, sctlr = 0;
  bool translating = false;
};

static const unsigned kPages = 128;
static const uint64_t kArea = 0x8d0000000ULL, kDma = 0x8cff00000ULL;
static uint64_t gArea[kTouchTableBytes / 8];

static Registers smmu ()
{
  Registers s;
  s.r[0x20 / 4] = 0x4c017e6b;
  s.r[0x24 / 4] = 0x60000047;
  s.r[0x28 / 4] = 0x00005111;
  s.r[0x800 / 4 + 106] = 0x80000040;
  s.r[0xc00 / 4 + 106] = 70;
  s.r[0x800 / 4 + 105] = 0x80000060;
  s.r[0xc00 / 4 + 105] = 69;
  return s;
}

static uint32_t readAt (Registers &s, unsigned at)
{
  uint32_t value = s.r.at (at / 4);
  if (s.tlbstatus && at == s.tlbstatus) value = (s.tlbBusy && s.tlbBusy--) ? 1 : 0;
  const auto flip = s.flips.find (at);
  if (s.translating && flip != s.flips.end ()) value ^= flip->second;
  s.log.push_back ({'r', at, value});
  return value;
}

static void writeAt (Registers &s, unsigned at, uint32_t value)
{
  s.log.push_back ({'w', at, value});
  if (s.sctlr && at == s.sctlr && value) s.translating = true;
  if (s.actlr && at == s.actlr) value |= 2;
  s.r.at (at / 4) = s.fsr && at == s.fsr ? s.r.at (at / 4) & ~value : value;
}

static UfsSmmuPlan touchPlan (Registers &s, uint16_t stream)
{
  return planTouchStream (stream, kTouchIova, kTouchBufferBytes, [&] (unsigned at) { return s.r.at (at / 4); });
}

struct Bank {
  UfsSmmuPlan plan;
  ArmSmmu4KConfig config;
  ArmSmmu4KResult result;
  ArmSmmu4KContextConfig context;
  ArmSmmu4KContextImage words, seen;
  TouchBank report;
  const char *failure;
};

static Bank build (Registers &s, unsigned index)
{
  Bank b = {};
  const TouchStream stream = touchStream (index);
  b.plan = touchPlan (s, stream.stream);
  assert (!b.plan.error);
  b.config.input_bits = 36;
  b.config.output_bits = 36;
  b.config.table_physical = kArea + index * 4 * 4096ULL;
  b.config.leaf_budget = kTouchBufferBytes / 4096;
  ArmSmmu4KRange ranges[2] = {};
  for (unsigned r = 0; r < stream.count; ++r) {
    ranges[r].iova = kTouchIova + stream.ranges[r].offset;
    ranges[r].physical = kDma + stream.ranges[r].offset;
    ranges[r].bytes = stream.ranges[r].bytes;
    ranges[r].permissions = ArmSmmu4KRead | ArmSmmu4KExecute | (stream.ranges[r].write ? ArmSmmu4KWrite : 0);
    ranges[r].writeback = 1;
    ranges[r].shareability = 3;
  }
  const ArmSmmu4KStatus built = ArmSmmu4KBuild (&b.config, ranges, stream.count, gArea + index * 4 * 512, 4, &b.result);
  assert (built == ArmSmmu4KSuccess);
  b.context.lower = &b.config;
  b.context.lower_tables = &b.result;
  b.context.id0 = s.r[0x20 / 4];
  b.context.id2 = s.r[0x28 / 4];
  b.context.asid = b.plan.bank;
  b.context.coherent_walk = 1;
  const ArmSmmu4KStatus encoded = ArmSmmu4KEncodeContext (&b.context, &b.words);
  assert (encoded == ArmSmmu4KSuccess);
  return b;
}

static void translate (Registers &s, Bank &b, uint16_t stream)
{
  s.log.clear ();
  b.failure = translateTouchBank (b.plan, stream, b.words, b.seen, b.report,
                                  [&] (unsigned at) { return readAt (s, at); },
                                  [&] (unsigned at, uint32_t value) { writeAt (s, at, value); }, [] {});
  b.context.lower_tables = &b.result;
  b.context.lower = &b.config;
  if (!b.failure && ArmSmmu4KValidateContextReadback (&b.context, &b.seen) != ArmSmmu4KSuccess)
    b.failure = "SMMU context readback";
}

static std::vector<Access> writes (const std::vector<Access> &log)
{
  std::vector<Access> out;
  for (const Access &access : log)
    if (access.kind == 'w') out.push_back (access);
  return out;
}

static bool same (const std::vector<Access> &got, const std::vector<Access> &want)
{
  if (got.size () != want.size ()) return false;
  for (size_t i = 0; i < got.size (); ++i)
    if (got[i].kind != want[i].kind || got[i].at != want[i].at ||
        (want[i].kind == 'w' && got[i].value != want[i].value))
      return false;
  return true;
}

static std::vector<Access> touchOrder (const Bank &b, uint16_t stream, uint32_t actlr, uint32_t fsr, unsigned polls)
{
  const unsigned cb = (kPages + b.plan.bank) * 4096, slot = b.plan.slot, bank = b.plan.bank;
  std::vector<Access> want = {{'w', cb, 0}, {'r', cb, 0}, {'r', 0x1800 + 4 * bank, 0}, {'w', 0x1800 + 4 * bank, 1},
                              {'w', 0x1000 + 4 * bank, 0x10000}, {'r', 0x1800 + 4 * bank, 0},
                              {'r', 0x1000 + 4 * bank, 0}, {'r', cb, 0}, {'w', 0xc00 + 4 * slot, bank},
                              {'r', 0xc00 + 4 * slot, 0}, {'w', 0x800 + 4 * slot, 0x80000000U | stream},
                              {'r', 0x800 + 4 * slot, 0}, {'r', 0xc00 + 4 * slot, 0}, {'r', 0x3c, 0}, {'r', 0x10, 0},
                              {'r', cb + 0x4, 0}, {'w', cb + 0x4, actlr & ~2U}, {'r', cb + 0x4, 0},
                              {'r', cb + 0x58, 0}, {'w', cb + 0x58, fsr}, {'r', cb + 0x58, 0},
                              {'w', 0x1000 + 4 * bank, 0x1f300}, {'w', cb, 0},
                              {'w', cb + 0x20, static_cast<uint32_t> (b.words.ttbr0)},
                              {'w', cb + 0x24, static_cast<uint32_t> (b.words.ttbr0 >> 32)},
                              {'w', cb + 0x28, static_cast<uint32_t> (b.words.ttbr1)},
                              {'w', cb + 0x2c, static_cast<uint32_t> (b.words.ttbr1 >> 32)}, {'w', cb + 0x10, 0x38011},
                              {'w', cb + 0x30, 0x8080351c}, {'w', cb + 0x38, 0xff44}, {'w', cb + 0x3c, 0},
                              {'w', cb + 0x618, 0}, {'w', cb + 0x7f0, 0}};
  for (unsigned poll = 0; poll < polls; ++poll) want.push_back ({'r', cb + 0x7f4, 0});
  want.push_back ({'w', cb, 0x1067});
  for (unsigned at : {0x1000 + 4 * bank, 0x1800 + 4 * bank, cb, cb + 0x10, cb + 0x20, cb + 0x24, cb + 0x28, cb + 0x2c,
                      cb + 0x30, cb + 0x38, cb + 0x3c, 0xc00 + 4 * slot, 0x800 + 4 * slot})
    want.push_back ({'r', at, 0});
  return want;
}

static bool refusedInvalid (const Registers &s, const Bank &b, uint32_t stream, const char *why)
{
  const size_t n = s.log.size ();
  const unsigned smr = 0x800 + 4 * b.plan.slot, cb = (kPages + b.plan.bank) * 4096;
  bool translated = false;
  for (const Access &access : s.log) translated = translated || (access.kind == 'w' && access.at == cb && access.value);
  return b.failure && !strcmp (b.failure, why) && n >= 2 && s.log[n - 2].kind == 'w' && s.log[n - 2].at == smr &&
         s.log[n - 2].value == stream && s.log[n - 1].kind == 'r' && s.log[n - 1].at == smr && !translated &&
         s.r[smr / 4] == stream && !b.report.smr;
}

static TouchWalk walk (const Bank &b, unsigned index, uint64_t ttbr0, const char **failure)
{
  TouchWalk counts = {};
  *failure = walkTouchTables (ttbr0, b.result.root_physical, kArea, kDma, touchStream (index), [] (uint64_t at) {
    assert (at >= kArea && at < kArea + kTouchTableBytes && !(at & 7));
    return gArea[(at - kArea) / 8];
  }, counts);
  return counts;
}

int main ()
{
  Registers s = smmu ();
  Bank b6 = build (s, 0);
  assert (b6.plan.slot == 104 && b6.plan.bank == 68);
  assert (b6.words.cbar == 0x1f300 && b6.words.cba2r == 1 && b6.words.tcr == 0x8080351c && b6.words.tcr2 == 0x38011 &&
          b6.words.mair0 == 0xff44 && !b6.words.mair1 && b6.words.sctlr == 0x1067 &&
          b6.words.ttbr0 == (68ULL << 48 | kArea) && b6.words.ttbr1 == 68ULL << 48);
  const unsigned cb68 = (kPages + 68) * 4096;
  s.r[(cb68 + 0x4) / 4] = 0x3;
  s.r[(cb68 + 0x58) / 4] = 0x2;
  s.tlbstatus = cb68 + 0x7f4;
  s.tlbBusy = 2;
  s.fsr = cb68 + 0x58;
  s.sctlr = cb68;
  Registers fresh = s;
  translate (s, b6, 0xb6);
  assert (!b6.failure && same (s.log, touchOrder (b6, 0xb6, 0x3, 0x2, 3)));
  assert (b6.report.actlr[0] == 0x3 && b6.report.actlr[1] == 0x1 && b6.report.fsr[0] == 0x2 && !b6.report.fsr[1] &&
          b6.report.smr == 1);
  assert (s.r[(0x800 + 4 * 104) / 4] == 0x800000b6 && s.r[(0xc00 + 4 * 104) / 4] == 68);
  const char *failure = nullptr;
  TouchWalk counts = walk (b6, 0, b6.seen.ttbr0, &failure);
  assert (!failure && counts.tested == 2 && !counts.faulted && !counts.wrong);
  Registers sticky = fresh;
  sticky.actlr = cb68 + 0x4;
  Bank red = b6;
  translate (sticky, red, 0xb6);
  assert (refusedInvalid (sticky, red, 0xb6, "SMMU ACTLR readback"));
  Registers busy = fresh;
  busy.tlbBusy = 200000;
  red = b6;
  translate (busy, red, 0xb6);
  unsigned polls = 0;
  for (const Access &access : busy.log) polls += access.kind == 'r' && access.at == cb68 + 0x7f4;
  assert (refusedInvalid (busy, red, 0xb6, "SMMU TLB sync") && polls == 100000);
  const struct {
    unsigned at;
    uint32_t bits;
  } quirks[] = {{cb68 + 0x10, 0x60}, {cb68 + 0x10, 0x20}, {cb68 + 0x10, 0x40}, {cb68, 0x1000}};
  for (const auto &quirk : quirks) {
    Registers flipped = fresh;
    flipped.flips[quirk.at] = quirk.bits;
    red = b6;
    translate (flipped, red, 0xb6);
    assert (!red.failure);
  }
  Registers flipped = fresh;
  flipped.flips[cb68 + 0x10] = 0x60;
  red = b6;
  translate (flipped, red, 0xb6);
  assert (!red.failure && red.seen.tcr2 == 0x38071);
  flipped = fresh;
  flipped.flips[cb68] = 0x1000;
  red = b6;
  translate (flipped, red, 0xb6);
  assert (!red.failure && red.seen.sctlr == 0x67);
  unsigned refused = 0;
  for (unsigned at : {0x1000U + 4 * 68, 0x1800U + 4 * 68, cb68, cb68 + 0x10, cb68 + 0x20, cb68 + 0x24, cb68 + 0x28,
                      cb68 + 0x2c, cb68 + 0x30, cb68 + 0x38, cb68 + 0x3c, 0xc00U + 4 * 104, 0x800U + 4 * 104}) {
    for (unsigned bit = 0; bit < 32; ++bit) {
      if ((at == cb68 + 0x10 && (bit == 5 || bit == 6)) || (at == cb68 && bit == 12)) continue;
      flipped = fresh;
      flipped.flips[at] = 1U << bit;
      red = b6;
      translate (flipped, red, 0xb6);
      assert (red.failure && !strcmp (red.failure, "SMMU context readback") &&
              flipped.r[(0x800 + 4 * 104) / 4] == 0x800000b6);
      ++refused;
    }
  }
  assert (refused == 13 * 32 - 3);
  Bank a3 = build (s, 1);
  assert (a3.plan.slot == 103 && a3.plan.bank == 67 && a3.words.ttbr0 == (67ULL << 48 | (kArea + 4 * 4096)));
  const unsigned cb67 = (kPages + 67) * 4096;
  s.tlbstatus = cb67 + 0x7f4;
  s.fsr = cb67 + 0x58;
  translate (s, a3, 0xa3);
  assert (!a3.failure && same (s.log, touchOrder (a3, 0xa3, 0, 0, 1)));
  counts = walk (a3, 1, a3.seen.ttbr0, &failure);
  assert (!failure && counts.tested == 17 && !counts.faulted && !counts.wrong);
  const size_t leaf = 2 * 512 + 481;
  const uint64_t kept = gArea[leaf];
  assert (kept == ((kDma + 0x1000) | 0xf47));
  gArea[leaf] = 0;
  counts = walk (b6, 0, b6.seen.ttbr0, &failure);
  assert (failure && !strcmp (failure, "touch table walk") && counts.tested == 2 && counts.faulted == 1 &&
          !counts.wrong);
  gArea[leaf] = kept ^ 0x1000;
  counts = walk (b6, 0, b6.seen.ttbr0, &failure);
  assert (failure && !strcmp (failure, "touch table walk") && counts.tested == 2 && !counts.faulted &&
          counts.wrong == 1);
  gArea[leaf] = kept;
  assert (gArea[6 * 512 + 482] == ((kDma + 0x2000) | 0xf47) &&
          gArea[6 * 512 + 496] == ((kDma + 0x10000) | 0xfc7));
  counts = walk (b6, 0, b6.seen.ttbr0 + 4096, &failure);
  assert (failure && !strcmp (failure, "touch table walk") && !counts.tested);
  const uint64_t root = gArea[3];
  gArea[3] = (kArea + kTouchTableBytes) | 3;
  counts = walk (b6, 0, b6.seen.ttbr0, &failure);
  assert (failure && !strcmp (failure, "touch table walk") && !counts.tested);
  gArea[3] = root;
  counts = walk (b6, 0, b6.seen.ttbr0, &failure);
  assert (!failure && counts.tested == 2);
  const unsigned cb = (kPages + 66) * 4096;
  for (uint32_t attr : {0U, 1U}) {
    Registers extra = smmu ();
    failure = translateSmmuBank (cb, 66, extraBankWords (0x8c0000000ULL, attr), false,
                                 [&] (unsigned at) { return readAt (extra, at); },
                                 [&] (unsigned at, uint32_t value) { writeAt (extra, at, value); }, [] {});
    const std::vector<Access> want = {{'w', cb, 0}, {'w', cb + 0x20, 0xc0000000U}, {'w', cb + 0x24, 0x8},
                                      {'w', cb + 0x10, 5}, {'w', cb + 0x30, 32U | (1U << 23)},
                                      {'w', cb + 0x38, attr ? 0x44U : 0xffU}, {'w', cb + 0x618, 0},
                                      {'w', cb + 0x7f0, 0}, {'w', cb, 0x61}};
    assert (!failure && same (extra.log, want) && same (writes (extra.log), want));
  }
  puts ("PASS: touch bank 68 for 0xb6 at group 104: configureUfsSmmu's SCTLR 0, CBA2R 1, CBAR 0x10000, S2CR and SMR "
        "read back, ACTLR read 3 written 1 and read back, FSR read 2 written back and read 0, then CBAR 0x1f300, "
        "SCTLR 0, TTBR0 and TTBR1 low and high, TCR2 0x38011, TCR 0x8080351c, MAIR0 0xff44, MAIR1 0, TLBIALL, TLBSYNC, "
        "three TLBSTATUS polls and SCTLR 0x1067, then every word read, the S2CR and the SMR last, the SMR's bit 31 "
        "set; bank 67 for 0xa3 at group 103 in the same order");
  puts ("PASS: touch bank reds: an ACTLR bit 1 that stays set refuses SMMU ACTLR readback and a TLBSTATUS that never "
        "clears refuses SMMU TLB sync after 100000 polls, each before the translating SCTLR and each writing the SMR "
        "invalid, reading it back and reporting its bit 31 clear; TCR2 read 0x38071 and SCTLR read 0x67 pass the kit's "
        "validator, and each of the 413 other one bit changes of a read word, either TTBR half, the S2CR and the SMR "
        "among them, refuses SMMU context readback with the SMR left as written");
  puts ("PASS: walkTouchTables from TTBR0 as read back over the kit's tables: 2 tested for 0xb6 and 17 for 0xa3, none "
        "faulted or wrong; a cleared leaf counts a fault and a changed leaf address a wrong page, each refusing touch "
        "table walk; another root in TTBR0 or a level 1 table descriptor outside the table area refuses before the "
        "walk follows it");
  puts ("PASS: the extra stream block's words from extraBankWords: SCTLR 0, TTBR0 low and high, TCR2 5, TCR, MAIR "
        "0xff or with sheng-wifi-attr=1 0x44, TLBIALL, TLBSYNC and SCTLR 0x61 in that order, with no CBAR, TTBR1, "
        "MAIR1 or TLBSTATUS poll");
}
