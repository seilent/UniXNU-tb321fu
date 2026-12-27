// SPDX-License-Identifier: GPL-2.0-or-later
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <initializer_list>
#include "TouchProtocol.h"

struct Place
{
  uint32_t x, y, width, height;
};

static const Place kPlaces[] = {{0, 0, 1600, 2560}, {1, 781, 1598, 998}, {0, 680, 1600, 1200}, {1599, 2559, 1, 1},
                                {2, 1562, 1598, 998}, {0, 0, 1598, 998}};

static uint64_t word (const Place &place)
{
  return place.x | static_cast<uint64_t> (place.y) << 16 | static_cast<uint64_t> (place.width) << 32 |
         static_cast<uint64_t> (place.height) << 48;
}

static touch::Frame fingers (std::initializer_list<touch::Contact> contacts)
{
  touch::Frame frame = {};
  for (const touch::Contact &contact : contacts)
    frame.contacts[frame.count++] = contact;
  return frame;
}

static void axis (uint32_t start, uint32_t size, int32_t range)
{
  for (int32_t raw = 0; raw < range; raw++) {
    const int32_t at = raw - 10 * static_cast<int32_t> (start), ends = 10 * static_cast<int32_t> (size);
    const uint16_t value = touch::placeAxis (at, static_cast<int32_t> (size), range);
    const int32_t pixel = at < 0 ? 0 : at < ends ? at / 10 : static_cast<int32_t> (size) - 1;
    assert (value < range && static_cast<int32_t> (static_cast<uint64_t> (value) * size / range) == pixel);
    if (ends == range)
      assert (value == raw);
  }
}

static bool one (const touch::Frame &frame, unsigned id, uint16_t x, uint16_t y)
{
  return frame.count == 1 && frame.contacts[0].id == id && frame.contacts[0].x == x && frame.contacts[0].y == y;
}

int main ()
{
  touch::Placing none = {};
  assert (one (touch::framePlace (none, fingers ({{1, 4000, 10000}}), 0), 1, 4000, 10000));
  assert (one (touch::framePlace (none, fingers ({{1, 15999, 25599}}), word (kPlaces[0])), 1, 15999, 25599));

  for (const Place &place : kPlaces) {
    axis (place.x, place.width, touch::kMaxX + 1);
    axis (place.y, place.height, touch::kMaxY + 1);
  }

  const uint64_t box = word (kPlaces[1]);
  const struct { uint16_t x, y, wantedX, wantedY; bool inside; } taps[] = {
    {4000, 10000, 3995, 5618, true}, {10, 7810, 0, 0, true}, {15989, 17789, 15999, 25598, true},
    {9, 7810, 0, 0, false}, {10, 7809, 0, 0, false}, {15990, 10000, 0, 0, false}, {4000, 17790, 0, 0, false},
    {0, 0, 0, 0, false}, {15999, 25599, 0, 0, false}};
  for (const auto &tap : taps) {
    touch::Placing state = {box, 0, 0};
    const touch::Frame out = touch::framePlace (state, fingers ({{3, tap.x, tap.y}}), box);
    assert (tap.inside ? one (out, 3, tap.wantedX, tap.wantedY) : out.count == 0);
  }

  touch::Placing state = {box, 0, 0};
  touch::Slots slots = {};
  uint8_t report[touch::kReportBytes];
  const auto step = [&] (std::initializer_list<touch::Contact> contacts, uint64_t shown) {
    return touch::reportPack (slots, touch::framePlace (state, fingers (contacts), shown), report);
  };
  touch::Change change = step ({{1, 4000, 10000}}, box);
  assert (change.downs == 1 && change.ups == 0);
  change = step ({{1, 4000, 25000}}, box);
  assert (change.downs == 0 && change.ups == 0 && slots.x[1] == 3995 && slots.y[1] == 25598);
  change = step ({}, box);
  assert (change.ups == 1 && !slots.down);

  change = step ({{2, 4000, 100}}, box);
  assert (change.filled == 0);
  change = step ({{2, 4000, 10000}}, box);
  assert (change.filled == 0);
  change = step ({}, box);
  assert (change.ups == 0 && change.filled == 0);
  change = step ({{2, 4000, 10000}}, box);
  assert (change.downs == 1);
  step ({}, box);

  change = step ({{1, 4000, 10000}, {2, 4000, 100}}, box);
  assert (change.downs == 1 && slots.down == 1u << 1);
  change = step ({{1, 4000, 10000}}, box);
  assert (change.ups == 0 && slots.down == 1u << 1);

  change = step ({{1, 4100, 10100}}, word (kPlaces[0]));
  assert (change.ups == 1 && change.downs == 0 && slots.x[1] == 3995 && slots.y[1] == 5618 && !slots.down);
  change = step ({{1, 4200, 10200}, {4, 8000, 8000}}, word (kPlaces[0]));
  assert (change.downs == 1 && slots.down == 1u << 4);
  change = step ({{4, 8000, 8000}}, word (kPlaces[0]));
  assert (change.ups == 0);
  change = step ({{1, 4200, 10200}, {4, 8000, 8000}}, word (kPlaces[0]));
  assert (change.downs == 1 && slots.x[1] == 4200 && slots.y[1] == 10200);
  step ({}, word (kPlaces[0]));

  touch::Placing early = {};
  touch::framePlace (early, fingers ({{1, 100, 100}}), 0);
  assert (one (touch::framePlace (early, fingers ({{1, 100, 100}}), word (kPlaces[0])), 1, 100, 100));
  printf ("PASS: touch place: %zu places over every raw value; a finger from the border is dropped, one that slides "
          "out stays at the edge, and one that is down across a change lifts once\n",
          sizeof (kPlaces) / sizeof (kPlaces[0]));
}
