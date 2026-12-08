// SPDX-License-Identifier: GPL-2.0-or-later
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>
using IOReturn = uint32_t;
constexpr IOReturn kIOReturnIOError = 0xe00002ca, kIOReturnBusy = 0xe00002d5, kIOReturnTimeout = 0xe00002d6,
                   kIOReturnNotReady = 0xe00002d8;
constexpr unsigned kMillisecondScale = 1000;
#include "RootDiagnostics.h"
#include "TransferPoll.h"
#include "GccUfs.h"

static UfsRootDiagnostics gRootDiagnostic;
constexpr uintptr_t kHc = UFS_HC_BASE;
static uint32_t hc[UFS_HC_SIZE / 4];
static unsigned hcReads, writes;
static uint64_t now;
struct Host { uintptr_t hc; uint64_t phys; };
static Host gHost;

static uint32_t read32 (uintptr_t base, unsigned offset)
{
  assert (base == kHc);
  ++hcReads;
  return hc[offset / 4];
}

static void hostWrite (unsigned offset, uint32_t value)
{
  ++writes;
  hc[offset / 4] = value;
}
static IOReturn recordTransport (IOReturn result, uint32_t) { return result; }
static void clock_interval_to_deadline (uint32_t interval, unsigned scale, uint64_t *deadline)
{
  *deadline = now + uint64_t (interval) * scale;
}
static uint64_t mach_absolute_time () { return now; }
static void IODelay (uint32_t us) { now += us; }

#include "RootQueue.h"

constexpr uint32_t kGdscOn = 0x80000000U, kAxiOn = 0x00000001U, kAhbGated = 0x80000003U;

static void reset ()
{
  memset (hc, 0, sizeof (hc));
  hc[0x30 / 4] = 0xf;
  hc[0x34 / 4] = 1;
  hcReads = writes = 0;
  gHost = { kHc, 0x8cb5e9000ULL };
}

static bool bus (uint32_t gdsc, uint32_t axi, uint32_t ahb, const char *expected)
{
  const char *why = ufsBusRefusal (gdsc, axi, ahb);
  return expected ? why && !strcmp (why, expected) : !why;
}

static const char *refusal (const char *busRefusal)
{
  const char *why = nullptr;
  return hostTakeoverCheck (busRefusal, &why) ? nullptr : why;
}

int main ()
{
  assert (bus (kGdscOn, kAxiOn, kAhbGated, nullptr));
  assert (bus (0, kAxiOn, kAhbGated, "UFS power domain off"));
  assert (bus (kGdscOn, 0x80000001U, kAhbGated, "UFS bus clocks off"));
  assert (bus (kGdscOn, 0, kAhbGated, "UFS bus clocks off"));
  assert (bus (kGdscOn, kAxiOn, 0x80000002U, "UFS bus clocks off"));
  reset ();
  assert (!refusal (nullptr) && hcReads == 1 && writes == 0);
  for (uint32_t cap : {1U << 29, 1U << 24}) {
    reset ();
    hc[0] = cap;
    assert (!refusal (nullptr));
  }
  reset ();
  hc[0x300 / 4] = 2;
  assert (!refusal (nullptr));
  for (const char *off : {"UFS power domain off", "UFS bus clocks off", "UFS clock page unmapped"}) {
    reset ();
    const char *why = refusal (off);
    assert (why && !strcmp (why, off) && hcReads == 0 && writes == 0);
  }
  reset ();
  hc[0x300 / 4] = 1;
  const char *why = refusal (nullptr);
  assert (why && !strcmp (why, "host in MCQ mode") && hcReads == 1 && writes == 0);
  reset ();
  assert (!refusal (nullptr) && hostStopQueue (&why) && writes == 2);
  assert (hostStartQueue (&why));
  assert (hc[0x50 / 4] == uint32_t (gHost.phys) && hc[0x54 / 4] == uint32_t (gHost.phys >> 32));
  puts ("PASS: takeover check: the power domain and bus clock test of probe 2, a clock refusal before any host read, "
        "MCQ mode refused, LSDBS and 64AS never refused");
}
