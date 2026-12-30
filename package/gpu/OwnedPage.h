// Copyright (c) 2026, UniXNU contributors. All rights reserved.
// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once
#include <stdint.h>

namespace tb321fu {

static inline bool ownedPage(uint64_t page, uint64_t base, uint64_t size, uint64_t lowPages, uint64_t *at)
{
    if (page >= base) {
        *at = (page - base) / 4096;
        return page - base < size;
    }
    const uint64_t top = base & ~UINT64_C(0x1fffff);
    if (page >= top || (top - page) / 4096 > lowPages)
        return false;
    *at = size / 4096 + (top - page) / 4096 - 1;
    return true;
}

}
