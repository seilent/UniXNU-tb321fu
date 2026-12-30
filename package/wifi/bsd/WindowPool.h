// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace wifi {

template <uint32_t Pages> struct WindowPool {
    static const uint32_t kPage = 4096, kNone = UINT32_MAX;
    uint32_t used, peak;
    uint64_t taken[(Pages + 63) / 64];

    bool isTaken(uint32_t page) const
    {
        return taken[page / 64] >> page % 64 & 1;
    }

    void mark(uint32_t first, uint32_t count, bool take)
    {
        for (uint32_t page = first; page < first + count; page++) {
            taken[page / 64] ^= 1ull << page % 64;
        }
        used = take ? used + count : used - count;
        peak = used > peak ? used : peak;
    }

    static uint32_t pagesOf(size_t bytes)
    {
        return bytes && bytes <= static_cast<size_t>(Pages) * kPage ? static_cast<uint32_t>((bytes + kPage - 1) / kPage)
                                                                    : 0;
    }

    uint32_t take(size_t bytes, size_t align)
    {
        const uint32_t count = pagesOf(bytes);
        if (!count || (align & (align - 1)) || align > static_cast<size_t>(Pages) * kPage) {
            return kNone;
        }
        const uint32_t step = align > kPage ? static_cast<uint32_t>(align / kPage) : 1;
        uint32_t first = 0;
        while (first + count <= Pages) {
            uint32_t length = 0;
            while (length < count && !isTaken(first + length)) {
                length++;
            }
            if (length == count) {
                mark(first, count, true);
                return first * kPage;
            }
            first = (first + length + step) / step * step;
        }
        return kNone;
    }

    bool give(size_t offset, size_t bytes)
    {
        const uint32_t count = pagesOf(bytes);
        if (!count || offset % kPage || offset / kPage > Pages - count) {
            return false;
        }
        const uint32_t first = static_cast<uint32_t>(offset / kPage);
        for (uint32_t page = first; page < first + count; page++) {
            if (!isTaken(page)) {
                return false;
            }
        }
        mark(first, count, false);
        return true;
    }
};

}
