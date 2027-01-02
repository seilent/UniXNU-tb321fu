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
                                                   strstr (argv[other], "/wide.txt") ||
                                                   strstr (argv[other], "/safari.txt")));
    assert (script.steps[0].at == (strstr (argv[other], "/kept.txt") ? 33000 :
                                   strstr (argv[other], "/wide.txt") ? 65000 :
                                   strstr (argv[other], "/load.txt") ? 290000 : 400000));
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
                          "2400001 picture a", "5 picture", "5 picture A", "5 picture a b", "5 picture a_b",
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
  assert (!parse ("5 tap in 1920 300 100\n6000 drag in 11800 300 13800 -1700 1000 1000\n") && script.steps[0].inside);
  assert (script.steps[1].inside && script.steps[1].toX == 13800 && script.steps[1].toY == -1700);
  for (const char *bad : {"5 tap in", "5 tap in 1 2", "5 tap in 1 - 100", "5 tap in 25600 1 100", "5 tap in 1 --2 100",
                          "5 tap inn 1 2 100", "5 drag in 1 2 3 1000 1000", "5 drag 1 2 -3 4 1000 1000", "5 tap in in 1 2 100"})
    assert (parse (bad));
  tour::Window place = {};
  const auto window = [&place] (const std::string &text) {
    return tour::windowParse (text.data (), static_cast<uint32_t> (text.size ()), place);
  };
  assert (window ("60 383 740 860") && place.x == 60 && place.y == 383 && place.width == 740 && place.height == 860);
  assert (window ("-40 -5 740 860") && place.x == -40 && place.y == -5);
  for (const char *bad : {"", "1 2 3", "1 2 0 4", "1 2 3 -4", "1 2 3 4 5", "1 2 3 4097", "a 2 3 4", "1 2 3 4 "})
    assert (!window (bad));
  assert (window ("60 383 740 860") && !parse ("5 drag in 11800 300 9800 2300 1000 11000\n"));
  tour::Step aimed = {};
  assert (tour::aim (script.steps[0], place, false, aimed) && aimed.x == 13000 && aimed.y == 7960);
  assert (aimed.toX == 11000 && aimed.toY == 9960 && aimed.length == 11000 && aimed.pass == 1000);
  uint16_t aimedX = 0, aimedY = 0;
  assert (tour::touchPlace (aimed, 505, aimedX, aimedY) && aimedX == 12000 && aimedY == 8960);
  assert (window ("60 383 500 860") && !tour::aim (script.steps[0], place, false, aimed));
  assert (window ("300 383 740 860") && !tour::aim (script.steps[0], place, false, aimed));
  assert (tour::aim (script.steps[0], place, true, aimed) && window ("0 0 0 1") == false);
  assert (!tour::aim (script.steps[0], tour::Window (), false, aimed));
  std::string many;
  for (unsigned at = 0; at < 33; ++at) many += std::to_string (at) + " picture p" + std::to_string (at) + "\n";
  assert (refused (many, 33));

  uint16_t x = 0, y = 0;
  assert (!parse ("1000 tap 30 40 100\n"));
  const tour::Step tap = script.steps[0];
  assert (!tour::touchPlace (tap, 999, x, y) && !tour::touchPlace (tap, 1100, x, y));
  assert (tour::isCornerTap (tap) && !parse ("1 tap 400 240 100\n") && tour::isCornerTap (script.steps[0]));
  for (const char *away : {"1 tap 1001 240 100\n", "1 tap 400 601 100\n", "1 tap in 400 240 100\n",
                           "1 drag 400 240 400 240 100 100\n"})
    assert (!parse (away) && !tour::isCornerTap (script.steps[0]) &&
            !tour::isLastCornerTap (script, script.steps[0]));
  assert (!parse ("1 tap 400 240 100\n200 tap 2000 2120 100\n400 tap 400 240 100\n600 tap 2000 6000 100\n"));
  assert (!tour::isLastCornerTap (script, script.steps[0]) && !tour::isLastCornerTap (script, script.steps[1]));
  assert (tour::isLastCornerTap (script, script.steps[2]) && !tour::isLastCornerTap (script, script.steps[3]));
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
  assert (!parse ("119999 tap 30 40 100\n120000 tap 30 41 100\n"));
  assert (tour::touchLimit (script.steps[0], true, 900) == 970 && tour::touchLimit (script.steps[1], true, 900) == 900);
  assert (tour::touchLimit (script.steps[0], false, 900) == 900 && tour::touchLimit (script.steps[1], false, 900) == 900);
  assert (tour::firstStep (script, false) == 1 && tour::firstStep (script, true) == 0);
  assert (!parse ("5 picture a\n") && tour::firstStep (script, false) == 1 && !tour::firstStep (script, true));
  assert (!parse ("120000 picture a\n") && !tour::firstStep (script, false));
  assert (!parse ("1000 drag in 30 40 50 60 1000 2000\n") && tour::movesAt (script.steps[0], 1000));
  assert (tour::movesAt (script.steps[0], 2999) && !tour::movesAt (script.steps[0], 3000));
  assert (!parse ("1000 tap in 30 40 100\n") && !tour::movesAt (script.steps[0], 1000));
  assert (!parse ("1000 drag 3130 18090 3130 10090 1000 11000\n") && !tour::movesAt (script.steps[0], 1000));
  assert (!parse ("1000 drag 3130 18090 3130 10090 1000 11000 14 \n") && tour::touchEvery (script.steps[0]) == 14);
  assert (tour::touchPlace (script.steps[0], 11999, x, y) && y == 10098);
  assert (!parse ("1000 drag 3130 18090 3130 10090 1000 11000 0\n") && tour::touchEvery (script.steps[0]) == 8);
  assert (!script.steps[0].framed && !parse ("1000 drag 3130 18090 3130 10090 1000 11000 8 frame \n"));
  assert (script.steps[0].framed && tour::touchEvery (script.steps[0]) == 8);
  assert (tour::aim (script.steps[0], tour::Window {0, 0, 800, 1280}, false, aimed) && aimed.framed);
  for (const char *bad : {"5 drag 1 2 3 4 1000 1000 frame", "5 drag 1 2 3 4 1000 1000 8 frames",
                          "5 drag 1 2 3 4 1000 1000 8 frame 1", "5 drag 1 2 3 4 1000 1000 8 9", "5 tap 1 2 100 frame"})
    assert (parse (bad));
  assert (!parse ("0 drag 15999 0 0 25599 60000 60000\n") && tour::touchPlace (script.steps[0], 59999, x, y));
  assert (x == 1 && y == 25598);
  printf ("PASS: tour script: %u steps of tour.txt parse; another form, order or overlap is refused with its line; "
          "a wide script takes the places of a turned panel; a tap holds its place, a drag goes there and back without a lift "
          "and with an odd number of passes lifts at the far end; 97 degrees hold back a touch before 120 s by argument, 90 "
          "any other, and without it the steps before 120 s are left out\n", steps);
}
