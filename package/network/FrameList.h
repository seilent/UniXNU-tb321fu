// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>

namespace network {

template <typename Frame, typename Chain, uint32_t kMost> struct FrameList {
    Frame first = nullptr, last = nullptr;
    uint32_t count = 0, passed = 0, dropped = 0;
    bool busy = false;

    bool add(Frame frame)
    {
        if (count == kMost) {
            dropped++;
            return false;
        }
        Chain::set(frame, nullptr);
        if (last) {
            Chain::set(last, frame);
        } else {
            first = frame;
        }
        last = frame;
        count++;
        return true;
    }

    bool begin()
    {
        if (busy || !first) {
            return false;
        }
        busy = true;
        return true;
    }

    Frame take()
    {
        Frame chain = first;
        first = last = nullptr;
        count = 0;
        return chain;
    }

    bool end()
    {
        if (first) {
            return false;
        }
        busy = false;
        return true;
    }

    void settle(uint32_t good, uint32_t bad)
    {
        passed += good;
        dropped += bad;
    }

    void rest()
    {
        busy = false;
    }

    Frame spill()
    {
        Frame chain = first;
        dropped += count;
        first = last = nullptr;
        count = 0;
        busy = false;
        return chain;
    }
};

}
