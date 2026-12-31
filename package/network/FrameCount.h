// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>

namespace network {

template <typename Chain, typename Target, typename Frame> static inline void framesGive(Target &target, Frame chain)
{
    uint32_t frames = 0, bytes = 0;
    while (chain) {
        Frame next = Chain::next(chain);
        Chain::set(chain, nullptr);
        frames++;
        bytes += Chain::length(chain);
        target.queue(chain);
        chain = next;
    }
    target.count(frames, bytes);
    target.push();
}

}
