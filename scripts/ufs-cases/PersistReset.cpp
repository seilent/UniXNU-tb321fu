// SPDX-License-Identifier: GPL-2.0-or-later
#undef NDEBUG
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <vector>
#include "PersistOverlay.h"

using persist::kBlock;
using persist::Open;

static constexpr uint64_t kPages = 32800;

struct Medium {
  std::vector<uint8_t> blocks;
  unsigned issued = 0, failAt = ~0U, torn = 0;
  std::vector<unsigned> synced;
  Medium () : blocks (persist::windowBlocks (kPages) * kBlock) {}
  bool read (uint64_t block, uint32_t count, void *to)
  {
    memcpy (to, &blocks[block * kBlock], size_t (count) * kBlock);
    return true;
  }
  bool write (uint64_t block, uint32_t count, const void *from)
  {
    const bool cut = issued++ == failAt;
    const size_t bytes = cut ? size_t (count) * kBlock * torn / 2 : size_t (count) * kBlock;
    memcpy (&blocks[block * kBlock], from, bytes);
    return !cut;
  }
  bool sync ()
  {
    synced.push_back (issued);
    return true;
  }
};

struct Store {
  std::vector<uint8_t> bits;
  persist::Overlay overlay;
  Store () : bits (persist::bitmapBlocks (kPages) * kBlock) {}
  Open open (Medium &medium, uint8_t seed, bool reset)
  {
    uint8_t digest[32];
    memset (digest, seed, sizeof (digest));
    return overlay.open (medium, kPages, digest, false, bits.data (), reset);
  }
};

static void fill (Medium &medium, Store &store, uint8_t with)
{
  const std::vector<uint8_t> page (3 * kBlock, with);
  for (const uint64_t at : {uint64_t (0), uint64_t (32767), kPages - 3})
    assert (store.overlay.writeRun (medium, at, 3, page.data ()));
}

static void holds (Medium &medium, const Store &store, uint8_t with)
{
  assert (store.overlay.present == 9);
  uint8_t page[kBlock];
  for (uint64_t at = 0; at < kPages; at++) {
    if (!store.overlay.has (at))
      continue;
    assert (medium.read (persist::pageBlock (kPages, at), 1, page));
    for (const uint8_t byte : page)
      assert (byte == with);
  }
}

static Medium made ()
{
  Medium medium;
  Store store;
  assert (store.open (medium, 1, false) == Open::Kept && store.overlay.header == 1);
  assert (store.open (medium, 1, true) == Open::Fresh);
  fill (medium, store, 0x5a);
  return medium;
}

static const Medium &kept ()
{
  static const Medium medium = made ();
  return medium;
}

static void twice ()
{
  Medium medium = kept ();
  for (unsigned start = 0; start < 3; start++) {
    Store store;
    assert (store.open (medium, 1, false) == Open::Resumed && store.overlay.generation == 1);
    holds (medium, store, 0x5a);
  }
}

static void another_seed ()
{
  Medium medium = kept ();
  const std::vector<uint8_t> before = medium.blocks;
  Store store;
  assert (store.open (medium, 2, false) == Open::Kept && store.overlay.header == 3 && !store.overlay.active);
  assert (medium.blocks == before);
  assert (Store ().open (medium, 1, false) == Open::Resumed);
}

static void cut_reset ()
{
  unsigned cuts = 0;
  for (unsigned torn = 0; torn <= 2; torn++)
    for (unsigned failAt = 0;; failAt++) {
      Medium medium = kept ();
      medium.issued = 0;
      medium.synced.clear ();
      medium.failAt = failAt;
      medium.torn = torn;
      const Open first = Store ().open (medium, 1, true);
      const bool all = medium.issued <= failAt;
      const std::vector<unsigned> order = medium.synced;
      assert (first == (all ? Open::Fresh : Open::Failed));
      Store store;
      const Open next = store.open (medium, 1, false);
      if (all) {
        assert ((order == std::vector<unsigned> {1, 2, 3}));
        assert (next == Open::Resumed && store.overlay.present == 0 && store.overlay.generation == 2);
        break;
      }
      cuts++;
      if (next == Open::Resumed && store.overlay.present != 0)
        holds (medium, store, 0x5a);
      else
        assert (next == Open::Kept || (next == Open::Resumed && store.overlay.generation == 2));
    }
  assert (cuts == 9);
}

int main ()
{
  twice ();
  another_seed ();
  cut_reset ();
  puts ("PASS: persist reset: three starts resume the same pages, another seed changes nothing, and a reset cut at "
        "each of its writes never mixes old pages with the seed's");
}
