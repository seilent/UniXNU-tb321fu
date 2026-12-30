// SPDX-License-Identifier: GPL-2.0-or-later
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <cstring>
#include "PcieWords.h"

using wifi::RailReads;

static wifi::Rails good ()
{
  wifi::Rails rails = {};
  rails.done = wifi::kAllRails;
  rails.proven = 9;
  for (unsigned index = 0; index < wifi::kRails; index++) {
    rails.read[index] = {wifi::kRail[index].millivolts, 1, wifi::kHighMode};
  }
  return rails;
}

static void railCases ()
{
  wifi::RailVote votes[wifi::kRailVotes] = {};
  unsigned count = 9;
  wifi::Rails rails = good ();
  assert (!strcmp (wifi::railPlan (rails, RailReads::kOpen, wifi::kAllRails, votes, count), "rail reads undecided"));
  assert (!wifi::railPlan (rails, RailReads::kWholeRail, 0, votes, count) && !count);
  assert (!wifi::railPlan (rails, RailReads::kOwnVote, 0, votes, count) && !count);
  rails.read[3] = {1352, 1, 4};
  assert (wifi::railPlan (rails, RailReads::kWholeRail, 0, votes, count) && !count);
  assert (wifi::railPlan (rails, RailReads::kWholeRail, 1u << 2, votes, count) && !count);
  assert (!wifi::railPlan (rails, RailReads::kWholeRail, 1u << 3, votes, count) && count == 1);
  assert (!strcmp (votes[0].name, "smpc1") && votes[0].word == 2 && votes[0].read == 4 && votes[0].value == 7);
  rails.read[3] = {0, 0, 0};
  assert (!wifi::railPlan (rails, RailReads::kOwnVote, 0, votes, count) && count == 3);
  assert (votes[0].word == 2 && votes[1].word == 0 && votes[1].value == 1256 && votes[2].word == 1);
  rails.read[9] = {0, 0, 0};
  assert (!wifi::railPlan (rails, RailReads::kOwnVote, 0, votes, count) && count == 4);
  assert (!strcmp (votes[3].name, "clka1") && votes[3].word == 1 && votes[3].value == 1);
  for (unsigned index = 0; index < count; index++) {
    assert (wifi::railVoteRight (votes[index]));
  }
  rails = good ();
  for (wifi::Reading &read : rails.read) {
    read = {};
  }
  assert (!wifi::railPlan (rails, RailReads::kOwnVote, 0, votes, count) && count == 28);
  rails.read[7] = {880, 1, 7};
  rails.read[8] = {1200, 1, 7};
  rails.proven = 2;
  assert (!wifi::railPlan (rails, wifi::kRailReads, wifi::kLowRails, votes, count) && count == 22);
  static const struct {
    const char *name;
    uint32_t millivolts;
  } kSent[] = {{"smpi4", 852}, {"smpc2", 852}, {"smpc3", 976}, {"smpc1", 1256}, {"smpc6", 1856}, {"ldob15", 1800},
               {"ldoc3", 1200}};
  for (unsigned rail = 0; rail < 7; rail++) {
    const wifi::RailVote mode = votes[rail], volts = votes[7 + 2 * rail], on = votes[8 + 2 * rail];
    assert (!strcmp (mode.name, kSent[rail].name) && mode.word == 2 && mode.value == 7 && !mode.read);
    assert (!strcmp (volts.name, kSent[rail].name) && volts.word == 0 && volts.value == kSent[rail].millivolts);
    assert (!strcmp (on.name, kSent[rail].name) && on.word == 1 && on.value == 1 && !on.read);
  }
  assert (!strcmp (votes[21].name, "clka1") && votes[21].word == 1 && votes[21].value == 1);
  rails.proven = 0;
  assert (wifi::railPlan (rails, RailReads::kOwnVote, 0, votes, count) && !count);
  rails = good ();
  rails.done &= ~1u;
  assert (wifi::railPlan (rails, RailReads::kWholeRail, wifi::kAllRails, votes, count) && !count);
  assert (!wifi::railVoteRight ({"x", 1, 1, 0}) && !wifi::railVoteRight ({"x", 0, 900, 852}));
  assert (!wifi::railVoteRight ({"x", 2, 7, 6}) && !wifi::railVoteRight ({"x", 2, 3, 6}));
  assert (!wifi::railVoteRight ({"x", 0, 852, 852}) && !wifi::railVoteRight ({"x", 0, 0, 0x2000}));
  assert (!wifi::railVoteRight ({"x", 3, 0, 1}) && !wifi::railVoteRight ({"x", 1, 0, 2}));
}

static void tableCases ()
{
  unsigned words = 0;
  for (const wifi::PhyTable &table : wifi::kPhyTables) {
    words += table.count;
    for (unsigned at = 0; at < table.count; at++) {
      assert (!(table.words[at].offset & 3) && table.words[at].offset < 0x200);
      assert (table.base + table.words[at].offset < wifi::kPhyBytes);
      for (unsigned other = 0; other < at; other++) {
        assert (table.words[other].offset != table.words[at].offset);
      }
    }
  }
  assert (words == 38 + 2 * (5 + 25) + 5 + 6);
  for (const wifi::Field &field : wifi::kParfWords) {
    assert (!(field.offset & 3) && field.offset < wifi::kParfBytes && !(field.value & ~field.mask));
  }
  for (const wifi::Field &field : wifi::kClockVotes) {
    assert (!(field.value & ~field.mask));
    assert (field.offset != wifi::kPipeVote.offset || !(field.mask & wifi::kPipeVote.mask));
  }
}

static void fieldCases ()
{
  assert (wifi::changed (0xffff0000, {0, 0xff, 0x12}) == 0xffff0012);
  assert (wifi::changed (0xffffffff, {0, 0xff, 0}) == 0xffffff00 && wifi::changed (7, {0, wifi::kWhole, 1}) == 1);
  assert (wifi::changed (0x30f, wifi::cleared (wifi::kTraining)) == 0x20f);
  assert (wifi::holds (0x14, {0, 0xf, 4}) && !wifi::holds (0x14, {0, wifi::kWhole, 4}));
  assert (wifi::holds (0, {0, wifi::kWhole, 0}) && !wifi::holds (8, {0, wifi::kWhole, 0}));
  assert (!wifi::holds (wifi::kWhole, {0, wifi::kWhole, 4}));
  assert (!wifi::holds (1, {0, 1, 0}) && wifi::holds (2, {0, 1, 0}));
  assert (wifi::pllOn (1u << 31) && !wifi::pllOn (1u << 30) && !wifi::pllOn (wifi::kWhole));
}

static void linkCases ()
{
  assert (wifi::linkUp (0x20220000) && !wifi::linkUp (0x00220000) && !wifi::linkUp (wifi::kWhole));
  assert (wifi::linkGeneration (0x20220000) == 2 && wifi::linkLanes (0x20220000) == 2);
  assert (wifi::linkGeneration (0x20110000) == 1 && wifi::linkLanes (0x20110000) == 1);
  assert (wifi::memoryWindow (0x60400000, 0x200000) == 0x60506040);
  wifi::Field port[12];
  wifi::portWords (0x70, port);
  assert (port[0].offset == 0x8bc && port[0].value == 1 && port[11].offset == 0x8bc && !port[11].value);
  assert (port[1].offset == 0xa0 && port[2].offset == 0x7c);
  for (const wifi::Field &field : port) {
    assert (field.offset != wifi::kCommand || field.value == wifi::kMemoryOn);
  }
  wifi::Field atu[wifi::kAtuWords];
  wifi::atuWords (1, wifi::kAtuMemory, 0x60400000, 0x200000, 0x60400000, atu);
  assert (atu[0].offset == 0x208 && atu[2].offset == 0x210 && atu[2].value == 0x605fffff);
  assert (atu[7].offset == 0x204 && atu[7].value == 0x88000000);
  wifi::atuWords (0, wifi::kAtuConfig, 0x60100000, 0x100000, wifi::kChipBus, atu);
  assert (atu[4].value == 0x01000000 && atu[6].offset == 0 && atu[6].value == 4 && atu[2].value == 0x601fffff);
}

static void chipCases ()
{
  uint32_t space[64] = {};
  const auto read = [&] (uint32_t offset) { return space[offset / 4]; };
  assert (!wifi::capability (read, 0x10));
  space[1] = 1u << 20;
  space[0x34 / 4] = 0x40;
  space[0x40 / 4] = 0x5001;
  space[0x50 / 4] = 0x7005;
  space[0x70 / 4] = 0x0010;
  assert (wifi::capability (read, 0x10) == 0x70 && wifi::capability (read, 1) == 0x40 && !wifi::capability (read, 9));
  space[0x70 / 4] = 0x4011;
  assert (!wifi::capability (read, 0x10));
  space[0x50 / 4] = wifi::kWhole;
  assert (!wifi::capability (read, 0x10));
  assert (wifi::chipAnswers (wifi::kChipId) && !wifi::chipAnswers (0) && !wifi::chipAnswers (wifi::kWhole));
  assert (!wifi::chipAnswers (0xffff0001));
  assert (wifi::barSize (0xffe00004) == 0x200000 && !wifi::barSize (wifi::kWhole) && !wifi::barSize (0xffffff01));
  assert (!wifi::barSize (0));
  assert (wifi::chipSelect (0x1b00000) == 0x40000036 && wifi::chipOffset (0x1b00000) == 0x80000);
  assert (wifi::chipSelect (0x1b80004) == 0x40000037 && wifi::chipOffset (0x1b80004) == 0x80004);
  const wifi::Chip chip = {0x110717cb, 1, 0x110717cb, 0x200000, 0x40170200};
  assert (wifi::chipRight (chip));
  wifi::Chip other = chip;
  other.version = wifi::kWhole;
  assert (!wifi::chipRight (other));
  other = chip;
  other.version = 0x40170100;
  assert (!wifi::chipRight (other));
  other = chip;
  other.bytes = 0x100000;
  assert (!wifi::chipRight (other));
  other = chip;
  other.subsystem = 0;
  assert (!wifi::chipRight (other));
}

static void rateCases ()
{
  assert (wifi::linkKbps (2, 2) == 1000000 && wifi::linkKbps (2, 1) == 500000 && wifi::linkKbps (1, 1) == 250000);
  assert (!wifi::linkKbps (3, 2) && !wifi::linkKbps (0, 2) && !wifi::linkKbps (2, 0) && !wifi::linkKbps (2, 4));
  assert (wifi::busVote (400000, 16, 1000000, 16) == 2500 && wifi::busVote (400000, 8, 1000000, 16) == 1250);
  assert (wifi::busVote (2000000, 16, 1, 16) == 1 && wifi::busVote (1, 16, 1000000, 16) == 0x3fff);
  assert (wifi::busVote (0, 16, 1000000, 16) == 0x3fff);
}

int main ()
{
  railCases ();
  tableCases ();
  fieldCases ();
  linkCases ();
  chipCases ();
  rateCases ();
  puts ("PASS: pcie words: no rail vote while the reads are undecided, a named low rail alone raised, every mode "
        "first and then voltage and enable rail by rail as Linux sends them, no vote for less or off, 109 PHY words "
        "inside their block, the link, window and chip words, the link's rate and its bus vote");
}
