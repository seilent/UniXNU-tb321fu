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

static UfsSmmuPlan plan (const Readout &state)
{
  return planUfsSmmu (0x60, state.dma, state.bytes, [&] (unsigned at) { return state.r.at (at / 4); });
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
  puts ("PASS: SMMU plan from the stage 5a-smmu readout: group 105 and bank 69 with no reuse, as printed; with bank 69 "
        "held by another stream or translating the plan moves to bank 68");
}
