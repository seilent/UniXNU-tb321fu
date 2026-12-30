// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>

namespace network {

static const uint32_t kEnabled = 1, kNoRadio = 2, kRadioLevel = 6;
static const uint32_t kLinkDown = 1, kLinkUp = 2;
static const uint32_t kUpdatesRead = 1, kSwitchesRead = 2, kSettingsRead = kUpdatesRead | kSwitchesRead;

static inline uint32_t linkFirst(uint32_t level)
{
    return level >= kRadioLevel ? kNoRadio : 0;
}

static inline bool linkShown(uint32_t state)
{
    return state == kEnabled;
}

enum class LinkStep { None, Wait, Down, Up };

static inline uint32_t linkTold(uint32_t before, bool up)
{
    return up ? before | kLinkUp : kLinkDown;
}

static inline LinkStep linkStep(uint32_t told, bool open, bool gone, bool allowed)
{
    if (gone) {
        return open || (told & kLinkDown) ? LinkStep::Down : LinkStep::None;
    }
    if (told & kLinkDown) {
        return LinkStep::Down;
    }
    if (told & kLinkUp) {
        return allowed ? LinkStep::Up : LinkStep::Wait;
    }
    return LinkStep::None;
}

}
