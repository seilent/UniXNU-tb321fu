// SPDX-License-Identifier: GPL-2.0-or-later
#include <IOKit/IOLib.h>
#include <libkern/crypto/sha2.h>
#include <libkern/libkern.h>
#include "Keys.h"
#include "bsd/Inner.h"

extern "C" int native_ufs_part_find(const char *name, uint32_t *lun, uint64_t *first, uint64_t *blocks)
    __attribute__((weak_import));
extern "C" int native_ufs_part_read(uint32_t lun, uint64_t lba, uint32_t blocks, void *to) __attribute__((weak_import));

static wifi_known known[wifi::kKnownMost];
static unsigned knownCount;

static void blockDigest(const uint8_t *block, uint32_t bytes, uint8_t *out)
{
    SHA256_CTX hash;
    SHA256_Init(&hash);
    SHA256_Update(&hash, block, bytes);
    SHA256_Final(out, &hash);
}

static const char *blocksRead(uint8_t *blocks)
{
    uint32_t lun = 0;
    uint64_t first = 0, count = 0, at = 0;
    if (!&native_ufs_part_find || !&native_ufs_part_read ||
        !native_ufs_part_find("userdata", &lun, &first, &count) || !wifi::keyPlace(first, count, at)) {
        return "key range";
    }
    for (unsigned index = 0; index < 2; index++) {
        if (!native_ufs_part_read(lun, at + index * wifi::kKeySecond, 1, blocks + index * wifi::kKeyBlock)) {
            return "key read";
        }
    }
    wifi::KeyBlock held[2] = {};
    for (unsigned index = 0; index < 2; index++) {
        wifi::keyRead(blocks + index * wifi::kKeyBlock, blockDigest, held[index]);
    }
    const unsigned newer = wifi::keyNewer(held[0], held[1]);
    knownCount = held[newer].count;
    for (unsigned index = 0; index < knownCount; index++) {
        const uint8_t *entry = blocks + newer * wifi::kKeyBlock + wifi::kKeyHead + index * wifi::kKeyEntry;
        known[index].bytes = entry[0];
        memcpy(known[index].name, entry + 8, sizeof(known[index].name));
        memcpy(known[index].key, entry + 40, sizeof(known[index].key));
    }
    printf("tb321fu wifi: known networks %u, generation %llu, block %u\n", knownCount, held[newer].generation, newer);
    return knownCount ? nullptr : "no known network";
}

const char *wifi::knownRead(void)
{
    uint8_t *blocks = static_cast<uint8_t *>(IOMallocData(2 * kKeyBlock));
    if (!blocks) {
        return "key memory";
    }
    const char *verdict = blocksRead(blocks);
    keyWipe(blocks, 2 * kKeyBlock);
    IOFreeData(blocks, 2 * kKeyBlock);
    return verdict;
}

void wifi::knownForget(void)
{
    keyWipe(known, sizeof(known));
    knownCount = 0;
}

void wifiKnownForget(void)
{
    wifi::knownForget();
}

const wifi_known *wifiKnown(unsigned index)
{
    return index < knownCount ? &known[index] : nullptr;
}
