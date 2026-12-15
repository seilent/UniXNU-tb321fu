// SPDX-License-Identifier: GPL-2.0-or-later
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <fstream>
#include <sstream>
#include <string>
#include <vector>
#include "SmmuTakeover.h"

struct Readout {
  std::vector<uint32_t> r = std::vector<uint32_t> (0xd0000 / 4);
  unsigned long long dma = 0;
  unsigned bytes = 0, groups = 0, banks = 0, pages = 0, valid = 0, listed = 0, slot = 0, bank = 0, reuse = 0;
  std::string error;
};

static Readout readout (const char *path)
{
  Readout out;
  std::ifstream file (path);
  std::string line;
  while (std::getline (file, line)) {
    const char *text = line.c_str ();
    unsigned a = 0, b = 0, c = 0, d = 0, e = 0, index = 0;
    char error[64] = "";
    if (sscanf (text, "scr0=%x idr0=%x idr1=%x idr2=%x gfsr=%x", &a, &b, &c, &d, &e) == 5) {
      out.r[0] = a;
      out.r[0x20 / 4] = b;
      out.r[0x24 / 4] = c;
      out.r[0x28 / 4] = d;
      out.r[0x48 / 4] = e;
    } else if (sscanf (text, "groups=%u banks=%u pages=%u dma=%llx bytes=%x", &out.groups, &out.banks, &out.pages,
                       &out.dma, &out.bytes) == 5) {
    } else if (sscanf (text, "plan slot=%u bank=%u reuse=%u smr=%x s2cr=%x error=%63s", &out.slot, &out.bank, &out.reuse,
                       &a, &b, error) == 6) {
      out.error = error;
    } else if (sscanf (text, "valid=%u", &out.valid) == 1) {
    } else if (sscanf (text, "cb%u cbar=%x cba2r=%x sctlr=%x", &index, &a, &b, &c) == 4) {
      out.r.at ((0x1000 + 4 * index) / 4) = a;
      out.r.at ((0x1800 + 4 * index) / 4) = b;
      out.r.at ((out.pages + index) * 4096 / 4) = c;
    } else {
      std::istringstream words (line);
      std::string word;
      while (words >> word) {
        if (sscanf (word.c_str (), "%u:%x/%x", &index, &a, &b) == 3) {
          out.r.at ((0x800 + 4 * index) / 4) = a;
          out.r.at ((0xc00 + 4 * index) / 4) = b;
          ++out.listed;
        }
      }
    }
  }
  return out;
}

static UfsSmmuPlan plan (const Readout &state, uint16_t stream = 0x60, unsigned bytes = 0)
{
  return planUfsSmmu (stream, state.dma, bytes ? bytes : state.bytes,
                      [&] (unsigned at) { return state.r.at (at / 4); });
}

static Readout withStorage (const Readout &state)
{
  Readout written = state;
  const char *failure = configureUfsSmmu (plan (state), 0x60, [&] (unsigned at) { return written.r.at (at / 4); },
                                          [&] (unsigned at, uint32_t value) { written.r.at (at / 4) = value; });
  assert (!failure);
  return written;
}

static UfsSmmuPlan touchPlan (const Readout &state, uint16_t stream)
{
  return planTouchStream (stream, kTouchIova, kTouchBufferBytes, [&] (unsigned at) { return state.r.at (at / 4); });
}

static UfsSmmuPlan touchAttempt (const Readout &state, uint16_t stream, unsigned attempt)
{
  return planUfsSmmuBank (stream, kTouchIova, kTouchBufferBytes, [&] (unsigned at) { return state.r.at (at / 4); },
                          attempt);
}

static Readout withTouch (const Readout &state, uint16_t stream)
{
  Readout written = state;
  const char *failure = configureUfsSmmu (touchPlan (state, stream), stream,
                                          [&] (unsigned at) { return written.r.at (at / 4); },
                                          [&] (unsigned at, uint32_t value) { written.r.at (at / 4) = value; });
  assert (!failure);
  return written;
}

static const char *asidCheck (const Readout &state, const UfsSmmuPlan &p)
{
  return touchAsidCheck (p, [&] (unsigned at) { return state.r.at (at / 4); });
}

static Readout withAsid (const Readout &state, unsigned bank, bool translating, unsigned asid)
{
  Readout changed = state;
  const unsigned cb = (state.pages + bank) * 4096 / 4;
  changed.r.at (cb) = translating ? changed.r.at (cb) | 1 : changed.r.at (cb) & ~1U;
  changed.r.at (cb + 0x24 / 4) = asid << 16;
  return changed;
}

static Readout withGroup (const Readout &state, unsigned group, uint32_t smr, uint32_t s2cr)
{
  Readout changed = state;
  changed.r[(0x800 + 4 * group) / 4] = smr;
  changed.r[(0xc00 + 4 * group) / 4] = s2cr;
  return changed;
}

static bool plansAsPrinted (const Readout &state)
{
  UfsSmmuPlan p = plan (state);
  return !p.error && state.error == "none" && p.slot == state.slot && p.bank == state.bank && p.reuse == (state.reuse != 0);
}

int main (int argc, char **argv)
{
  assert (argc == 2);
  Readout state = readout (argv[1]);
  assert (state.r[0] == 0x002d0406 && state.groups == 107 && state.banks == 71 && state.pages == 128);
  assert ((state.r[0x20 / 4] & 255) == state.groups && (state.r[0x24 / 4] & 255) == state.banks);
  assert (state.valid == 2 && state.listed == 2 && state.bytes == 139264);
  assert (state.slot == 105 && state.bank == 69 && !state.reuse);
  assert (plansAsPrinted (state));
  Readout held = state;
  held.r[(0x800 + 4 * 104) / 4] = 0x80000050;
  held.r[(0xc00 + 4 * 104) / 4] = 69;
  UfsSmmuPlan moved = plan (held);
  assert (!plansAsPrinted (held) && !moved.error && moved.slot == 105 && moved.bank == 68);
  Readout translating = state;
  translating.r[(state.pages + 69) * 4096 / 4] |= 1;
  moved = plan (translating);
  assert (!plansAsPrinted (translating) && !moved.error && moved.slot == 105 && moved.bank == 68);
  const unsigned touchBytes = 128U << 10;
  const Readout storage = withStorage (state);
  assert (storage.r[(0x800 + 4 * 105) / 4] == 0x80000060 && storage.r[(0xc00 + 4 * 105) / 4] == 69);
  UfsSmmuPlan touch = plan (storage, 0xb6, touchBytes);
  assert (!touch.error && touch.slot == 104 && touch.bank == 68 && !touch.reuse);
  touch = plan (state, 0xb6, touchBytes);
  assert (!touch.error && touch.slot == 105 && touch.bank == 69);
  const std::string conflict = "conflicting UFS stream mapping";
  touch = plan (withGroup (storage, 20, 0x800000b6, 3), 0xb6, touchBytes);
  assert (touch.error && conflict == touch.error && touch.slot == 20);
  touch = plan (withGroup (storage, 20, 0x801f00a0, 3), 0xb6, touchBytes);
  assert (touch.error && conflict == touch.error && touch.slot == 20);
  puts ("PASS: SMMU plan from the stage 5a-smmu readout: group 105 and bank 69 with no reuse, as printed; with bank 69 "
        "held by another stream or translating the plan moves to bank 68; with 0x60's group 105 and bank 69 written, "
        "0xb6 plans group 104 and bank 68 with no reuse; the readout without them plans 0xb6 at 105 and 69, and a "
        "firmware match of 0xb6 or a mask 0x1f match from 0xa0 is a conflicting UFS stream mapping");
  const std::string used = "reserved context bank already used", asid = "touch asid in use";
  for (unsigned attempt = 0; attempt < 2; ++attempt) {
    const UfsSmmuPlan held = touchAttempt (storage, 0xb6, attempt);
    assert (held.error && used == held.error && held.bank == 70 - attempt);
  }
  touch = touchPlan (storage, 0xb6);
  assert (!touch.error && touch.slot == 104 && touch.bank == 68 && !touch.reuse);
  const Readout streamed = withTouch (storage, 0xb6);
  assert (streamed.r[(0x800 + 4 * 104) / 4] == 0x800000b6 && streamed.r[(0xc00 + 4 * 104) / 4] == 68);
  for (unsigned attempt = 0; attempt < 3; ++attempt) {
    const UfsSmmuPlan held = touchAttempt (streamed, 0xa3, attempt);
    assert (held.error && used == held.error && held.bank == 70 - attempt);
  }
  UfsSmmuPlan data = touchPlan (streamed, 0xa3);
  assert (!data.error && data.slot == 103 && data.bank == 67 && !data.reuse);
  data = touchPlan (storage, 0xa3);
  assert (!data.error && data.slot == 104 && data.bank == 68);
  data = touchPlan (withGroup (streamed, 20, 0x800000a3, 3), 0xa3);
  assert (data.error && conflict == data.error && data.slot == 20);
  Readout bypass = withGroup (streamed, 20, 0x800000a3, 67);
  bypass.r[(0x1000 + 4 * 67) / 4] = 0x10000;
  bypass.r[(0x1800 + 4 * 67) / 4] = 1;
  bypass.r[(bypass.pages + 67) * 4096 / 4] = 0;
  const UfsSmmuPlan reused = planUfsSmmu (0xa3, kTouchIova, kTouchBufferBytes,
                                          [&] (unsigned at) { return bypass.r.at (at / 4); });
  assert (!reused.error && reused.reuse && reused.slot == 20 && reused.bank == 67);
  data = touchPlan (bypass, 0xa3);
  assert (data.error && conflict == data.error && data.slot == 20 && data.bank == 70);
  touch = touchPlan (storage, 0xb6);
  assert (!asidCheck (storage, touch));
  for (unsigned bank : {63U, 70U}) {
    const char *refused = asidCheck (withAsid (storage, bank, true, 68), touch);
    assert (refused && asid == refused);
    assert (!asidCheck (withAsid (storage, bank, false, 68), touch));
    assert (!asidCheck (withAsid (storage, bank, true, 67), touch));
  }
  assert (!asidCheck (withAsid (storage, 62, true, 68), touch));
  data = touchPlan (streamed, 0xa3);
  assert (!asidCheck (withAsid (streamed, 68, true, 68), data));
  const char *refused = asidCheck (withAsid (streamed, 68, true, 67), data);
  assert (refused && asid == refused);
  puts ("PASS: touch streams from the stage 5a-smmu readout with 0x60 written: 0xb6 steps down from banks 70 and 69 on "
        "a reserved context bank already used and plans group 104 and bank 68; with 0xb6 then written, 0xa3's attempts "
        "0 to 2 step down the same way and attempt 3 plans group 103 and bank 67; with 0xb6's group not written 0xa3 "
        "plans 104 and 68, a firmware SMR matching 0xa3 is a conflicting UFS stream mapping, and a conflicting mapping "
        "the UFS planner steps past to reuse bank 67 ends the touch walk at bank 70 with that error");
  puts ("PASS: touch ASID check over banks 63 to 70: bank 63 or 70 translating with the planned bank's ASID refuses "
        "touch asid in use, with M clear or another ASID it passes, bank 62 is outside the walk, and 0xa3's bank 67 is "
        "refused by bank 68 translating with ASID 67 and passes it with ASID 68");
}
