// SPDX-License-Identifier: GPL-2.0-or-later
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include <vector>
#include "PersistCount.h"
#pragma clang diagnostic push
#pragma clang diagnostic ignored "-Wunused-function"
#include "DirectDisk.h"
#pragma clang diagnostic pop

static volatile uint64_t wr, pres;

enum Kind { kCounted, kPin, kSkip };

struct Medium {
  std::vector<uint8_t> blocks;
  unsigned issued = 0, failAt = ~0U;
  explicit Medium (uint64_t count) : blocks (count * persist::kBlock) {}
  bool read (uint64_t block, uint32_t count, void *to)
  {
    memcpy (to, &blocks[block * persist::kBlock], size_t (count) * persist::kBlock);
    return true;
  }
  bool write (uint64_t block, uint32_t count, const void *from)
  {
    if (issued++ == failAt) return false;
    memcpy (&blocks[block * persist::kBlock], from, size_t (count) * persist::kBlock);
    return true;
  }
  bool sync () { return true; }
};

struct Buffer {
  const uint8_t *data;
  uint64_t read (uint64_t at, void *to, uint64_t bytes)
  {
    memcpy (to, data + at, bytes);
    return bytes;
  }
  uint64_t copy (uint64_t, const void *, uint64_t bytes) { return bytes; }
};

struct Disk {
  Medium medium;
  std::vector<uint8_t> bits;
  RamSparseDisk seed = {};
  persist::Overlay ov;
  explicit Disk (uint64_t pages)
    : medium (persist::windowBlocks (pages)), bits (persist::bitmapBlocks (pages) * persist::kBlock)
  {
    const uint8_t digest[32] = {};
    seed.bytes = pages * persist::kBlock;
    const persist::Open opened = ov.open (medium, pages, digest, false, bits.data (), true);
    assert (opened == persist::Open::Fresh);
    wr = 0;
    pres = 0;
  }
};

static bool rowHolds ()
{
  const uint64_t present = __atomic_load_n (&pres, __ATOMIC_ACQUIRE);
  return present <= __atomic_load_n (&wr, __ATOMIC_RELAXED);
}

struct Commit;
static uint64_t request (Disk &disk, Commit &commit, uint64_t offset, uint64_t bytes, bool *storeError);

struct Commit {
  Disk &disk;
  Kind kind;
  Commit *inner = nullptr;
  uint64_t innerAt = 0;
  unsigned commits = 0;
  bool held = true, afterInner = true;
  Commit (Disk &on, Kind as) : disk (on), kind (as) {}
  bool operator() (uint64_t index, uint32_t count)
  {
    bool ok = false;
    if (kind == kCounted) {
      ok = persist::commitCounted (disk.ov, disk.medium, index, count, &wr, &pres);
    } else if (kind == kPin) {
      ok = disk.ov.commitRun (disk.medium, index, count);
    } else {
      ok = disk.ov.commitRun (disk.medium, index, count);
      if (ok) __atomic_fetch_add (&wr, count, __ATOMIC_RELAXED);
      __atomic_store_n (&pres, disk.ov.present, __ATOMIC_RELEASE);
    }
    commits++;
    held = held && rowHolds ();
    if (inner) {
      Commit *other = inner;
      bool innerError = false;
      inner = nullptr;
      request (disk, *other, innerAt, persist::kBlock, &innerError);
      assert (!innerError);
      afterInner = rowHolds ();
      held = held && afterInner;
    }
    return ok;
  }
};

static uint64_t request (Disk &disk, Commit &commit, uint64_t offset, uint64_t bytes, bool *storeError)
{
  std::vector<uint8_t> data (bytes, 0x5a), stage (persist::kBlock);
  Buffer buffer = {data.data ()};
  const uint64_t done = directDiskIO (disk.seed, disk.ov, disk.medium, stage.data (), 1, true, offset, bytes, buffer,
                                      storeError, commit);
  if (commit.kind == kPin && done) {
    __atomic_fetch_add (&wr, (done + 4095) / 4096, __ATOMIC_RELAXED);
    pres = disk.ov.present;
  }
  return done;
}

static bool interleaved (Kind kind)
{
  Disk disk (16);
  Commit a (disk, kind), b (disk, kind);
  a.inner = &b;
  a.innerAt = 8 * persist::kBlock;
  bool storeError = false;
  const uint64_t done = request (disk, a, 0, 2 * persist::kBlock, &storeError);
  assert (done == 2 * persist::kBlock && !storeError && a.commits == 2 && b.commits == 1);
  assert (disk.ov.present == 3 && wr == 3 && pres == 3);
  return a.held && b.held && a.afterInner;
}

int main ()
{
  assert (interleaved (kCounted));
  assert (!interleaved (kPin));
  {
    Disk disk (16);
    Commit commit (disk, kCounted);
    bool storeError = false;
    assert (request (disk, commit, 0, persist::kBlock, &storeError) == persist::kBlock && !storeError);
    assert (request (disk, commit, 0, persist::kBlock, &storeError) == persist::kBlock && !storeError);
    assert (disk.ov.present == 1 && wr == 2 && pres == 1 && commit.held);
  }
  {
    Disk disk (16);
    Commit commit (disk, kCounted);
    bool storeError = false;
    assert (request (disk, commit, persist::kBlock / 2, persist::kBlock, &storeError) == persist::kBlock);
    assert (!storeError && commit.commits == 2 && wr == 2 && pres == 2 && commit.held);
  }
  for (Kind kind : {kCounted, kSkip}) {
    Disk disk (16);
    Commit commit (disk, kind);
    bool storeError = false;
    disk.medium.failAt = disk.medium.issued + 1;
    assert (request (disk, commit, 0, persist::kBlock, &storeError) == 0 && storeError);
    assert (commit.commits == 1 && disk.ov.present == 1 && pres == 1);
    assert (kind == kCounted ? wr == 1 && rowHolds () : wr == 0 && !rowHolds ());
  }
  puts ("PASS: persistent store counts: each commit adds its pages to the writes before it publishes present, so "
        "present stays at most the writes over two interleaved requests, a rewrite, a partial page across a page edge "
        "and a failed bitmap write; the pin's end of request publication gives present above the writes");
}
