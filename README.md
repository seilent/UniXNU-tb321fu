# UniXNU-tb321fu

macOS on the Lenovo Legion Y700 (2025, TB321FU) through UniXNU, beside MicroOS.

The UEFI and its `fastboot boot` image build here. Neither has run on the tablet yet (2026-12-07).

## Build

Next to UniXNU and uefi-sheng checkouts at the commits in `upstream.toml`:

```
cp local.toml.example local.toml
scripts/build-tb321fu-firmware.py --unixnu ../UniXNU --uefi ../uefi-sheng --record out/firmware \
  --revision "$(git describe --always --dirty)"
scripts/build-tb321fu-bootimg.py --unixnu ../UniXNU --uefi ../uefi-sheng --firmware out/firmware \
  --ramdisk none --avb-key testkey_rsa4096.pem --out out/boot.img
```

`CLANG_BIN` names a directory with LLVM 22 `clang`, `lld-link`, `llvm-lib` and `llvm-rc`. `llvm-objcopy` and `llvm-nm`
are on `PATH`. The key is the AOSP test key, `external/avb/test/data/testkey_rsa4096.pem` in AOSP. The firmware builds
DEBUG only: RELEASE compiles out the dead man log.

The files from the tablet go in `.cache/firmware`, listed in `proprietary-files.txt`. None of them are in this
repository.

## Firmware

- Mu-Silicium `LanaiPkg` with the board package in `firmware/overlay`. The volume holds open source DXE drivers only,
  and its one block device is the payload RAM disk. `scripts/check-tb321fu-firmware.py` refuses an FDF with a storage
  driver or a binary module. `scripts/check-tb321fu-fv.py` checks the built FD: every library its modules link, the
  storage protocols each image names, and no EFI image inside a data file.
- `scripts/check-tb321fu-memory-map.py` checks the memory map against the stock `xbl_config` map and
  `dts/tb321fu.dts`.
- SEC sets the reboot reason to bootloader, arms the 30 s hypervisor watchdog and hands both results to DXE. DXE logs
  them beside its own read of the reason and pings the watchdog at once, every 2 s for 180 s, and once more at
  ExitBootServices. With the reason set, a bite is meant to end in fastboot. No bite has run on the tablet yet. The
  180 s is `DEAD_MAN_BUDGET` in `board.toml`.
- DarwinBoot takes `firmware/patches/darwinboot-lzma-kernel.patch`: a kernel packed as `DBKLZMA1` is expanded with
  the LZMA decoder of EDK II's `LzmaCustomDecompressLib` before it is parsed, and a stream that does not decode to
  the size its header gives is refused with `CRC Error`. A refused boot clears the panel to `DARWINBOOT: boot
  refused` with the check, its detail and the status, and waits for a key before the menu comes back.
  `scripts/build-tb321fu-firmware.py` applies the patch to a copy of UniXNU's DarwinBoot for the build.
- `dts/tb321fu.dts` comes from `scripts/gen-board-dts.py`, out of the MicroOS board DTB, the live FDT and `xbl_config`.

## Boot image

Header v2: gzip of BootShim and the FD as the kernel, the stock device tree `006.dtb` in the DTB section, and an AVB
footer for the 96 MiB `boot_a`. The builder refuses a device tree other than the one `dtb_sha256` in `board.toml`
names, and a kernel and ramdisk past the ABL budget of 87547904 bytes.

## License

GPL-2.0-or-later, see [LICENSE](LICENSE). Files from other projects keep their own license, with the texts in
[LICENSES](LICENSES):

- BSD-2-Clause-Patent: `PlatformSecLib`, `PlatformPeiLib`, `tb321fu.dsc` and `tb321fu.fdf` in
  `firmware/overlay/Platforms/Lenovo/tb321fuPkg` (Mu-Silicium and EDK2), both workflows in `.github/workflows`
  (UniXNU), and `firmware/patches/darwinboot-lzma-kernel.patch`, written for DarwinBoot in UniXNU under its license.
- BSD-2-Clause: `MemoryMapLib`, `Include/DXE.inc` and `Include/APRIORI.inc` in the same package, from
  limingerf/UniXNU-tb710fu and bmk-keyeast/UniXNU-tb710fu@23235249, and
  `firmware/overlay/Resources/Configs/tb321fu.toml` from Mu-Silicium.
- BSD-3-Clause: `dts/tb321fu.dts`, generated from the MicroOS board device tree.
- MIT: `DeadManLib` and `Include/Library/DeadManLib.h` in the same package, written after `BootReset.c` in
  hannana-26/UniXNU-houji-ios27.
