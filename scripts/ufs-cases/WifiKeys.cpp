// SPDX-License-Identifier: GPL-2.0-or-later
#undef NDEBUG
#include <cassert>
#include <cstdio>
#include <cstring>
#include <vector>
#include "Keys.h"

typedef std::vector<uint8_t> Bytes;

static uint32_t turn (uint32_t value, unsigned by) { return value >> by | value << (32 - by); }

static void sha256 (const uint8_t *data, uint32_t bytes, uint8_t *out)
{
  static const uint32_t k[64] = {
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
    0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
    0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
    0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
    0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
    0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
    0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
    0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2};
  uint32_t h[8] = {0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19};
  Bytes text (data, data + bytes);
  text.push_back (0x80);
  while (text.size () % 64 != 56) text.push_back (0);
  const uint64_t bits = static_cast<uint64_t> (bytes) * 8;
  for (int shift = 56; shift >= 0; shift -= 8) text.push_back (static_cast<uint8_t> (bits >> shift));
  for (size_t at = 0; at < text.size (); at += 64) {
    uint32_t w[64], v[8];
    for (unsigned i = 0; i < 16; i++) {
      const uint8_t *p = &text[at + 4 * i];
      w[i] = static_cast<uint32_t> (p[0]) << 24 | static_cast<uint32_t> (p[1]) << 16 |
             static_cast<uint32_t> (p[2]) << 8 | p[3];
    }
    for (unsigned i = 16; i < 64; i++)
      w[i] = w[i - 16] + (turn (w[i - 15], 7) ^ turn (w[i - 15], 18) ^ w[i - 15] >> 3) + w[i - 7] +
             (turn (w[i - 2], 17) ^ turn (w[i - 2], 19) ^ w[i - 2] >> 10);
    std::memcpy (v, h, sizeof (v));
    for (unsigned i = 0; i < 64; i++) {
      const uint32_t one = v[7] + (turn (v[4], 6) ^ turn (v[4], 11) ^ turn (v[4], 25)) +
                           ((v[4] & v[5]) ^ (~v[4] & v[6])) + k[i] + w[i];
      const uint32_t two = (turn (v[0], 2) ^ turn (v[0], 13) ^ turn (v[0], 22)) +
                           ((v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]));
      for (unsigned j = 7; j; j--) v[j] = v[j - 1];
      v[4] += one;
      v[0] = one + two;
    }
    for (unsigned i = 0; i < 8; i++) h[i] += v[i];
  }
  for (unsigned i = 0; i < 32; i++) out[i] = static_cast<uint8_t> (h[i / 4] >> (24 - 8 * (i % 4)));
}

static void put (Bytes &block, size_t at, uint64_t value, unsigned bytes)
{
  for (unsigned i = 0; i < bytes; i++) block[at + i] = static_cast<uint8_t> (value >> 8 * i);
}

static void seal (Bytes &block)
{
  std::memset (&block[32], 0, 32);
  uint8_t made[32];
  sha256 (block.data (), 4096, made);
  std::memcpy (&block[32], made, 32);
}

static Bytes make (uint64_t generation, uint32_t count)
{
  Bytes block (4096);
  std::memcpy (block.data (), "MOSKEYS1", 8);
  put (block, 8, 1, 4);
  put (block, 12, count, 4);
  put (block, 16, generation, 8);
  put (block, 24, count * 72, 4);
  for (uint32_t i = 0; i < count && i < 16; i++) {
    block[64 + 72 * i] = static_cast<uint8_t> (1 + i % 32);
    block[65 + 72 * i] = 1;
    std::memset (&block[72 + 72 * i], 'a' + static_cast<int> (i), 1 + i % 32);
    std::memset (&block[104 + 72 * i], static_cast<int> (i) + 1, 32);
  }
  seal (block);
  return block;
}

static bool takes (Bytes block, uint64_t generation = 0, uint32_t count = 0)
{
  const Bytes before = block;
  wifi::KeyBlock out = {7, 7};
  const bool good = wifi::keyRead (block.data (), sha256, out);
  assert (block == before && out.generation == generation && out.count == count);
  return good;
}

int main ()
{
  uint64_t at = 0;
  assert (wifi::keyPlace (3613096, 67108864, at) && at == 70459816);
  assert (!wifi::keyPlace (3613096, 524287, at) && !wifi::keyPlace (0, 67108864, at));
  assert (!wifi::keyPlace (1ull << 32, 67108864, at) && !wifi::keyPlace (3613096, 1ull << 32, at));

  static const uint8_t key[32] = {0xf4, 0x2c, 0x6f, 0xc5, 0x2d, 0xf0, 0xeb, 0xef, 0x9e, 0xbb, 0x4b, 0x90, 0xb3, 0x8a,
                                  0x5f, 0x90, 0x2e, 0x83, 0xfe, 0x1b, 0x13, 0x5a, 0x70, 0xe2, 0x3a, 0xed, 0x76, 0x2e,
                                  0x97, 0x10, 0xa1, 0x2e};
  Bytes tool (4096);
  std::memcpy (tool.data (), "MOSKEYS1", 8);
  put (tool, 8, 1, 4);
  put (tool, 12, 1, 4);
  put (tool, 16, 1, 8);
  put (tool, 24, 72, 4);
  tool[64] = 4;
  tool[65] = 1;
  std::memcpy (&tool[72], "IEEE", 4);
  std::memcpy (&tool[104], key, 32);
  static const uint8_t digest[32] = {0xf4, 0x74, 0x3e, 0xaa, 0x3b, 0xb7, 0xf6, 0xb1, 0x5a, 0x06, 0x55, 0xca, 0xe1, 0x7d,
                                     0x85, 0x40, 0x54, 0x6b, 0xdf, 0xfa, 0xa1, 0xd7, 0xc0, 0x3a, 0xfc, 0x35, 0xc1, 0x5f,
                                     0x51, 0x7d, 0xc1, 0x98};
  std::memcpy (&tool[32], digest, 32);
  assert (takes (tool, 1, 1));

  for (uint32_t count = 1; count <= 16; count++) {
    const uint64_t generation = (count + 1ull) << 33;
    assert (takes (make (generation, count), generation, count));
  }
  assert (!takes (Bytes (4096)) && !takes (make (1, 0)) && !takes (make (1, 17)) && !takes (make (0, 1)));
  const Bytes good = make (5, 3);
  for (size_t byte = 0; byte < 4096; byte += byte < 300 ? 1 : 97) {
    Bytes bad = good;
    bad[byte] ^= 0x10;
    assert (!takes (bad));
  }
  const struct { size_t at; uint8_t value; } wrong[] = {{0, 'X'}, {8, 2},   {24, 73}, {28, 1},
                                                        {64, 0},  {64, 33}, {65, 2},  {64 + 144, 33}};
  for (const auto &one : wrong) {
    Bytes bad = good;
    bad[one.at] = one.value;
    seal (bad);
    assert (!takes (bad));
  }
  assert (wifi::keyNewer ({2, 1}, {3, 1}) == 1 && wifi::keyNewer ({3, 1}, {2, 1}) == 0);
  assert (wifi::keyNewer ({2, 1}, {2, 1}) == 0);
  assert (wifi::keyNewer ({0, 0}, {1, 2}) == 1 && wifi::keyNewer ({1, 2}, {0, 0}) == 0);
  assert (wifi::keyNewer ({0, 0}, {0, 0}) == 0);
  Bytes wiped = good;
  wifi::keyWipe (wiped.data (), wiped.size ());
  assert (wiped == Bytes (4096));
  std::puts ("PASS: wifi keys: the range at LBA 70459816, a block of the MicroOS tool taken, every changed byte and "
             "wrong field refused, the newer generation wins");
}
