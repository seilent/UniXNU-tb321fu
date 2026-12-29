// SPDX-License-Identifier: GPL-2.0-or-later
#include <cassert>
#include <cstdint>
#include <cstdio>
#include <cstring>
#include <fstream>
#include <iterator>
#include <string>
#include "TourScript.h"

static tour::Script script;

static const char *parse (const std::string &text)
{
  return tour::scriptParse (text.data (), static_cast<uint32_t> (text.size ()), script);
}

static bool refused (const std::string &text, unsigned line)
{
  const char *fault = parse (text);
  return fault && script.line == line;
}

int main (int argc, char **argv)
{
  assert (argc >= 2);
  for (int other = 2; other < argc; other++) {
    std::ifstream more (argv[other], std::ios::binary);
    const std::string lines ((std::istreambuf_iterator<char> (more)), std::istreambuf_iterator<char> ());
    assert (!lines.empty () && !tour::scriptParse (lines.data (), static_cast<uint32_t> (lines.size ()), script,
                                                   strstr (argv[other], "/wide.txt") != nullptr));
    assert (script.steps[0].at == (strstr (argv[other], "/kept.txt") ? 33000 : 400000));
  }
  std::ifstream file (argv[1], std::ios::binary);
  const std::string text ((std::istreambuf_iterator<char> (file)), std::istreambuf_iterator<char> ());
  assert (!text.empty () && !parse (text));
  const unsigned steps = script.count;
  assert (steps == 30 && script.steps[0].at == 312000 && script.steps[steps - 1].kind == tour::kPicture);
  assert (!parse ("5 mark a-1 1000") && script.count == 1 && script.steps[0].length == 1000);
  assert (!parse ("5  tap 15999 25599\t100 \n\n6000 picture x\n") && script.count == 2);
  assert (!strcmp (script.steps[1].name, "x"));
  for (const char *bad : {"", "\n", "x", "5", "5 ", "5 tap", "5 tap 1 2", "5 tap 1 2 19", "5 tap 1 2 2001",
                          "5 tap 16000 2 100", "5 tap 1 25600 100", "5 tap 1 2 100 3", "5 tap -1 2 100",
                          "900001 picture a", "5 picture", "5 picture A", "5 picture a b", "5 picture a_b",
                          "5 picture abcdefghijklmnopqrstuvwx", "5 mark a", "5 mark a 999", "5 mark a 60001",
                          "5 drag 1 2 3 4 1000", "5 drag 1 2 3 4 99 1000", "5 drag 1 2 3 4 1000 1500",
                          "5 drag 1 2 3 4 1000 500", "5 drag 1 2 3 4 1000 1000 101",
                          "5 drag 1 2 3 4 1000 1000 8 9", "5 drag 1 2 3 4 1000 1000 x", "5 swipe 1 2", "05x picture a", "9999999999 picture a"})
    assert (parse (bad));
  const std::string across = "5 tap 25599 15999 100", down = "5 tap 15999 25599 100";
  assert (parse (across) && !tour::scriptParse (across.data (), static_cast<uint32_t> (across.size ()), script, true));
  assert (!parse (down) && tour::scriptParse (down.data (), static_cast<uint32_t> (down.size ()), script, true));
  assert (refused ("5 picture a\n4 picture b\n", 2));
  assert (refused ("5 mark a 1000\n1004 mark b 1000\n", 2) && !parse ("5 mark a 1000\n1005 mark b 1000\n"));
  assert (refused ("5 mark a 1000\n1004 picture b\n", 2) && !parse ("5 mark a 1000\n1005 picture b\n"));
  assert (refused ("5 picture a\n5004 mark b 1000\n", 2) && !parse ("5 picture a\n5005 mark b 1000\n"));
  assert (refused ("5 tap 1 2 100\n104 tap 1 2 100\n", 2) && !parse ("5 tap 1 2 100\n105 tap 1 2 100\n"));
  assert (refused ("5 mark a 1000\n2000 mark a 1000\n", 2) && !parse ("5 mark a 1000\n5 tap 1 2 100\n"));
  std::string many;
  for (unsigned at = 0; at < 33; ++at) many += std::to_string (at) + " picture p" + std::to_string (at) + "\n";
  assert (refused (many, 33));

  uint16_t x = 0, y = 0;
  assert (!parse ("1000 tap 30 40 100\n"));
  const tour::Step tap = script.steps[0];
  assert (!tour::touchPlace (tap, 999, x, y) && !tour::touchPlace (tap, 1100, x, y));
  assert (tour::touchPlace (tap, 1000, x, y) && x == 30 && y == 40 && tour::touchPlace (tap, 1099, x, y) && x == 30);
  assert (!parse ("1000 drag 3130 18090 3130 10090 1000 10000\n"));
  const tour::Step drag = script.steps[0];
  assert (tour::touchPlace (drag, 1000, x, y) && x == 3130 && y == 18090);
  assert (tour::touchPlace (drag, 1500, x, y) && y == 14090 && tour::touchPlace (drag, 2000, x, y) && y == 10090);
  assert (tour::touchPlace (drag, 2500, x, y) && y == 14090 && tour::touchPlace (drag, 3000, x, y) && y == 18090);
  assert (tour::touchPlace (drag, 10999, x, y) && y == 18082 && !tour::touchPlace (drag, 11000, x, y));
  assert (!parse ("1000 drag 3130 18090 3130 10090 1000 11000\n"));
  assert (tour::touchPlace (script.steps[0], 11999, x, y) && y == 10098);
  assert (tour::touchEvery (script.steps[0]) == 8 && tour::touchEvery (tap) == 8);
  assert (!parse ("1000 drag 3130 18090 3130 10090 1000 11000 14 \n") && tour::touchEvery (script.steps[0]) == 14);
  assert (tour::touchPlace (script.steps[0], 11999, x, y) && y == 10098);
  assert (!parse ("1000 drag 3130 18090 3130 10090 1000 11000 0\n") && tour::touchEvery (script.steps[0]) == 8);
  assert (!parse ("0 drag 15999 0 0 25599 60000 60000\n") && tour::touchPlace (script.steps[0], 59999, x, y));
  assert (x == 1 && y == 25598);
  printf ("PASS: tour script: %u steps of tour.txt parse; another form, order or overlap is refused with its line; "
          "a wide script takes the places of a turned panel; a tap holds its place, a drag goes there and back without a lift "
          "and with an odd number of passes lifts at the far end\n", steps);
}
