// SPDX-License-Identifier: GPL-2.0-or-later
#pragma once
#include <stddef.h>
#include <stdint.h>

namespace wifi {

static const uint32_t kKeyBlock = 4096, kKeyReserve = 262144, kKeySecond = 128, kKeyDigest = 32;
static const uint32_t kKeyHead = 64, kKeyEntry = 72, kKnownMost = 16, kNameMost = 32, kKeyBytes = 32;
static const uint8_t kKeyMagic[8] = {'M', 'O', 'S', 'K', 'E', 'Y', 'S', '1'};

struct KeyBlock {
    uint64_t generation;
    uint32_t count;
};

static inline uint64_t keyWord(const uint8_t *from, unsigned bytes)
{
    uint64_t value = 0;
    for (unsigned index = 0; index < bytes; index++) {
        value |= static_cast<uint64_t>(from[index]) << 8 * index;
    }
    return value;
}

static inline bool keyPlace(uint64_t first, uint64_t blocks, uint64_t &at)
{
    at = first + blocks - kKeyReserve;
    return first && blocks >= 2ull * kKeyReserve && first <= UINT32_MAX && blocks <= UINT32_MAX;
}

template <class Digest>
static bool keyRead(uint8_t *block, Digest digest, KeyBlock &out)
{
    out = {};
    for (unsigned index = 0; index < sizeof(kKeyMagic); index++) {
        if (block[index] != kKeyMagic[index]) {
            return false;
        }
    }
    uint8_t held[kKeyDigest], made[kKeyDigest];
    for (unsigned index = 0; index < kKeyDigest; index++) {
        held[index] = block[kKeyDigest + index];
        block[kKeyDigest + index] = 0;
    }
    digest(block, kKeyBlock, made);
    bool same = true;
    for (unsigned index = 0; index < kKeyDigest; index++) {
        same &= held[index] == made[index];
        block[kKeyDigest + index] = held[index];
    }
    const uint32_t count = static_cast<uint32_t>(keyWord(block + 12, 4));
    const uint64_t generation = keyWord(block + 16, 8);
    if (!same || keyWord(block + 8, 4) != 1 || !count || count > kKnownMost || !generation ||
        keyWord(block + 24, 4) != count * kKeyEntry || keyWord(block + 28, 4)) {
        return false;
    }
    for (uint32_t index = 0; index < count; index++) {
        const uint8_t *entry = block + kKeyHead + index * kKeyEntry;
        if (!entry[0] || entry[0] > kNameMost || entry[1] != 1) {
            return false;
        }
    }
    out = {generation, count};
    return true;
}

static inline void keyWipe(void *at, size_t bytes)
{
    volatile uint8_t *const byte = static_cast<volatile uint8_t *>(at);
    for (size_t index = 0; index < bytes; index++) {
        byte[index] = 0;
    }
}

static inline unsigned keyNewer(const KeyBlock &first, const KeyBlock &second)
{
    return second.count && second.generation > first.generation ? 1 : 0;
}

const char *knownRead(void);
void knownForget(void);

}
