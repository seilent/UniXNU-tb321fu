// SPDX-License-Identifier: GPL-2.0-or-later
#include <cassert>
#include <cstddef>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>
using IOReturn = uint32_t;
constexpr IOReturn kIOReturnSuccess = 0, kIOReturnError = 0xe00002bc, kIOReturnBadArgument = 0xe00002c2,
                   kIOReturnIOError = 0xe00002ca, kIOReturnBusy = 0xe00002d5, kIOReturnTimeout = 0xe00002d6,
                   kIOReturnNotReady = 0xe00002d8;
constexpr unsigned kMicrosecondScale = 1;
#include "RootDiagnostics.h"
#include "TransferPoll.h"
#include "RootTransportLayout.h"

static UfsRootDiagnostics gRootDiagnostic;
struct Host { uint8_t *virt; uint64_t phys; bool ready, poisoned; uintptr_t hc; void *lock; };
static Host gHost;
alignas (4096) static uint8_t memory[kDmaBytes];
static uint8_t block[4096];
static uint64_t now, delayed, ringing;
static unsigned writes, takes, releases;
static bool held, armed;

static uint32_t read32 (uintptr_t, unsigned offset) { return offset == 0x58 && now < ringing; }

static void hostWrite (unsigned offset, uint32_t)
{
  ++writes;
  if (offset == 0x58) {
    memory[8] = 0;
    uint8_t *rsp = memory + kUcdOffset + kRspOffset;
    memset (rsp, 0, 64);
    rsp[0] = 0x21;
    rsp[2] = memory[kUcdOffset + 2];
  }
}

static void cacheCivac (const void *, size_t) {}
static void cacheInvalidate (const void *, size_t) {}
static void clock_interval_to_deadline (uint32_t interval, unsigned scale, uint64_t *deadline)
{
  *deadline = now + uint64_t (interval) * scale;
}
static uint64_t mach_absolute_time () { return now; }
static void IODelay (uint32_t us)
{
  delayed += us;
  now += us;
}
static IOReturn recordTransport (IOReturn result, uint32_t ocs)
{
  gRootDiagnostic.result = result;
  gRootDiagnostic.ocs = ocs;
  return result;
}

static void IOLockLock (void *)
{
  assert (!held);
  held = true;
  ++takes;
  if (armed) {
    armed = false;
    gHost.poisoned = true;
    gHost.ready = false;
  }
}

[[maybe_unused]] static bool IOLockTryLock (void *)
{
  if (held) return false;
  held = true;
  ++takes;
  return true;
}

static void IOLockUnlock (void *)
{
  assert (held);
  held = false;
  ++releases;
}

#include "RootCommands.h"

constexpr uint64_t kLogFirst = 1000, kLogBlocks = 64, kSentinel = 0x1234;

static void reset ()
{
  memset (memory, 0x5a, sizeof (memory));
  memset (block, 0xa5, sizeof (block));
  gHost = {memory, 0x80000000ULL, true, false, 0x1000, &gHost};
  gRootDiagnostic = UfsRootDiagnostics {};
  gRootDiagnostic.lba = kSentinel;
  gStoreOpen = gLogOpen = false;
  gStoreFirst = gStoreBlocks = gLogFirst = gLogBlocks = 0;
  gHostPanic = false;
  held = armed = false;
  writes = takes = releases = 0;
  delayed = now = ringing = 0;
}

static bool untouched ()
{
  for (size_t at = 0; at < sizeof (memory); at++) {
    if (memory[at] != 0x5a) return false;
  }
  return gRootDiagnostic.lba == kSentinel;
}

static void openLog ()
{
  assert (hostLogOpen (kLogFirst, kLogBlocks) && !held && takes == 1 && releases == 1);
}

static void panicked (IOReturn (*command) (), uint64_t rings)
{
  reset ();
  openLog ();
  writes = 0;
  held = true;
  gHostPanic = true;
  ringing = rings;
  if (rings > 10100000) {
    assert (command () == kIOReturnBusy && writes == 0 && untouched () && delayed == 10100000);
  } else {
    assert (command () == kIOReturnSuccess && writes > 0 && delayed >= rings && delayed < rings + 1100);
  }
  assert (held && takes == 1 && releases == 1);
}

static IOReturn writeCommand () { return hostWrite4k (0, kLogFirst, 1, block); }
static IOReturn readCommand () { return hostRead4k (0, kLogFirst, 1, block); }
static IOReturn syncCommand () { return hostSyncCache (); }

static void taken (IOReturn (*command) ())
{
  const unsigned t = takes, r = releases, w = writes;
  assert (command () == kIOReturnSuccess && !held && takes == t + 1 && releases == r + 1 && writes > w);
}

static void poisoned (IOReturn (*command) ())
{
  gHost.ready = true;
  gHost.poisoned = false;
  memset (memory, 0x5a, sizeof (memory));
  gRootDiagnostic.lba = kSentinel;
  writes = 0;
  armed = true;
  assert (command () == kIOReturnNotReady && !armed && !held && writes == 0 && untouched ());
}

int main ()
{
  (void) hostNop;
  (void) hostQueryRead;
  for (IOReturn (*command) () : {writeCommand, syncCommand, readCommand}) {
    for (uint64_t rings : {uint64_t (0), uint64_t (500), uint64_t (500000), uint64_t (10099000), UINT64_MAX}) {
      panicked (command, rings);
    }
  }

  reset ();
  openLog ();
  const unsigned t = takes;
  assert (!hostLogOpen (kLogFirst + kLogBlocks, kLogBlocks) && !held && takes == t + 1 && releases == takes);
  assert (!hostStoreOpen (kLogFirst + 10, 10) && !held && takes == t + 2 && releases == takes);
  assert (hostStoreOpen (kLogFirst + kLogBlocks, kLogBlocks) && !held && takes == t + 3 && releases == takes);
  taken (writeCommand);
  taken (readCommand);
  taken (syncCommand);
  assert (delayed == 0);

  reset ();
  openLog ();
  poisoned (writeCommand);
  poisoned (readCommand);
  poisoned (syncCommand);
  puts ("PASS: host lock: after a panic each command waits up to 10.1 s for the command in flight, runs with the lock "
        "held and leaves it alone, and refuses busy before any host write when the host does not finish; every other "
        "command and window open takes the lock once and leaves it free, refused opens included; a host poisoned while "
        "a command waits for the lock refuses that command not ready with no host write and the data area untouched");
}
