// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stdint.h>

namespace tour {

static const unsigned kSteps = 32, kNameBytes = 24;
static const uint16_t kMaxX = 15999, kMaxY = 25599;
static const uint32_t kMaxMs = 900000, kPictureGap = 5000, kEveryMs = 8;

enum Kind : uint8_t { kPicture, kMark, kTap, kDrag };

struct Step {
    uint32_t at, length, pass, every;
    uint16_t x, y, toX, toY;
    Kind kind;
    char name[kNameBytes];
};

struct Script {
    Step steps[kSteps];
    unsigned count, line;
};

struct Cursor {
    const char *at, *end;
};

static inline bool isBlank(char c)
{
    return c == ' ' || c == '\t';
}

static inline bool numberTake(Cursor &cursor, uint32_t most, uint32_t &value)
{
    while (cursor.at < cursor.end && isBlank(*cursor.at)) {
        cursor.at++;
    }
    uint64_t sum = 0;
    unsigned digits = 0;
    while (cursor.at < cursor.end && *cursor.at >= '0' && *cursor.at <= '9' && digits < 9) {
        sum = 10 * sum + (uint64_t)(*cursor.at++ - '0');
        digits++;
    }
    value = (uint32_t)sum;
    return digits && sum <= most && (cursor.at == cursor.end || isBlank(*cursor.at));
}

static inline bool wordTake(Cursor &cursor, char (&word)[kNameBytes])
{
    while (cursor.at < cursor.end && isBlank(*cursor.at)) {
        cursor.at++;
    }
    unsigned length = 0;
    while (cursor.at < cursor.end && !isBlank(*cursor.at)) {
        const char c = *cursor.at++;
        const bool good = (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-';
        if (!good || length + 1 == kNameBytes) {
            return false;
        }
        word[length++] = c;
    }
    word[length] = '\0';
    return length != 0;
}

static inline bool wordIs(const char *word, const char *wanted)
{
    while (*word && *word == *wanted) {
        word++;
        wanted++;
    }
    return *word == *wanted;
}

static inline bool placeTake(Cursor &cursor, bool wide, uint16_t &x, uint16_t &y)
{
    uint32_t first = 0, second = 0;
    if (!numberTake(cursor, wide ? kMaxY : kMaxX, first) || !numberTake(cursor, wide ? kMaxX : kMaxY, second)) {
        return false;
    }
    x = (uint16_t)first;
    y = (uint16_t)second;
    return true;
}

static inline bool lineTake(Cursor cursor, bool wide, Step &step)
{
    char word[kNameBytes];
    step = {};
    bool good = numberTake(cursor, kMaxMs, step.at) && wordTake(cursor, word);
    if (good && wordIs(word, "picture")) {
        step.kind = kPicture;
        good = wordTake(cursor, step.name);
    } else if (good && wordIs(word, "mark")) {
        step.kind = kMark;
        good = wordTake(cursor, step.name) && numberTake(cursor, 60000, step.length) && step.length >= 1000;
    } else if (good && wordIs(word, "tap")) {
        step.kind = kTap;
        good = placeTake(cursor, wide, step.x, step.y) && numberTake(cursor, 2000, step.length) &&
               step.length >= 20;
        step.toX = step.x;
        step.toY = step.y;
        step.pass = step.length;
    } else if (good && wordIs(word, "drag")) {
        step.kind = kDrag;
        good = placeTake(cursor, wide, step.x, step.y) && placeTake(cursor, wide, step.toX, step.toY) &&
               numberTake(cursor, 60000, step.pass) && step.pass >= 100 && numberTake(cursor, 60000, step.length) &&
               step.length >= step.pass && step.length % step.pass == 0;
        while (cursor.at < cursor.end && isBlank(*cursor.at)) {
            cursor.at++;
        }
        good = good && (cursor.at == cursor.end || numberTake(cursor, 100, step.every));
    } else {
        good = false;
    }
    while (cursor.at < cursor.end && isBlank(*cursor.at)) {
        cursor.at++;
    }
    return good && cursor.at == cursor.end;
}

static inline bool isTouch(const Step &step)
{
    return step.kind == kTap || step.kind == kDrag;
}

static inline const char *orderFault(const Script &script)
{
    const Step &last = script.steps[script.count - 1];
    for (unsigned index = 0; index + 1 < script.count; index++) {
        const Step &step = script.steps[index];
        if (step.at > last.at) {
            return "a time before the last";
        }
        const bool overlap = step.at + step.length > last.at;
        if (overlap && step.kind == kMark && last.kind == kMark) {
            return "a mark inside a mark";
        }
        if (overlap && isTouch(step) && isTouch(last)) {
            return "a touch inside a touch";
        }
        if (overlap && step.kind == kMark && last.kind == kPicture) {
            return "a picture inside a mark";
        }
        if (step.kind == kPicture && last.kind == kMark && step.at + kPictureGap > last.at) {
            return "a picture less than 5 s before a mark";
        }
        if (step.kind == last.kind && !isTouch(step) && wordIs(step.name, last.name)) {
            return "a name used twice";
        }
    }
    return nullptr;
}

static inline const char *scriptParse(const char *text, uint32_t bytes, Script &script, bool wide = false)
{
    script = {};
    Cursor cursor = {text, text + bytes};
    while (cursor.at < cursor.end) {
        script.line++;
        Cursor line = {cursor.at, cursor.at};
        while (line.end < cursor.end && *line.end != '\n') {
            line.end++;
        }
        cursor.at = line.end < cursor.end ? line.end + 1 : line.end;
        if (line.at == line.end) {
            continue;
        }
        if (script.count == kSteps) {
            return "more than 32 steps";
        }
        if (!lineTake(line, wide, script.steps[script.count++])) {
            return "no known form";
        }
        const char *fault = orderFault(script);
        if (fault) {
            return fault;
        }
    }
    return script.count ? nullptr : "no step";
}

static inline uint32_t touchEvery(const Step &step)
{
    return step.every ? step.every : kEveryMs;
}

static inline bool touchPlace(const Step &step, uint32_t now, uint16_t &x, uint16_t &y)
{
    if (!isTouch(step) || now < step.at || now - step.at >= step.length) {
        return false;
    }
    const uint32_t into = now - step.at, pass = into / step.pass, part = into % step.pass;
    const int32_t along = (int32_t)(pass % 2 ? step.pass - part : part);
    x = (uint16_t)(step.x + ((int32_t)step.toX - step.x) * along / (int32_t)step.pass);
    y = (uint16_t)(step.y + ((int32_t)step.toY - step.y) * along / (int32_t)step.pass);
    return true;
}

}
