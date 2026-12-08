// Copyright (c) 2026, UniXNU contributors. All rights reserved.
// SPDX-License-Identifier: BSD-2-Clause-Patent
#pragma once

enum class SourceStorageStart { Off, Probe, Root, Refuse };

struct SourceStorageArguments {
    bool probe, root, storage, wifi, dpu, scanout;
    unsigned probeValue, rootValue, storageValue;
};

static inline SourceStorageStart source_storage_gate(const SourceStorageArguments &arguments, const char **why)
{
    if (!arguments.probe && !arguments.root && !arguments.storage)
        return SourceStorageStart::Off;
    if (arguments.wifi || arguments.dpu || arguments.scanout) {
        *why = arguments.wifi ? "sheng-wifi is refused" : arguments.dpu ? "sheng-dpu is refused" :
               "sheng-dpu-scanout is refused";
        return SourceStorageStart::Refuse;
    }
    if (arguments.probe) {
        if (arguments.root || arguments.storage) {
            *why = "native-ufs-probe is refused beside native-ufs-root or native-source-storage";
            return SourceStorageStart::Refuse;
        }
        const unsigned value = arguments.probeValue;
        if (value == 2 || value == 7 || value == 10 || value == 11)
            return SourceStorageStart::Probe;
        *why = "native-ufs-probe is refused outside 2, 7, 10 and 11";
        return SourceStorageStart::Refuse;
    }
    if (arguments.root && arguments.storage && arguments.rootValue == 1 && arguments.storageValue == 1)
        return SourceStorageStart::Root;
    *why = "the root takes native-ufs-root=1 and native-source-storage=1 together";
    return SourceStorageStart::Refuse;
}
