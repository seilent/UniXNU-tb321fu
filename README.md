# UniXNU-tb321fu

macOS on the Lenovo Legion Y700 (2025, TB321FU) through UniXNU, beside MicroOS.

The UEFI, its `fastboot boot` image and the macOS payload build here. Every image boots from RAM with `fastboot boot`,
and every watchdog bite lands in fastboot. On the tablet:

- Stages 1 to 4b (2026-12-07 and 2026-12-08): the a97c57c UEFI draws the UniXNU menu. The stage 2 image (boot image
  sha256 a5b03f08) boots the payload to DarwinBoot's hand-off, and the stage 3 images (d22b338c and 0a8ff0a6) run the
  kernel to its wait for the root device. The stage 4 image (038d5e92) puts the kernel console on the USB cable, the
  stage 4-smp image (1bb845b6) runs all eight cores to the deadline, and the stage 4b image (f6d9e8e7) reaches the
  same deadline with slot a active.
- Stage 5 (2026-12-09, port 1aa572f): the kernel reads the bounds of `userdata` (stage 5a image 3bc6f1df). MicroOS
  writes the root image to `userdata` and reads it back byte equal, and the kernel then reads all three of its windows
  as built (stage 5c image 9abe38ba).
- Stage 6 (2026-12-09, port 24ec971): the kernel mounts the root from the OS window, a bare APFS container with no
  partition map, mounts Data and starts launchd (stage 6a image c4e8f711). The boot log lands in its window at the end
  of `userdata`, and MicroOS reads it back (stage 6b image 2f8df811). Data persists across boots in the store: the
  second boot mounts the checkpoint the first one wrote (stage 6c-first image 24557af2, then stage 6c image ffe0fad9).
- Without the owner tool each stage 6 boot ends about 122 s in, at launchd's `mount-phase-1`: Apple's `apfs_boot_util`
  cannot make a VM volume on the read only root, and launchd panics. With UniXNU's owner `apfs_boot_util` in its place
  (Kernel), `mount-phase-1` and `mount-phase-2` run it, the boot tasks go on to `init_exclavekit`, and about 1 s later
  launchd exits with SIGABRT, which ends the boot (2026-12-09, port 32aafd1, stage 6c-first image c8834377). Before its
  first boot task launchd prints `failed to find AppleKeyStore service`. With the key store service of stages 7c-first
  and 7c (Kernel) that line is gone, and launchd still exits with SIGABRT (2026-12-10, port 95139c1, stage 7c-first
  image ed462439). The initproc trace (Kernel) shows the abort in libsystem_darwin's `os_lockdown_mode_enabled`, which
  launchd calls as it spawns a service (2026-12-10, port 676c9c3, stage 7c-first image 28da81cb). With
  `tb321fu-lockdown-mode-state-public.patch`, which adds the sysctl `security.mac.lockdown_mode_state_public` (Kernel),
  launchd passes `Early boot complete`, starts WindowServer and runs to the 300 s deadline (2026-12-10, port 2d7739d,
  stage 7c-first image cc9d977d). No display service runs there. Stages 7f-first and 7f add the display (Kernel): it
  registers and starts, and WindowServer runs to the 480 s deadline without opening it (2026-12-10, port d41e9ff, stage
  7f-first image 81277da5). After that port the display also starts the software AES provider and the Ethernet
  controller that WindowServer waits on (Kernel), and WindowServer opens the display and then aborts (2026-12-10, stage
  7g-first image 46730694). Stages 7g-first and 7g differ from 7f-first and 7f only in the log stream job (USB console).
  The crash trace (Kernel) shows WindowServer aborting on SkyLight's `No suitable Metal devices present after 30
  seconds.` (2026-12-11, stage 7f-first image 28d702f6 with `crash-trace=1`).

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
are on `PATH`, and for the stage 3 kernel `clang` and `ld.lld`. The key is the AOSP test key,
`external/avb/test/data/testkey_rsa4096.pem` in AOSP. The firmware builds DEBUG only: RELEASE compiles out the dead man
log.

`socs/sm8650` holds the SM8650 profile, the device tree source `sm8650.dtsi` that `dts/tb321fu.dts` includes and two XNU
patches, copied unchanged from loolooc/UniXNU-sm8650-common@0ecf7ae0. `feeds.toml` names this folder as UniXNU's
`sm8650` source, so no build fetches that repository, which GitHub no longer serves (2026-12-30).

The files from the tablet go in `.cache/firmware`, listed in `proprietary-files.txt`. None of them are in this
repository.

## Firmware

- Mu-Silicium `LanaiPkg` with the board package in `firmware/overlay`. The volume holds open source DXE drivers only,
  and its one block device is the payload RAM disk. `scripts/check-tb321fu-firmware.py` refuses an FDF with a storage
  driver or a binary module. `scripts/check-tb321fu-fv.py` checks the built FD: every library its modules link, the
  storage protocols each image names, and no EFI image inside a data file.
- `scripts/check-tb321fu-memory-map.py` checks the memory map against the stock `xbl_config` map and
  `dts/tb321fu.dts`.
- The boot shim turns the Qualcomm download mode and SDI off (the TCSR word at 0x1FD9000, bits 4 and 5, and the SDI
  call, as Linux qcom_scm does at boot) and then arms the 30 s hypervisor watchdog, before it copies the FD. It hands
  SEC the word it read and its results. SEC reads the word back, sets the reboot reason to bootloader, arms the watchdog
  again and hands the results to DXE. DXE logs them beside its own read of the reason and pings the watchdog at once,
  every 2 s for 180 s, and once more at ExitBootServices. With the reason set, a bite ends in fastboot
  (`DEAD_MAN_LAND_SYSTEM` below is the other way). The 180 s is `DEAD_MAN_BUDGET` in `board.toml`.
- The shim paints a band of 409600 bytes at the top of the panel (64 rows at the 6400 byte stride) only for a failure:
  orange when its download mode clear or SDI call failed, red when its watchdog arm failed. SEC paints a band for each
  of its steps: yellow its C code, magenta its reboot reason, download mode read back and watchdog (orange when the
  reason or the read back failed or the dump bits are still set, red when the watchdog arm failed), white the display
  SMMU detach. SEC clears the panel right after them, so a band stays only when SEC stops there.
- `DEAD_MAN_BITE_PROBE = "TRUE"` in `board.toml` builds the bite probe: DXE masks interrupts after its first ping and
  spins, and the watchdog bites 30 s later. With no bite in 120 s it sends PSCI SYSTEM_RESET. Off by default.
- `DEAD_MAN_LAND_SYSTEM = "TRUE"` in `board.toml` clears the reboot reason in place of setting it, so a bite, a reset
  and a panic start the system of the active slot. Such an image starts nothing without its guard: DXE clears the
  download mode once more and powers the tablet off when it stays set or cannot be read, since a reset could then end in
  a crash dump. It does the same when the shim's SDI call failed, and it resets when the watchdog or the reboot reason
  failed in SEC. DXE logs `tb321fu-landing=system` or `tb321fu-landing=bootloader`, `check-tb321fu-fv.py` finds that
  word in the built driver and compares it with `board.toml`, and `build-tb321fu-bootimg.py` puts only a payload with
  `tb321fu-hold=1` or a `MicroOS` menu row on the first kind, and no such payload on the other. Off by default.
- Firmware built with `DEAD_MAN_LAND_SYSTEM = "TRUE"` keeps a good start calm. SEC then paints a band only for a
  failure, and the firmware's log draws nothing but the errors of the dead man driver and of DarwinBoot. An error that
  ends the start stays on the panel for 5 s. `firmware/patches/darwinboot-calm-start.patch` leaves out DarwinBoot's text
  and its green band, so the boot menu's picture stays on the panel until the kernel or macOS draws. A refused boot
  still shows its page. A crash in another driver or a SEC step that fails later shows nothing, and the watchdog resets
  the tablet.
- DarwinBoot takes `firmware/patches/darwinboot-lzma-kernel.patch`: a kernel packed as `DBKLZMA1` is expanded with the
  LZMA decoder of EDK II's `LzmaCustomDecompressLib` before it is parsed, and a stream that does not decode to the size
  its header gives is refused with `CRC Error`. A refused boot clears the panel to `DARWINBOOT: boot refused` with the
  check, its detail and the status, and waits for a key before the menu comes back. `scripts/build-tb321fu-firmware.py`
  applies the patches of `darwinboot_patches` in `board.toml` to a copy of UniXNU's DarwinBoot for the build.
- `dts/tb321fu.dts` comes from `scripts/gen-board-dts.py`, out of the MicroOS board DTB, the live FDT and `xbl_config`.

## CI

Every artifact file that holds Apple's code or data is encrypted with `age` to two keys, one on the tablet and one on
the machine that builds the boot images. `.github/age-recipients` holds their public keys. The workflows pin `age`
1.4.0 and `ipsw` 3.1.758 by sha256. Nothing from the tablet goes into a run or its artifacts.

Actions > package builds on a macOS runner. Each of its four artifacts holds `.age` files and a `SHA256SUMS` of them:

- `kernel`: the prelinked kernel `kernel.macho` and the same kernel packed for DarwinBoot, `kernel.lzma`, with the root
  policies `root-policies.bin` and the source storage report `source-storage.json`. `scripts/check-tb321fu-kernel.py`
  reads the linked kernel's symbols: the source storage entry points are defined,
  `_native_owner_root_authenticated_opens` is defined, so the owner root open gate is compiled in, the RPMB, cached
  store write and boot reset symbols are absent, `_PE_builtin_boot_args` is the profile's one weak empty string, the
  bytes of `_verified_root_key` are the public key of `scripts/policies/26C5035r`, `load_init_program` calls the start
  of the clock, `_pmap_apply_user_tcr` is defined, `_pmap_user_va_bits` returns 47, the `machdep.virtual_address_size`
  handler reports 47 and `gT0Sz` holds 17. `_native_ram_block_gpu_addon` is defined and the kernel holds the `owner
  Data: apfs_boot_util shim stage %d, status %d` and `/private/var/ngpu/bootshim` strings, so the boot shim path is
  compiled in. `_native_key_store_start`, `_native_aks_device_id` and `_native_keyevents_allocate` are defined,
  `bsd_init` calls `native_key_store_start`, and the kernel holds the `AppleKeyStore: service started on IOResources`
  and `offline-key-events` strings, so the key store service is compiled in. `_native_initproc_trace` and
  `_native_crash_exit_trace` are defined, `proc_prepareexit`, which `proc_handle_critical_exit` is inlined into, calls
  both, and the kernel holds the `initproc-trace`, `crash-trace` and `%s: pid %d pc ...` strings, so the initproc and
  crash traces are compiled in, with the two `call-trace:` lines and the calls of `native_failed_calls_print` in
  `proc_prepareexit`, `native_failed_call` in `unix_syscall` and `native_failed_lookup` in `namei` beside them.
  `proc_prepareexit` also calls `native_exit_note`, which calls `native_tb321fu_note`. The kernel holds the `tb321fu
  corpse:` line and the text of the `ended at` note. No flush of the whole TLB in it lacks the second TLBI, and
  `_tb321fu_repeat_tlbi` holds 1. `arm_init`, `arm_init_cpu` and `arm_init_idle_cpu` each write `SCTLR_EL1` and `SSBS`
  once, as `tb321fu-kernel-bypass.patch` does. `filt_wlupdate` clears bit 9 with the other update bits of a workloop
  event, so `kqueue-wl-discover-only.patch` is compiled in. The `security.mac.lockdown_mode_state_public` OID is
  OID_AUTO, a read only int, and points at the same `lockdown_mode_state` as the `security.mac.lockdown_mode_state` OID,
  so the public lockdown mode sysctl is compiled in. `_native_legacy_display_probe`,
  `_native_legacy_display_late_probe`, `_native_legacy_display_allocate` and `_native_legacy_backend_guard` are defined,
  `bsd_init`, or the IOMobileGraphicsFamily load probe when it is not inlined, calls the first and `bsd_autoconf` the
  second, and the kernel holds the `tb321fu display: NativeLegacyDisplay start %u` and `offline-legacy-unit-scale`
  strings, the formats of the display's cpu, core, armcpu, swap thread, half rows, first half swap, held copies, held
  waits, copy parts, kept maps, copy fences, copy gpu waits, copy rows, copy band, panel map, refused swap, cores, gaps,
  waits, swap cores, swap core, faults, core mhz, task, top, threads, wait, shots, scheduler, gic typer, ipi spi and ipi
  route lines, of its copier start, copier cpu, copier hand back and first shot lines, of the log's `[show]`, `[start]`,
  `[touch]`, `[heat]`, `[clock]`, `[mark]` and `[note]` rows, the panic text of the copier, and the `fb-half-rows`,
  `fb-half-rate`, `fb-half-checks`, `fb-half-keep`, `fb-half-grid`, `fb-turn`, `fb-map`, `fb-flip`, `fb-flip-one`,
  `fb-flip-sign`, `fb-flip-compare`, `tb321fu-buffers`, `tb321fu-cores`, `tb321fu-take`, `tb321fu-front` and
  `tb321fu-swap-core` strings,
  so the display, its report lines, the core preference, the row compare, the held copies, their checks, the kept
  mappings and the copier's core are compiled in. `_native_tb321fu_heat` and `_sysctl__kern_tb321fu_heat` are defined
  and the kernel holds the `tb321fu heat:` and `tb321fu clocks:` formats, so the temperature line, its sysctl and the
  clock lines are compiled in. `_native_tb321fu_picture` and `_boot_log_picture` are defined and the kernel holds the
  `tb321fu picture:` formats, so the pictures of the panel memory are compiled in. `_native_tb321fu_tour_start` is
  defined, `native_legacy_display_late_probe` calls it, and the kernel holds the `tb321fu tour:` and `tb321fu mark:`
  formats and the `tb321fu-tour` and `tour/tour.txt` strings, so the test script is compiled in. `_start_first_cpu`
  clears 20 pages of `_bootstrap_pagetables` and stops both first maps at 20, and 20 pages lie before the next symbol,
  so the kernel's first page tables fit a window of 8 GiB. The kernel holds the five lines of the memory outside the
  window and the string `tb321fu-memory-test`, so `tb321fu-memory-outside.patch` is compiled in. The kernel also holds
  the two `text-fixup:` lines and the format of the USB console's status line for stages with a storage argument, which
  ends `smmu not read beside storage`. `_native_software_aes_load` and `_native_software_aes_start` are defined,
  `native_legacy_display_probe` calls the first before its `OSMetaClass::preModLoad` and NativeAES's static initializer
  between that and its `postModLoad`, `native_legacy_display_late_probe` calls the second, and the kernel holds the
  `tb321fu aes: IOAESAccelerator registered` string, so the software AES provider is compiled in.
  `_native_ethernet_load` and `_native_ethernet_start` are defined, `native_legacy_display_probe` calls the first before
  its `OSMetaClass::preModLoad` and the Ethernet controller's static initializer between that and its `postModLoad`,
  `native_legacy_display_late_probe` calls the second, and the kernel holds the `tb321fu net: Ethernet controller
  started, hardware address` string, so the Ethernet controller is compiled in. `_native_tb321fu_gpu_start` is defined,
  `native_legacy_display_late_probe` calls it, and the kernel holds the `tb321fu-gpu`, `tb321fu-gpu-level`, `tb321fu
  gpu: level %u start`, `tb321fu gpu: level %u %s, %s` and `tb321fu gpu: level %u step %u %s, %s` strings, with the
  fields and the two refusals of level 7's perf vote, so the GPU power ladder is compiled in. `_native_adreno_publish`,
  `_native_gpu_dcvs` and `_native_gop_handoff_call` are defined and the kernel holds the 28 `tb321fu gpu: metal` line
  formats, so the Metal device, its report lines and its hang lines are compiled in. The kernel also holds the names and
  the sha256 of the GMU, SQE and zap firmware that `check-tb321fu-payload.py` pins, and `package/gpu/Gpu.cpp` gives each
  pin's mode and size. `_native_touch_load`, `_native_touch_start` and `_native_gpu_ladder` are defined,
  `native_legacy_display_probe` calls the first before its `OSMetaClass::preModLoad` and the touch device's static
  initializer between that and its `postModLoad`, `native_legacy_display_late_probe` calls the second, and the kernel
  holds the `tb321fu-touch` and `tb321fu-touch-frame` strings, the 40 `tb321fu touch:` line formats and the names of the
  touch thread's 32 refusals, so the touch thread and its HID device are compiled in. `_native_ufs_touch_stream`,
  `_native_ufs_touch_stream_a3`, `_native_ufs_touch_iova`, `_native_ufs_touch_va`, `_native_ufs_touch_pa`,
  `_native_ufs_touch_bytes`, `_native_ufs_touch_error` and `_native_ufs_touch_faults` are defined and the kernel holds
  the `NativeUfs: touch stream` and `NativeUfs: touch bank` formats and the 20 SMMU refusals of ShengUfs's planner, its
  stream route and the touch banks, so ShengUfs's two touch streams are compiled in. `_native_ufs_wifi_stream`,
  `_native_ufs_wifi_tables`, `_native_ufs_wifi_error` and `_native_ufs_wifi_faults` are defined and the kernel holds the
  two `NativeUfs: wifi` formats and the three refusals of the Wi-Fi chip's bank, so its stream is compiled in too.
  `_native_tb321fu_wifi_start`, `_native_touch_settled`, `_tb321fu_access_open` and `_tb321fu_access_close` are defined,
  `native_legacy_display_late_probe` calls the first, and the kernel holds the `tb321fu-wifi` and `tb321fu-wifi-hang`
  strings, the 13 `tb321fu wifi:` line formats of `Wifi.cpp` and the texts of `Pcie.cpp`, `Window.cpp` and `Msi.cpp`, so
  the Wi-Fi reads, the link, its memory window and its interrupt are compiled in. `_qwzk_qwz_attach`, `_qwzk_qwz_init`,
  `_qwzk_ieee80211_ifattach` and `_qwzk_ieee80211_input` are defined, so OpenBSD's driver is compiled in. `_wifiStart`,
  `_wifiStop`, `_wifiInterrupt`, `_wifiLock` and `_wifiEnd` are defined and the kernel holds the four texts of the ring
  patch, so the port's side of it is too. `ArmSmmu4KBuild`, `ArmSmmu4KEncodeContext` and
  `ArmSmmu4KValidateContextReadback` are defined, so the link resolves the kit references the storage build finds in
  `NativeUfs.o`. The kernel holds the name and the sha256 of the touch firmware that `check-tb321fu-payload.py` pins,
  and `package/touch/Touch.cpp` gives its mode and size. The check also reads the GPU's performance levels and the
  bandwidth table from `Gpu.cpp`, works out each level's bandwidth word as Linux does, and refuses a level whose peak
  bandwidth the table lacks and a table whose levels 1, 8 and 11 do not give `097f0101`, `37550105` and `3fff0106`. The
  kernel collection holds IOMobileGraphicsFamily, IOSurface, IOCryptoAcceleratorFamily, IONetworkingFamily,
  IOTimeSyncFamily, IOHIDFamily and AppleMultitouchDriver, and the check prints whether it holds IOGraphicsFamily. The
  check prints which fileset entry's defined symbols hold the metaclass of IOHIDDevice, IOHIDEventService,
  IOHIDEventDriver and AppleMultitouchDevice, and the entries with no symbol table, and refuses a collection without
  IOHIDDevice. For `flush_dcache64` the check prints the operation of the first `dc` that a backward branch loops over,
  `civac`, `cvac` or `none`, following its calls and tail branches. `scripts/pack-tb321fu-kernel.py` expands the stream
  again and compares it with `kernel.macho` before it writes it.
- `data-seed`: two packed Data seeds of the same template and volume UUID, about 20 MiB each, and the account's
  password. The run builds each seed in its own container. `data.dbr` is 237 GiB, for the Data store of stages 6c-first
  to 7x and `routine`. `data-ram.dbr` is 1 GiB, for stages 6a and 6b, whose Data lives in RAM: NativeRamBlock keeps the
  writes of a disk of at most 2 GiB in kernel memory, one page per written block for the whole boot, and a larger disk
  takes writes only through the store. At those two stages the kernel runs in 6 GiB, and swap lands on Data too, so the
  RAM seed is 1 GiB, a sixth of that: a full Data volume reads as out of space rather than out of memory. UniXNU's
  `make-macos-data-seed.py` and `seed-data-grow.py` take 3 GiB at least, and `patches/unixnu/seed-floor-1gib.patch`
  lowers both to 1 GiB for the run. `data.dbr` holds one administrator account, `seilent`, with automatic login, Setup
  Assistant marked done, English as the language, Japan as the region, the Asia/Tokyo time zone, the display scale job
  and the test script's job (USB console). `patches/unixnu/seed-desktop.patch` adds the language, region, time zone and
  file options to `make-macos-data-seed.py`. The run makes a new random password each time and passes it to the builder
  on standard input. The password is only in `account.json.age`, encrypted like the seeds, and, as macOS stores it for
  automatic login, in `data.dbr`. `data-ram.dbr` holds no account and no automatic login.
  `scripts/check-tb321fu-seed.py` mounts each seed read only. Without `--account` the check refuses an account, a home,
  automatic login, `kcpassword`, `.AppleSetupDone` and `com.apple.SetupAssistant.managed.plist`. With `--account` the
  check requires exactly that account with its groups, home, password hash, automatic login, region, scale job and test
  script job. The report then also gives the mode, owner and link target of each path checked. Before the seeds are
  built, the run applies the DarwinBoot patches to a copy and runs two of its host cases, the place of the window and
  the table of free memory outside it. `scripts/seed-cases/run.py` runs the check over seeds with one fault each, and
  `scripts/scan-tb321fu-seed.py` stops the run before the builder's output or a report with the password or its hash is
  printed. The run refuses a seed of any other size. `system-tools.json` records `/usr/bin/caffeinate` of the IPSW's OS
  image, which the awake job runs (USB console): its mode, size, sha256 and slices, and the size, sha256 and CDHash of
  its arm64e slice. The run stops when the file is no executable with an arm64e slice, or when that slice has no one
  SHA-256 CodeDirectory.
- `launchd`: `/sbin/launchd` of the IPSW's OS image, and `launchd-plists.json`, every property list in a section of its
  Mach-O file with the segment, section, file offset and sha256 of each, and `launchd-extra.tar`,
  `/usr/libexec/applekeystored` with every file named after it in `/System/Library/Sandbox/Profiles` and
  `/usr/share/sandbox`. The machine that builds the boot images reads launchd's boot tasks from them. The log shows only
  the number of lists, tasks and extra files and the sha256 of the files.
- `trustcache`: `trustcache.bin`, the static, system and app trust caches of the IPSW in one bundle, then one module
  with the CDHashes of UniXNU's `apfs_boot_util` (Kernel) and of the Metal bundle's executable. `stress` is the stress
  program of the kept store's job (USB console) and `load` the load program of stage 7y-load, and that module holds
  their CDHashes too. `built` and `built-arm64e` are one small program for each of the two architectures, signed by the
  linker alone, and are in no trust cache. The IPSW modules stay byte for byte, and `ipsw-trustcache.bin.json` describes
  them. `boot-shims.bin` is the GPU addon that carries the tool as `bootshim/apfs_boot_util`, the log stream job and the
  awake job (USB console). The run builds the tool with UniXNU's `build_boot_shims` the stress program from
  `package/stress/stress.c` and the others from `package/load`, signs the stress and the load program ad hoc with 4 KiB
  pages, and appends the four CDHashes with UniXNU's `trust-append-module.py`. It also runs a build of the stress
  program for the runner's own Mac, with one and with four of its 16 KiB pages at once, and one for Intel Macs, which
  has pages of 4 KiB under Rosetta as programs have on the tablet. Each runs for 12 s, where every error count has to be
  0, and for 3 s, or 12 s under Rosetta, with its pages left writable, where it has to find late writes. Under Rosetta
  the locks and the queues may finish no round and may be stopped, since they gave no result there in 5 s on 2026-12-30.
  A build of the load program for the runner's Mac has to give the first two sums of each kind in
  `package/load/sums.txt`, to end a run of 40 s without an error, and to report wrong sums with a changed table. The run
  stops when the CDHash `codesign` reports for the tool or the Metal bundle differs from the one
  `check-tb321fu-payload.py` computes from the CodeDirectory, when that check refuses the addon with both jobs and the
  bundle, or when it takes an addon without the property lists, with the log stream job's at mode 755, without the awake
  job's, or with the awake job's at mode 755. `boot-shims.json` holds the four CDHashes, the tool's size and the sha256
  of the tool, the stress and load programs, the two small ones, the addon and both bundles. `metal-bundle.tar` holds
  `NativeAdrenoMetal.bundle`, the Metal driver of UniXNU/NativeMetal at its `upstream.toml` pin with the five patches of
  `patches/nativemetal`. The fourth makes the driver answer that it has no 10 bit XR formats when the kernel's arguments
  hold `tb321fu-xr10=0`, and logs that answer in WindowServer with its regular counters. The fifth, with
  `tb321fu-measure=1`, makes the driver log what its threads spend: after every 32 command buffers of a thread a
  `nmv2-cost` line with the count, the wall time and the thread's CPU time of its memory imports, copies by the CPU into
  textures, new buffers, staged uniform buffers and shadow surfaces, and commits, and in three of every 256 command
  buffers a `nmv2-pass` line for up to four render passes with their size, format, load and store action, draws and
  label. With `tb321fu-measure=2` it logs none of these, but a `nmv2-slow` line for each command buffer that ended more
  than 30 ms after its commit, or after the process's last one ended when that was later: that time, the uptime it
  counts from, the fence, the draws, the dispatches and the grid of one of them, and the size, format, load action,
  draws and label of its render passes, 383 characters at most. Work of a blit encoder is not in the line. The fence is
  the one in the kernel's `metal long job` lines. The run builds Mesa's shader compiler at UniXNU's pin with UniXNU's
  patches, the driver's Rust part with Rust 1.98.0 for arm64e and its Objective-C++ part, and links them against the
  SDK's frameworks. IOGPU is linked weakly, from the SDK's stub, or from a stub the run writes with IOGPU's install name
  and the names the link needs, and the run stops when one of those names is not IOGPU's. The bundle is signed ad hoc
  with 4 KiB pages. `metal-bundle.json` holds its CDHash, the executable's size and sha256, and the IOGPU stub the link
  took.

The build logs go up in the clear as `kernel-logs`.

Actions > userdata builds the root image for `userdata` with `unixnu build userdata`. `userdata-root.img` holds the OS,
SystemOS and App disk images of the IPSW, byte for byte, behind UniXNU's `SHNGROOT` manifest, then one table per disk
image: `OS.vroot`, `SystemOS.vroot` and `App.vroot`, the SHA-256 of every 4 KiB block. ShengUfs, the UFS driver pinned
in `feeds.toml`, checks every block it reads against its table. `userdata-root.json` lists the offsets, sizes and hashes
of all six. The Data volume is the Data seed's.

`scripts/make-tb321fu-root-tables.py` makes the tables before the build. It reads each disk image the way the build
does, writes no copy of it, and checks each table against the signed header in `scripts/policies/26C5035r`.
`scripts/check-tb321fu-userdata.py` checks the manifest, every disk image and every table against the image, its
report and those headers, and mounts each disk image read only to refuse an account, a home, automatic login,
`kcpassword` and the Setup Assistant markers. The report goes up in the clear as `userdata-report`. When the run's
`upload` input is set, `userdata-root` holds `userdata-root.img.age` and `userdata-root.json`. Both are kept 3 days.

The run's `sign` input signs the three headers with a key the run makes and drops. After the build each disk image is
copied out of the image one at a time, checked against its whole signed table by VerifiedRoot's C verifier, and
removed. `root-policies` holds each header, its verification record and the public key, and the run refuses to upload
any other file or a private key. The record leaves out the key's sha256: every check reads it from the key file and
compares it with the one the header signs. These files go in `scripts/policies/26C5035r`. Signing again changes the
headers and the key, never the image.

## Kernel

`patches/xnu-12377/series` runs after UniXNU's series and the SoC patches. `tb321fu-uefi-watchdog.patch` is the kernel
half of the dead man. With `uefi-watchdog=1` and `autoreset=` the kernel pings the armed hypervisor watchdog once while
its tunables load, then takes it over at EARLY_BOOT: a kernel thread pings it every 10 s and stops `autoreset=` seconds
after the takeover, and the bite 20 to 30 s later lands in fastboot. Without `autoreset=`, or with one outside 1 to
2400 s, it takes nothing over and the bite comes within 30 s. `uefi-watchdog-hang=` stops the pings at the given second
and masks interrupts in that thread a second later, a hang for the watchdog to end. The takeover, the pings of the first
minute and one a minute after it, and the deadline or the hang each print a `tb321fu watchdog:` line on the console.

`tb321fu-hold.patch` is for a system that stays on. With `tb321fu-hold=1` the same thread also looks after the tablet
every 2 s, and `autoreset=0` means no deadline. When 10 s have passed since the first of an unbroken run of readings of
100 degrees or more on a CPU or GPU sensor, the thread restarts the tablet the way a held power key does: it writes the
file systems back and asks for a restart, and resets the tablet when that takes over 12 s. A reading below 100 starts
the 10 s again, and so does a read with no valid sensor. With one group alone valid, that group counts. After a reading
of 100 or more the thread looks again 1 s later in place of 2. The pings stop, and the watchdog bites, when a sensor
reads 110 degrees or more twice in a row, when either group has had no valid sensor for a minute, when a shutdown takes
longer than 120 s, when XNU begins to stop cores for a sleep, when three pings in a row are refused, when a marked
hardware access has not ended after 10 s, or, without a deadline, when user space gives no sign of life: no first one
within 900 s, or none for 600 s. `osfmk/arm64/tb321fu_hold.h` holds these rules, and `scripts/ufs-cases/Hold.cpp` runs
them at every build. `tb321fu_access_open` sets that mark and holds the thread on its core, `tb321fu_access_close`
clears it, and one thread at a time uses them, that of `package/wifi/Wifi.cpp`, `Pcie.cpp` and `Msi.cpp` or, while the
Wi-Fi driver runs, one of its two threads under their lock (below): an access that never returns may stop only its own
core, which nothing else here would notice. A `tb321fu watchdog: no pings:` line names the reason, and a heat stop then
panics, which stops every core. When the watchdog cannot be taken over, the kernel resets at once.
`tb321fu-heat-test=<s>` takes 100 degrees off the restart's limit from that second on, so the restart comes 10 s later.
With `tb321fu-hold=1` `osfmk/arm64/tb321fu_power.c` also gives XNU a restart and a power off, PSCI SYSTEM_RESET and
SYSTEM_OFF: it waits for the log on Data, 5 s at most, stops the other cores and makes the call. The call's number is in
the `tb321fu power:` line before that wait, so the log holds it. In a panic it does nothing, so the panel keeps the
kernel's text until the bite, or its last picture with `-noprogress`. The log window keeps the panic's text either way
(below). The sign of life comes from a second kernel thread, `package/Beat.c`, which starts right after the Data mount.
At once and then every minute it writes the time into `/private/var/db/tb321fu-time` on Data and waits for the medium,
then counts a sign of life when a process named WindowServer has the process id of a minute ago. A write that does not
come back, a missing WindowServer and one that restarts within about a minute each time therefore end the pings. A
WindowServer that hangs but lives does not, nor one that restarts more slowly, nor a system that can start no new
process while WindowServer lives. `kern.tb321fu_beat` reads the count. The thread ends when a shutdown begins. macOS's
clock starts at the kernel's build time in every boot, so with `tb321fu-hold=1` `package/KeptClock.c` sets it right
after the Data mount. The PMK8550's RTC counts seconds, and Linux keeps the time at which it was zero in the last four
bytes of a PMIC memory, the cell `rtc-offset@bc`. With an offset there the clock is set to their sum. The sum is not
taken when it is earlier than a day before the kernel's build, more than ten years after that, or over an hour behind
the kept file, so a date set by hand further ahead in macOS stays. Without a sum the clock is set to 240 s after the
time in the first line of the kept file, when that is later, and a missing or odd file changes nothing. A `tb321fu rtc:`
line gives the counter, the offset and `taken`, `not taken`, `no offset` or `refused (<reason>)`. The kernel only reads
both, so a time set in macOS stays in the kept file alone.

With `tb321fu-hold=1` and the watchdog a hold of the power key for 2 s restarts the tablet, from a kernel thread of its
own, so neither the touch panel nor WindowServer has to work. `package/PowerKey.c` reads the PMK8550's power on
peripheral over the PMIC bus every 100 ms, the status bit alone, and writes nothing there. It refuses a peripheral of
another subtype. A key held since the start counts only after a release. The kernel then starts to sync Data, waits 5 s
at most for that, and restarts as `reboot` does: it ends the processes, unmounts Data and calls the restart above. When
that has not come after 12 s, the thread makes the call itself, without the unmount. A shorter press does nothing but
print its length, since what macOS does with a power key here is not known. `package/PowerKey.h` holds the rule, and
`scripts/ufs-cases/PowerKey.cpp` runs it at every build. Each step prints a `tb321fu key:` line.

The kernel's own `__DATA` lies between the start of the collection's `__DATA` and the first kept kext's, and has
2,637,824 bytes there. XnuPrelink stops when it needs more. So a table or buffer of over 16 KiB is no static array: a
`STARTUP` function allocates it before IOKit starts to match, with `Z_NOPAGEWAIT`, and only with the argument that needs
it when there is one. The mark and note rows of the log, the list of the `waits` notes and the tables of the initproc
and crash traces are made this way, since nothing writes to them before that. Without memory for them the kernel prints
`tb321fu tables: no memory` and runs on: marks and notes are then in the kernel log alone, and `kern.tb321fu_note`
answers `ENOMEM`. The USB console's ring, the panic text and the storage driver's buffer stay static, since they are
used before that or in a panic. The kernel check prints the bytes left behind each of the kernel's segments and refuses
a kernel with fewer than 32 KiB behind `__DATA`.

`tb321fu-prelink-text-hint.patch` maps the kernel's `__TEXT` without the contiguous hint when it overlaps
`__PRELINK_TEXT`: `arm_vm_prot_finalize` maps all of `__PRELINK_TEXT` again, unhinted, on live tables.

`tb321fu-cpu-start-ttep.patch` cleans `cpu_ttep` to memory in `cpu_start` before each core starts: the core loads its
kernel page table from it with the MMU off, and the boot core wrote it with the caches on.

`sheng-user-va-47bit.patch` gives user address spaces 47 bits. The 4 KiB kernel of UniXNU's BCM2837 target maps 38
bits with TTBR0, and the macOS user address space reaches 0x7FFFFE000000 (`macos-user-address-space.patch`), so a user
mapping above 256 GiB passed the VM and panicked at its first fault. User pmaps take a four-level 4 KiB layout with
T0SZ 17. Each core sets that TCR once it runs at kernel addresses, with TTBR0 walks off until TTBR0 holds the empty
table or a user table, and TTBR1 keeps the kernel's 38 bits. The PAC error code match of EnhancedPAC2 cores takes the
same range. The patch is the `T0SZ_USER` hunks of UniXNU-sheng's iPadOS bring-up patch for `proc_reg.h`,
`arm_init.c`, `start.s`, `pmap.c`, `pmap.h`, `pmap_pt_geometry.h`, `arm_vm_init.c`, `vm_param.h` and `sleh.c`,
without sheng's comments and none of its other hunks.

`tb321fu-user-va-width.patch` gives user space the same width: `machdep.virtual_address_size` reports 47, which user
code reads to build its pointer masks, and `gT0Sz` holds 17.

`tb321fu-usb-console.patch` puts the kernel console on the USB cable as a CDC ACM serial port when the boot arguments
carry `usb-console=1`. Every byte `console_write` and `console_write_unbuffered` take goes into a 512 KiB ring, from the
first line and with the screen muted too. The ring keeps the first 512 KiB not yet sent and counts the bytes past it as
dropped. At EARLY_BOOT the kernel reads the USB30_PRIM power and clocks and the DWC3 core, and leaves the controller
alone when the firmware left it off, collapsing or out of device mode. It turns on no rail, clock, PHY or repeater. It
halts and resets the DWC3 device side, then routes stream 0x40 through the SMMU: a stream group that bypasses it or
reaches a VA64 context bank with translation off is kept, and otherwise the stream's exact group, or the highest free
one, is pointed at the last context bank, set to VA64 with translation off, as Linux and the SM8650 ports do where the
hypervisor stores a bypass group as a fault. Every register access is a single `ldr` or `str` with no writeback, which
the hypervisor that traps the SMMU registers can emulate. Then it arms the device side as `1209:0001`, serial
`TB321FUXNU1`, and the boot goes on. A kernel thread connects it at high speed, answers every 1 ms and sends the ring
once a reader has held the port open for 50 ms. No bulk OUT transfer is armed, so nothing a reader writes reaches the
kernel. A panic sends the rest of the ring for up to 12 s at each of its two drains, before the system resets or stops;
with no reader the watchdog bite can cut the second. Each step prints a `tb321fu usb:` line, a refusal included. The
thread prints its counters every 10 s for a minute, then every minute, and with them the running cores as a `tb321fu
cpus:` line, a refused console included. The counters end with the SMMU's global and bank fault status. ShengUfs
programs the same SMMU, so with `native-ufs-root` or `native-ufs-probe` set the thread reads no SMMU register there,
and the line ends `smmu not read beside storage`.

`configs/tb321fu_macos_defconfig` turns on UniXNU's owner root chain, as UniXNU-sheng does for macOS 27.3. The
kernel accepts a root that the owner signed policies authenticate, mounts the SystemOS cryptex as a union over `/`
and starts dyld from its cache, publishes the boot manifest, and mounts the Data volume from the Data seed on
NativeRamBlock. `-DXNU_TB321FU_OWNER_ROOT=1` in `CONFIG_XNU_EXTRA_CFLAGS`, beside the build's default warning flags,
turns on the owner check of an authenticated open, which `tb321fu-owner-root-open-gate.patch` keeps out of a kernel
without that chain.

`tb321fu-source-storage-start.patch` calls `native_source_storage_start` right after `vfsinit`, then
`native_key_store_start` (below). Both are in the source storage archive that `scripts/build-tb321fu-source-storage.py`
builds into the kernel. `native_source_storage_start` returns at once when none of `native-ufs-probe`, `native-ufs-root`
and `native-source-storage` is set. The function starts ShengUfs, the UFS driver of `feeds.toml`, for `native-ufs-probe`
of 2, 7, 10 or 11 alone, or for `native-ufs-root=1` and `native-source-storage=1` together. Any other value or mix stops
the boot with a panic that names it, and so does `sheng-wifi`, `sheng-dpu` or `sheng-dpu-scanout` beside them. Before
the driver starts it loads IOStorageFamily, checks that the loaded `IOBlockStorageDevice` has the size of the one it
compiled, and registers its classes below it, which prints a `SourceStorage: classes registered` line. For the root it
first opens the root policies DarwinBoot hands over with the public key it compiled and loads APFS. After the driver it
starts NativeRamBlock on the Data seed and prints `SourceStorage: Data disk started`, and a root boot without a seed
stops with a panic.

With `sheng-log=1` the root also starts the log writer of `package/BootLog.c` in the window ShengUfs opens over the last
32 MiB of `userdata`. Until the driver has read the root layout it waits, with one `tb321fu log: waiting for the root
layout` line. Any other refusal of the window stops it with `tb321fu log: window refused: <reason>`. Before its first
write it refuses a window other than 8192 blocks and a GPT check other than 0 (`package/BootLogOpen.h`), with `tb321fu
log: not started, <reason>`. Every 2 s it writes a text slot, one block of 1024 in turn, the kernel message buffer, then
the version 2 `SHLOG001` header that MicroOS's `microos-unixnu-log` reads. The header counts the message bytes of a
round only when their write succeeded. A slot holds the uptime and the root window reads, and once NativeRamBlock has
tried the store, its `D st=` row. Once the touch controller has sent a frame or a contact went to macOS, a `[touch]` row
gives the frames, those with a good finger state, those of a reset, the contacts, the firmware reloads and failed
reloads since the boot, and the result of the touch reset test. Once the sensors have been read, the `[heat]` row gives
the last CPU and GPU reading, the highest reading since the boot in tenths of a degree (`most`), the core or the GPU
sensor it came from (`of`), its second (`at`) and the seconds of the longest run at 100 degrees or more (`over`). With
`tb321fu-load=1` a `[clock]` row gives for each of the four clock domains the clock the hardware runs and the clock
asked for, and the clock of the L3 cache (Kernel), in MHz. `at` counts from the zero of the chip's counter, like the
times in the kernel log, while the slot's `t=` counts from the start of the log. Once a frame has been shown, the
`[show]` row gives the totals since the boot: the frames, those that came 17 to 200 ms after the last one (`late`) and
34 to 200 ms (`slow`), the time from a frame's acceptance to its copy (`wait`), the time of its copy (`copy`), and the
CPU time of WindowServer's swap thread. The two `[start]` rows show what WindowServer's swap thread waited for between
two frames, `late=0` for frames up to 25 ms after the last one and `late=1` for those 25 to 100 ms after it.
`patches/xnu-12377/tb321fu-swap-wake.patch` keeps the longest sleep of that thread since the last frame and the thread
that ended it, and sums all its sleeps by that thread. `frames` counts the frames with such a sleep. A row gives the
number and the summed time of these sleeps by what ended them: the copier, another kernel thread (timers and the display
tick included), a WindowServer thread, a thread of another process or an interrupt. `tick` counts the sleeps that ended
within 0.5 ms of a display tick and `shown` those that ended within 0.5 ms of the end of a copy. `grid` counts those
that ended a multiple of 1/60 s after the previous frame's sleep ended, within 0.5 ms. About 6 percent do so by chance.
`queued` counts the frames with 0, 1, 2 and more earlier frames not yet on the panel when the sleep ended. `off` is the
whole time the thread did not run, and `after` the time from the end of the sleep to the frame, with later waits.
`ticks` is the number of display ticks since the boot. The `[mark]` rows repeat what the last marks of the test script
counted, and `[note]` rows the voltages of the CPU clocks and what the log stream job and the kept store's job noted
(below). The difference of two slots is what happened between them, over the last 34 minutes. The writer reads the GPT
back every 30 rounds and stops for good with a `tb321fu log:` line when the GPT changed or after 3 write errors in a
row.

The message buffer keeps the last 128 KiB of the kernel log. The first 64 KiB stay in the window's last 16 blocks. The
writer copies them every round until they are full, and stops with one `tb321fu log:` line when the buffer has wrapped
before that or a write fails, while the log goes on. The block before them, 8175, holds the text `TBHEAD01`, this boot's
id (64 bits), the bytes kept and 1 once all 64 KiB are there (32 bits each, little endian). The id tells them from an
earlier boot's.

A panic writes its text to the window too. The device tree names no memory for XNU's panic log, so
`patches/xnu-12377/tb321fu-panic-log.patch` gives it 128 KiB of the kernel's own and calls `boot_log_panic` twice: with
the panic's message alone, before XNU collects anything else, and once the registers, the backtrace and the kext list
are there. Each call writes the first 64 KiB of the panic log to blocks 8159 to 8174 and then block 8158, with the text
`TBPANIC1`, this boot's id (64 bits), the bytes and the seconds since the log began (32 bits each). The message buffer
and the header follow, so the last lines before the panic are kept as well. The text stays until the next panic, over
later boots too. The window gets no text from a panic before the log began, after it stopped, or with a UFS host that
has failed.

The kernel log after those first 64 KiB is kept too, up to 110 s of uptime and up to 1 MiB of it. The writer adds the
new lines of the message buffer to blocks 7902 to 8157 at every round and then writes block 7901, with the text
`TBSPAN01`, this boot's id, the bytes kept and the uptime in seconds (32 bits each). When a write fails, the part ends
early with a `tb321fu log:` line. When more than 128 KiB arrives between two rounds, the older lines are missing. When
the buffer has wrapped before the first 64 KiB were kept, the part starts with the oldest line in it.

The blocks between the slots and block 7901 hold pictures of the panel memory. `package/Picture.c` reads the framebuffer
through the display's own mapping, 8 bytes a load, averages 2 by 2 pixels to 800x1280 in 16 bits and packs them with the
kernel's `deflate`. The log's thread writes the packed pixels first and then, in the block before them, a record with
this boot's id, the size and the CRC-32 (`package/PictureRecord.h`). With `fb-turn` the picture is turned back, so it is
1280x800 and upright. A picture that a copy to the framebuffer overlapped is read once more, and is marked torn when
that happens again. Each picture prints a `tb321fu picture:` line. A picture that cannot be written says why and does
not stop the log. `scripts/read-tb321fu-pictures.py log.bin <directory>` writes the pictures of the last boot as PNG
files from the `log.bin` that `microos-unixnu-log read` makes, and refuses one with a wrong CRC. It also writes the
kernel log's first lines to `head.txt`, those after them to `middle.txt` and a panic's text to `panic.txt`, without its
ECID line, and says whether the panic is of this boot. The pictures show what was copied to the framebuffer and not the
light of the panel.

`log.bin` holds these pictures unencrypted, those of earlier boots included, until later ones overwrite them. They show
the desktop and the account's name, so do not publish `log.bin`, `head.txt`, `middle.txt`, `panic.txt` or the PNG files.

`tb321fu-boot-watchdog-policy.patch` calls `sheng_boot_watchdog_policy` of `package/BootWatchdogPolicy.c` in
`load_init_program` after the Data mount. That function sets the clock and starts the beat thread. The list of jobs that
are off, launchd's `disabled.plist`, belongs to macOS: no part of the port writes it. With System Integrity Protection
on, as here, launchd drops an entry for most of Apple's own jobs, so `launchctl disable` does not keep those off.
macOS's `watchdogd` is loaded and never runs here, since launchd starts it for an `IOWatchdog` in the registry and there
is none (read on the tablet, 2027-01-02). The kernel's own watchdog thread is not touched.

With `offline-key-events=1`, `native_key_store_start` of `package/KeyStore.cpp` registers the `AppleKeyStore` class of
UniXNU's AppleKeyStoreState component, starts one on IOResources and prints an `AppleKeyStore: service started` line,
which says whether the user client is on. launchd looks the service up before its first boot task, and without it prints
`failed to find AppleKeyStore service` (stage 6c-first image 1f0035fa, 2026-12-10, +90.187 s on the console). With
`aks=1` the service opens a user client that answers libaks's key store state queries: no keybag, no passcode, nothing
locked. It wraps keys in software, keyed from `/chosen` `unique-chip-id`, so it is no hardware data protection. The
first user client prints an `AppleKeyStore:` line. A refused call prints one with its selector, its result and the
process that made it, once for each selector and process name and 64 times a boot at most. The class already registered,
or a registration or start that fails, stops the boot with an `AppleKeyStore:` panic. Without `offline-key-events=1`
nothing starts. The archive takes the component's `NativeKeyStoreEvents.o` with its kernel start initializer removed, so
the class registers only there, and the build refuses the object as built.

With `initproc-trace=1`, `tb321fu-initproc-trace.patch` has `proc_handle_critical_exit` call `native_initproc_trace` of
`package/InitprocTrace.c` when launchd dies by a signal, before the core file and the panic. With `crash-trace=1`, the
same patch has `proc_prepareexit` call `native_crash_exit_trace` when a process dies by a signal that makes a core,
before the crash notification and the core file, and it traces the first such exit of a process named `WindowServer`,
once per boot. Each trace prints lines that start with its argument's name, `initproc-trace:` or `crash-trace:`, with
the exiting thread's pc, lr, fp and sp, dyld's image count, the shared cache base and slide, and the main image. Then it
walks the frame pointer chain for up to 32 frames. lr and each frame's return address print as the call site, 4 bytes
before it, as `<offset> in <image path>` through dyld's image list, as `cache + <offset>` from the shared cache base
inside the shared region, or as `unresolved`. The first 8 images it cannot read print their own skipped lines, and one
line counts the rest. It reads at most 1024 entries of the list, and prints the main image only when the first entry
reads. Then it prints the `message` and `message2` of every loaded image's `__crash_info`, which `abort` callers such as
`__assert_rtn` set. It runs only in the exiting process's own thread, one trace at a time (the other prints one line and
returns), pointers lose their top 17 bits, every read is a checked `copyin`, control characters print as spaces, and a
line longer than the console keeps goes on in `initproc-trace+` or `crash-trace+` lines. Without the trace, the stage
7c-first boot of 2026-12-10 (image ed462439) ended with launchd's
`exit reason namespace 2 subcode 0x6, description none` and no line saying why. With it (image 28da81cb), the trace
printed libsystem_c's `__crash_info` message
`lockdown_mode.c:os_lockdown_mode_enabled_block_invoke:47: No such file or directory`, and its frames went back to
launchd's call to `os_lockdown_mode_enabled` at offset `0x1f25c`. At the stage 7g-first boot of 2026-12-10 (boot image
sha256 46730694) WindowServer died by `SIGABRT` ten times with no line saying why.

With `crash-trace=1`, `tb321fu-failed-calls.patch` also has the kernel keep the failed calls of `usermanagerd` in
`package/CallTrace.c`: up to 256 system calls that return an error, each with its number, the error and three arguments,
for `persona` with an info its operation, the version over the type of the info, and the id, and up to 256 file lookups
that fail, each with the last 96 characters of its path. For each process a call with the same number, error and first
two arguments is kept once, and so is a lookup with the same error and path. Calls that wait and end in another place of
the kernel, and Mach calls, are not kept. When a `usermanagerd` ends by a signal that makes no core, as at a shutdown,
the kernel prints them all as `call-trace:` lines, so they are in the last part of the kernel log. Up to 2026-12-29
`usermanagerd` aborted at each login with `_gPersonaManager != nil`, five times, and the login waited 20 s for it: it
skips its setup when the device tree calls the storage ephemeral, as this port's did (Payload).

`tb321fu-exit-note.patch` gives `package/CallTrace.c` every process that ends. It notes the first ten that the kernel
killed for memory, those killed as idle left out, and the first eight ends of WindowServer, loginwindow and logind,
whatever ended them: `ended at <n> s: <name> <pid>, status <n>, reason <n> code <n>, band <n>`. The status is that of
`wait`, 0x9 for SIGKILL. Reason 1 has the `JETSAM_REASON` number of XNU's `sys/kern_memorystatus.h` as its code: 1 to 17
for memory, except 3 for vnodes, and 100 for a limit of CPU time. Reason 2 is a signal with its number as the code, and
0 none. The band is the priority in which XNU looks for a process to kill. The kernel writes these notes itself, so they
are there when the job of the notes was killed too. Past the 180th note they are only in the kernel log. In the first
start with the load and 8 GiB (2026-12-31) WindowServer, loginwindow and that job ended in the part with large
processes, no record says why, and loginwindow did not come back. In 27.3's code `logind` starts loginwindow. When
loginwindow ends, `logind` starts it again, with no second try when that start fails. When `logind` itself ends, launchd
starts it again, and the file `/var/run/com.apple.logind.didRunThisBoot` tells it that this is not the first start of
the boot: it then waits for the loginwindow processes that still run and starts no new one, even when none runs. When
both end together, no login window comes back. My guess is that this happened in that start: the log does not show
whether `logind` ended. `tb321fu-no-jetsam.patch` takes away the memory kills that are the likely cause.

macOS also takes some reports from a process that lives on: XNU copies the process, which stops only for the copy, and
hands the copy to `ReportCrash`. `tb321fu-corpse-cause.patch` prints a `tb321fu corpse:` line before each try, also one
XNU then refuses, with the process, the exception (11 for a memory limit, 12 for a guard, a rejected system call or a
fault the program reports itself), its two codes and the text the program gave. The codes are laid out in XNU's
`osfmk/kern/exc_resource.h` and `exc_guard.h`.

`tb321fu-repeat-tlbi.patch` works around erratum 4118414 of the Cortex-X4, which is core 7. Linux lists all versions of
that core and says that a broadcast TLB flush may not complete some memory accesses on it. My reading is that a late
write can then still reach a page XNU has already copied, freed or given to another process. Linux ends each such flush
with a second TLBI and DSB (`ARM64_WORKAROUND_REPEAT_TLBI_SYNC`), and the patch does the same in `sync_tlb_flush`, with
which XNU ends its broadcast flushes on every core. `tb321fu-repeat-tlbi=0` leaves the second TLBI and DSB out for a
whole boot, and `kern.tb321fu_repeat_tlbi` reads 1 or 0. With `tb321fu-stress=1` or `tb321fu-load=1`, root can keep the
calling thread on one core by writing the core's number to `kern.tb321fu_bind` (`tb321fu-core-bind.patch`), for the
stress and the load program of the kept store's job (USB console).

`tb321fu-store-bypass.patch` lets programs read memory ahead of older stores whose address is not known yet. That is a
setting of each thread, SSBS. XNU starts user threads with it only on machines whose header sets `HAS_ARM_FEAT_SSBS2`:
H13, H14 and H15, the M1 to M3 families, and Apple's virtual machines. UniXNU's `BCM2837.h` does not set it, so all
programs ran without, and in a loop that stores to an address it has just read, each cache miss could hold up the next.
The patch gives the user threads of this machine the same start value, which Linux gives to programs too. The kernel's
own value is off, as in Linux: its start code writes fc54793d to `SCTLR_EL1`, and bit 44 there is the value each
exception starts the kernel with. Apple's `proc_reg.h` sets that bit for its processors with ARMv8.5. With
`tb321fu-kernel-bypass=1` `tb321fu-kernel-bypass.patch` sets it here too, and the running value of the `SSBS` register
with it. Each core does so early in the C code that follows its start code: the core that starts first in `arm_init`,
the others and any core that wakes from sleep in `arm_init_cpu`, a core that comes back from idle through a reset in
`arm_init_idle_cpu`. The note `kernel store bypass on, set on cores ff` names the cores that read both back. No start
with it is recorded yet. Arm's errata 3456091 of the Cortex-A720 and 3194386 of the X4 say that a write of 0 to the
`SSBS` register can take effect late, and Linux puts a barrier behind its own writes (`ARM64_ERRATUM_3194386`). The
patches add no write of 0: a program gets its value by the return from an exception, and the kernel its own by the
exception. With the value on, a program gives up the processor's protection against Spectre variant 4 inside itself, as
on those Macs and in Linux. With `tb321fu-kernel-bypass=1` the kernel gives it up as well, which Linux does not. A
program can read and change its own value in the `SSBS` register. In MicroOS on this tablet the load program (USB
console) made 130 of its large units a minute with the value on and 88 with it off (2026-12-31).

`kqueue-wl-discover-only.patch` of UniXNU handles a request that macOS 27.3's libdispatch sends and XNU 12377 does not
know. A thread that waits in `dispatch_sync` for a queue with a target queue tells the kernel which thread holds the
first queue, with bit 9 of `fflags` set in an `EVFILT_WORKLOOP` event. XNU 12377 takes that for a wakeup. If the holder
waits for the target queue, its wait ends too early, and if it does not wait yet, its next wait there ends at once. Two
blocks of one serial queue can then run at the same time. With the patch the request only names the owner for priority
inheritance, wakes no thread and leaves no event behind. `tb321fu-discover-owner.patch` makes sure that the next
ordinary request that names an owner confirms or replaces this one. The next request for a thread clears it, even when
nothing else changes, and so does the owner's own wait for that queue. A wrong owner left behind would keep the kernel
from starting a thread for the queue.

`pipe2-return-values.patch` is UniXNU's fix of its own `pipe2`, a system call macOS 27 adds. macOS's `pipe2` writes the
two values the call returns over the two file descriptors the kernel has stored. The kernel returned 0 twice, so every
program got its standard input as both ends of the pipe, and the real pipe stayed open. The kernel now returns the two
descriptors.

`shared-region-neighbour-retry.patch` is an open pull request of UniXNU (448). The shared cache of macOS 27.3 is
relocated in pages of 16 KiB, and this kernel pages in 4 KiB, so for some pages the kernel first reads earlier 4 KiB
parts of the same 16 KiB. When a signal interrupted that read, the kernel took it for a bad page and the program got a
memory error. With the patch the program's access is tried again. The pull request shows it with injected faults, not
with a crash on a device. The kept store's job notes `vm.shared_region_pager_slid` and
`vm.shared_region_pager_slid_error`, the 4 KiB pages relocated, repeats included, and the failures since the boot, at
110, 180 and 430 s of uptime. A failure without the patch can be such a read, and one with it is another fault.

UniXNU mounts the SystemOS volume over `/`, and XNU then releases the first root directory twice, though it holds one
count for it. The directory is then one count short while SystemOS covers it, and UniXNU saw a panic from that at a
shutdown. This build keeps both volumes mounted at a shutdown (`macos-union-shutdown.patch` of the profile).
`rootvnode-union-refcount.patch` of UniXNU takes a second count before the mount.

UniXNU's seed script makes `/Library/Apple` on Data a link to the folder of that name in the OS image's template for
Data, since the seed travels in the payload. Apple's installer writes the receipts of some packages below that folder.
On 2026-12-31 it put the files of Xcode's `XcodeSystemResources.pkg` in place and then failed at the receipt, since the
OS image is read only. `macos-materialize-library-apple.patch` of UniXNU makes the link a real folder before launchd
starts, once for each Data. It has not run on the tablet yet. The kernel copies the template's folder to `Apple.copy`
beside the link and syncs each file. Files, folders and symbolic links keep owner, mode and the restricted flag, not
their times, access lists and extended attributes. The folder itself keeps `com.apple.rootless`. Then one rename swaps
the two names, and the link is removed. A start that ends during the copy leaves the link in place, and the next start
removes the unfinished copy and begins again. A start that ends right after the swap leaves the link as `Apple.copy`,
and the next one removes it. An error, such as a full Data, does not stop the start: the link normally stays, and the
next start tries again. The kernel prints `materialize-library-apple: err=<error> dirs=<folders>` after each try and
nothing when the folder is real. A newer OS image does not refresh a folder that was copied before. With
`materialize-library-apple=0` the kernel does not look at it.

On a Mac `/` and Data share one APFS container, and both report its size and free space. Here `/` is the SystemOS image
with a container of its own and 145 MB free. On 2026-12-31 `xcodebuild -runFirstLaunch` was refused for lack of space on
`/`, with 225 GiB free on Data. `tb321fu-root-free-space.patch` changes `vfs_getattr`, from which `statfs`, `statvfs`,
`getfsstat`, `getattrlist` and the `vfs` sysctls get these numbers. With `MNT_NOWAIT` two of them return the last ones
read. For the read only union at `/` the size, the free and the available blocks are those of the volume mounted at
`/System/Volumes/Data`. What `/` uses itself, its file counts, name and device id stay its own. With no Data mounted, or
while Data is being unmounted, `/` reports its own numbers. When Data's file system returns an error or leaves one of
the numbers out, the call for `/` fails, and `getfsstat` leaves `/` out. A check for a macOS update may find enough
space on `/` with the change, so the five update settings have to stay off (USB console). With `tb321fu-root-space=0`
`/` reports its own numbers. Not run on the tablet yet.

Some of Apple's packages name `/Library/Apple/` as their place on a system whose `/` and Data are one APFS volume group,
and are put below `/` otherwise. PackageKit asks IASUtilitiesCore, which wants three things of the volume of the target
in the IORegistry: a `RoleValue`, a `VolGroupUUID`, and below the same `AppleAPFSContainer` a second volume with the
same `VolGroupUUID` and the other role, `System` or `Data` (code of 26C5035r). Here both volumes have containers of
their own and no role, so on 2027-01-01 the installer tried to write `/usr/bin/rvictl` of `MobileDeviceDevelopment.pkg`
and failed, since `/` is read only. `tb321fu-volume-group.patch`, from UniXNU, writes the three after the Data mount:
the role 1 and `System` for the volume of `/`, 64 and `Data` for Data, the UUID of Data as that of the group, and each
volume as a further child of the other one's container. It also writes `VolGroupMntFromName`, as APFS does for a group.
Nothing on a disk changes, so the next start without the patch has none of it. APFS writes its own values again when it
publishes a volume anew, for example when the volume is mounted, unmounted or renamed, or when a program asks whether it
is locked. The links stay then, but the two volumes are no group until the next start. The kernel prints `owner Data:
APFS volume group, <volume> System found, <volume> Data found, linked 1`. Every program sees the properties and the
links. A later version of UniXNU's patch hides them from `diskutil`, `storagekitd`, `diskarbitrationd`, `apfsd`,
`APFSUserAgent` and Disk Utility. The code of `softwareupdated` names `RoleValue` and `VolGroupUUID`, so the five update
settings have to stay off (USB console). With `tb321fu-volume-group=0` the kernel writes nothing. Not run on the tablet
yet.

AMFI refuses a program whose launch constraint is not met, as it did `guidedbrowsingd` of the App cryptex on 2026-12-29:
`Launch Constraint Violation (enforcing), error info: c[4]p[1]m[1]e[0]`, launch type 0. `c[4]` is the constraint in the
program's own signature. That one asks for a file on the system volume or an authenticated APFS volume, launch type 1
and validation category 1. With `tb321fu-tour`, `tb321fu-launch-refusal.patch` notes for the first five refused programs
of a boot, normally once each, what these conditions read: the path, the mount and its flags (0x4000 is the system
volume), whether the process holds the same file, what APFS answers to `FSIOC_AUTH_FS` without and with an unsigned root
hash allowed (0 is an authenticated volume), what `csr_check` answers for the two bits by which AMFI allows one (0 is a
set bit), the launch type, -1 without spawn attributes, and the validation category. The refusal stays as it is.

launchd gives launch type 1 to a job whose property list `rootless_check_trusted_fd` trusts. In a cryptex that is a file
Sandbox protects: `SF_RESTRICTED`, on a mount Sandbox counts as protected. Sandbox decides that when a volume is
mounted, among others by `MNT_ROOTFS` or by the disk of the root volume. A Mac grafts the App cryptex into Preboot,
which is on that disk. Here the App cryptex is a disk of its own, so its jobs got launch type 0.
`tb321fu-app-cryptex-protected.patch` sets `MNT_ROOTFS` for the App cryptex while Sandbox labels the mount, and clears
it before APFS mounts the volume. The patch applies to the kernel's own mount of the volume at boot, after the block
check, and only to a read only APFS mount. A later mount of the volume is not marked. With `tb321fu-app-protect=0` the
patch marks no mount. The line `tb321fu app cryptex:` tells which of the two the boot asked for. Two boots with the
patch are known, both of 2026-12-30 and from the same Data. No program was refused in either, and `guidedbrowsingd` ran.
In the first the last frame came 62 s after the start, and nearly all programs had stopped by 67 s. The second ran to
its restart at 530 s. The cause of the stop is not known.

`tb321fu-lockdown-mode-state-public.patch` adds the sysctl `security.mac.lockdown_mode_state_public`, a read only int of
`lockdown_mode_state`, the value `security.mac.lockdown_mode_state` reports. The kernel reads that value from the NVRAM
variable `ldm` at boot. The stage 7c-first boot of 2026-12-10 (image 28da81cb) printed `lockdown_mode: lockdown mode in
nvram is off`, so both sysctls report 0, off. xnu-12377 has no `security.mac.lockdown_mode_state_public`; UniXNU-sheng
and macOS-DroidVM add it under that name.

`tb321fu-bootstrap-8g.patch` gives the kernel's first page tables 20 pages in place of the 16 of UniXNU's
`native-4k-bootstrap-capacity.patch`. The two roots and one page for each 1 GiB region that each of the two first maps
touches take 15 or 16 pages for a window of 6 GiB and 19 or 20 for one of 8 GiB. With too few pages the kernel stops
before its console. `tb321fu-text-fixup-skip.patch` adds a line to UniXNU's `text-fixup` arguments, which change bytes
of signed code after its page passed the signature check: `text-fixup: <file>+<offset> skipped, found <bytes>`, once for
each argument, when the bytes in the page are neither the ones to change nor the new ones.

With `cs-lazy=1` the kernel checks a 16 KiB block of a signed file when one of its pages is first used, with UniXNU's
`cshash-native4k-lazy.patch`. Without it a 4 KiB kernel reads and hashes every signed file whole when its signature is
added, which for the dyld shared cache took 17 s of launchd's start at the boot of 2026-12-28. The check itself is the
same: each block is hashed and compared with its slot in the signed code directory before one of its pages is mapped,
and a page of a block that differs is refused. `sysctl vm.cs_native4k_stats` counts the blocks checked and the bad ones.
`cs-lazy=1` goes only on lines without `text-fixup0` and `timebase-user=1`: both change code pages in memory, and a
block with a changed page can fail its check.

The display is UniXNU's GopFramebuffer driver, `NativeLegacyDisplay`, a subclass of macOS's own
`IOMobileFramebufferLegacy`. The driver scans out to the boot framebuffer the ABL left lit, 1600x2560 at 0xd5100000:
NativeLegacyDisplay copies each swap it accepts into it. `CONFIG_XNU_NATIVE_LEGACY_DISPLAY=y` links the driver and calls
its two probes, which `package/Display.cpp` holds. The driver's GPU fence calls and GPU trace come from UniXNU's
Adreno740 driver in the same archive (level 10 below). Until the Metal device is published the fence calls answer that
nothing is known, and the display holds each swap and asks again every 200 us, so no swap shows before then. A half
float frame is converted to the framebuffer one row at a time, and a row whose 64-bit hash equals the one of the row
already there is skipped. The first frame of a new size, place or stride and the first after another write to the
framebuffer convert every row. Each other frame also converts one of 60 shares of the rows, so 60 copies into a buffer
write all of it again, and the report's converted rows include the share. `fb-half-rows=0` converts every row of every
frame. A thread of the driver's own copies each half float frame, at most 4 frames a second, and the swap retires after
its copy. WindowServer's swap returns before the copy while the frame waits for its turn. A frame that comes a quarter
second or more after the last copy is copied at once, and its swap returns after the copy. `fb-half-rate=<n>` sets the
rate from 1 to 60 frames a second, and a higher value is taken as 60. Only the eight core stages carry a rate: on one
core the copies would run back to back from about 13 a second and take the core, and with `smp=1` the copier runs on
core 7.
`tb321fu-cores=<mask>` tells the scheduler which cores to fill first: once all eight cores run, `Tasks.c` stores the
mask as the processor set's preferred cores and the other cores as those to avoid, so a thread whose last core is one of
the others goes to an idle preferred core. With every preferred core busy the others are still used, and bound and
realtime threads are not affected. The mask is only read when a thread wakes, and all eight cores share one run queue,
so a core to avoid that is awake can still take a thread meant for a preferred one. 256 added to the mask changes that
(`patches/xnu-12377/tb321fu-avoided-cores.patch`): a core to avoid takes no thread it was not woken for while another
core is on its way for each queued thread, or a preferred one can be sent for the last, and utility and background
threads go to an idle core below the preferred ones first. The report's `cores` line counts how often such a core began
to leave the queue alone, the cores it sent, the threads it took and the threads of the foreground put on one because
every preferred core was busy. A `core signals` line counts the wakes of idle cores and those that took over 1 and 10
ms. With 256 in the mask and `tb321fu-take=1` (`patches/xnu-12377/tb321fu-take-over.patch`), off by default, a preferred
core that finds nothing to run asks core 0 or 1 for the thread there: a foreground thread, or one of fixed priority 47
or more, that has run on it for 250 us, is not realtime and not bound. A thread that stays is asked for again after
another 250 us, and never while a signal to its core is open. The asking core stays awake for the answer for 60 us, and
when the thread is younger it looks again up to five times, 60 us apart, before it sleeps. Core 0 or 1 gives such a
thread up when it is asked or at the end of its time slice, and only while a preferred core is idle. Threads of the user
initiated priority and below stay. The report then has a second `cores` line: how often a core was asked, how many
threads came to the asking core and to another preferred one, and how many left at the end of a slice. An asked thread
in neither count slept, was preempted or found no idle core first. With 256 in the mask and `tb321fu-front=1`
(`patches/xnu-12377/tb321fu-front.patch`), off by default, such a foreground thread, at priority 47 to 79 or from 92 on,
goes to a preferred core also when all of them are busy: to the one with the lowest priority on it, when that is lower
than the thread's own and no signal to that core is open. A core to avoid is passed over then, idle or not. Until the
preferred core answers, a core to avoid that ends a turn keeps its thread for up to one more time slice, or looks again
after 60 us when it has none, and takes from the queue at its next look. The report then has a `cores front` line: the
threads sent this way, those that passed an idle core, and how often a core to avoid left the queue alone.
`tb321fu-swap-core=<n>`, off by default, binds WindowServer's swap thread to core `<n>`. At each accepted swap `Tasks.c`
binds the calling thread when it is not bound to that core yet, so the thread of a new WindowServer is bound at its
first swap, and the bind takes hold at the thread's next wake. A core that is out of range or not started gets no
thread, and a kernel thread or one that is realtime at its swap is not bound. The report then has a `swap core` line
with the core and the number of binds. `fb-half-rate=0` copies each frame on WindowServer's thread as it is swapped.
Before its first copy the copier thread prints `tb321fu display: copier cpu <core>, bound <core>`, with bound -1 when it
stays unbound. With `smp=1` it binds itself to core 7 first, and the boot panics with `tb321fu display: copier cpu 7 not
running` when core 7 is not running then. `patches/gopframebuffer/0001-half-rows-by-hash.patch` adds the row compare to
GopFramebuffer and `0002-half-copies-held.patch` the held copies, each with its host cases in `Test/request-state.c`.
`0003-half-copies-smp.patch` sends a swap queue kick that comes from outside the driver's work loop through the loop's
gate, and counts those kicks and the cancelled copies atomically, and `0004-half-rate-cap.patch` raises the rate's cap
from 10 to 20. `0005-half-copy-checks.patch` checks each held copy. At the copy's start it reads whether the GPU had
retired the work submitted when the swap was validated. With `fb-half-checks=1` it also flushes each converted row's
source from the cache after the conversion and hashes it again, and does the same for every 8th skipped row; without the
argument the report prints `copy rows, off` and `copy band, off`. The patch also records the first half float swap's
stride, allocation and size. `0006-half-copy-split.patch` sorts each copy with a moved converted row by how it began:
before the GPU retired its swap's work, after, or with a fence that could not be read. For the last such copy it keeps
the first and last moved row, the time and the kind. `0007-panel-map-and-stores.patch` adds `fb-map=1`, which maps the
framebuffer as Device-GRE memory in place of Device-nGnRnE and writes two pixels with each store. The display does not
start with `fb-map=1` when the framebuffer's base, row bytes or width in bytes is no multiple of 8, and prints the
three. At its start the display prints `tb321fu display: panel map` with the translation of the mapping's first address
and the memory attribute, 0c for Device-GRE and 00 for Device-nGnRnE. The patch also puts the second hash of each row
behind `fb-half-checks=1` and measures the conversion and the second hashes. `0008-half-rate-60.patch` raises the rate's
cap to 60. The driver scales nothing. `0009-sizes-that-fit.patch` gives macOS a largest scale of 1 in both directions
and the panel's width as the widest source, so macOS is told not to offer sizes the display has to stretch. The patch
also keeps the first refused frame after an accepted one, up to 8 a boot, and the display prints each as `tb321fu
display: refused swap`, with the reason, both rectangles, the frame's size, the surface's size and format and the
request's three option words. `0010-frame-times.patch` counts the times between accepted frames in eight ranges, and
sums for each half float frame shown the time from its acceptance to the hand over to the copier, to the start of its
copy and to its end. `0011-bgra-held.patch` sends 8 bit BGRA frames the same way as half float ones while a rate is set:
the copier thread copies them, at most `fb-half-rate` a second, and skips a row whose red, green and blue did not
change. `0012-place-on-the-panel.patch` takes a frame that is smaller than the panel. For the size 1598x998 of its list
macOS sends one with its place in the middle of the panel (2026-12-28), and it lists 1600x1200 too. The copier writes
the rows there, with 4 byte stores where the first pixel's address is no multiple of 8, and fills the rest of the panel
black when the place changes or something else wrote to the panel. A frame that reaches past the panel or would have to
be scaled is refused. `0013-wait-for-the-gpu.patch` makes the copier wait until the GPU has finished every job submitted
before the frame's swap. WindowServer submits a swap when its GPU job is scheduled, not when it is done, and a copy that
began earlier read rows the GPU had not drawn yet. When no other frame followed, those rows stayed on the panel
(2026-12-28: an open menu without its first two entries). The copier looks every 200 us. A longer wait goes on and
prints `the copy waits` after 1, 2, 4, 8 and so on seconds, with 2 as `state` when the fences could be read. A mark's
`waited` includes the wait. In the report's copies with a moved row, `behind` stays 0 since this patch, and `unknown`
counts only copies made without the copier's thread. The copy time and the longest copy include the flush since this
patch. `0014-kept-maps.patch` keeps the kernel's mapping of up to four frame surfaces from one copy to the next. Before
that each copy mapped its frame anew, and the flush took a page fault for each 4 KiB page, 8000 in a full frame by its
size. A mapping is used again only for the same surface with the same memory object and length, and only while its pages
are cacheable. The copier drops a mapping once nothing but the mapping holds the memory, so a surface WindowServer frees
gives its memory back within about a second. A mapping also goes when its surface has other memory, when 64 copies or 60
s passed without it, when the system is short of free pages and 5 s passed, and as the oldest when a fifth surface
comes. `fb-half-keep=0` maps each frame anew. A full frame of a System Settings scroll took 6.5 ms with a kept mapping
and 16.4 with a new one (2026-12-29). The copy stays on core 7: split over cores 4 to 7 it took 19.0 ms, and 6.5 on core
7 alone. `0015-quarter-turn.patch` adds landscape: with `fb-turn=3` or `fb-turn=1` macOS is given a display of 2560x1600
and the copier turns each frame by a quarter as it converts it. With 3 the panel's right edge is up, as in MicroOS's
desktop, and with 1 its left edge. The copier hashes the rows of a frame in groups of 16, takes up to four groups, 64
rows, at a time and writes them eight frame columns at a time. `0016-tiles-of-a-turned-row.patch` hashes each row in
tiles of 256 pixels, so of a group with a changed row only the tiles that changed are written. The counts of converted
rows then hold the written share of the frame, in rows. Eight columns of a group are 16 pixels, one cache line, in each
of eight panel rows. The panel scans in portrait, and Linux names no quarter turn for the display pipes of this chip.
`0017-grid-of-the-copies.patch` counts each place of a copy from the last place, not from the moment the copier woke.
XNU may wake a sleeping thread about 1 ms late, and before the patch each such delay moved all later copies: with frames
always waiting, 57.5 a second were copied at a rate of 60 (2026-12-30). A frame that comes a whole period late or later
begins a new row of places. `fb-half-grid=0` counts from the wake as before. `0018-fence-check-held-copy.patch` brings
the driver's own fence test, `Test/check-fence-wait.py`, up to the held copies: it compiles the driver's real methods
and checks that a cancelled swap drops a copy that has not begun and leaves a running one to the copier.
`0019-two-buffers-of-the-panel.patch` keeps the row hashes of two panel buffers and asks `package/Panel.cpp` for the
buffer to write (below). `0020-share-of-the-rows.patch` replaces the full conversion in every 60th copy into a buffer
with a share of the rows in each copy. Before the patch, in a start with two buffers, 82 of 4806 copies were full and 87
frames stayed for three refreshes in place of two (2027-01-01). `0021-look-at-the-kept-maps.patch` lets the
copier's thread hand the frames it keeps mapped to `package/FrameReads.cpp` when a test asks for it (below).
`0022-three-buffers-of-the-panel.patch` keeps a set of row hashes for each of up to three panel buffers. The package run
applies all twenty-two, in order, to UniXNU's checkout before the kernel build.
`Display.cpp` also registers GopFramebuffer's `NativeGOPPresenter` class, whose GPU hand-off stays off without `fb-gpu`.
With `offline-mobile-graphics-load=1` and `offline-legacy-register=1` the kernel loads IOMobileGraphicsFamily and
registers the class. At the end of `bsd_autoconf` it loads IOSurface, waits up to 5 s for the IOSurface root, and starts
the display on a `NativeGOPFramebuffer` service over the boot framebuffer, named `gop-display` under `/arm-io`. The
service carries a dot pitch of 343 dots per inch, from the panel's 118 x 190 mm. `offline-legacy-unit-scale=2` publishes
a display scale of 2 in `/chosen`. Each step prints a `tb321fu display:` line with its result. Once the classes have
registered, a line every 10 s counts the swaps by format and path, whether or not the display started, and the next line
gives IOKit's busy count, which is 0 once every service has finished matching. Then come cpu 0's idle, user and system
ticks, its idle thread's time and idle entries, with the times of the report and of the last swap and the copies' time;
a line for each core, up to 8, with its MPIDR, the same ticks and idle counts, ArmCpu's timer and IPI interrupts on it,
whether XNU still refuses to signal it, and the copier's calls and the swap thread's samples on it; ArmCpu's own
counters; the swap thread's process, run state, wait, CPU time and last core; the half float rows converted and skipped,
the full passes and the hash and map times; the held copies by how they ended, the swap timeouts and the rate; the held
frames' waits for their copy and for the hand back, the kicks refused while a copy was owed and the kicks from outside
the work loop; the time between two accepted frames, counted by range in milliseconds; the summed times of the frames
shown, each from the frame's acceptance: to the hand over, to the copy's start, to its end and to the next accepted
frame; the core of WindowServer's swap thread at each accepted frame and its priority; the flush, release, conversion
and second hash times, the copier thread's CPU time and the swap thread's state at the copies; the mappings the copier
made and used again, those it dropped by reason, and the most memory they covered at once, in all and of freed surfaces;
from the first accepted swap, the frames checked against their swap's GPU fence when the copier took them, not finished
by then and unknown, the largest gap, the copies that waited for the GPU with their summed and longest wait, with
`fb-half-checks=1` the rows whose hash moved during their copy, the skipped rows checked and moved, and the copies with
a moved row by how they began, with the last one's rows, time and kind, or `none` before the first; once, the first half
float swap's stride, allocation, length and size; the CPU time of WindowServer, loginwindow, Dock, Finder, `log`, `logd`
and kernel_task; the page-ins and decompressions of the system and WindowServer's own faults and page-ins; the 8 other
processes whose CPU time rose most since the last report; with `tb321fu-cores`, the scheduler's preferred and avoided
cores; the threads of Dock and Finder by run state, with the first thread's state, wait and last core; for each of the
two, the first thread's wait and its owner from an in-kernel stackshot of the process, with the stackshot's time; a
shots line; and a `tb321fu heat:` line (below). Once a minute a `core mhz` line gives each core's clock, from the time
one million dependent additions take on it, the fastest of three runs. A core that does not run reads 0, and so do core
7 and the core of `tb321fu-swap-core` when a frame was accepted in the last 100 ms. A stackshot stops the other cores
with an IPI and leaves out a core it cannot signal, so while more than one core runs a report takes none if a running
core still refuses signals. With one core running there is no other core to signal, and the report takes its stackshots.
With more than one core the two process stackshots come at most once a minute. The shots line gives the stackshots
taken, their inner and outer times and the longest outer one, whether they waited for the minute, the reports held by a
core that refuses signals, the stackshots refused while another one held the stackshot lock, and the running cores and
those that refuse signals. The first report that may take stackshots also takes one of kernel_task and prints its time,
its result and its inner and outer times. The first report prints the scheduler's name once, and the first report at 60
s or later prints the GIC's line count and each core's IPI SPI as the distributor then holds it: set, group, edge,
enabled and route. The first report at 840 s or later prints each core's IPI SPI route once more, as its two 32-bit
words. The copier prints its start once. While the busy count is above 0, up to 8 of the busy services with no busy
child follow, 3 to a line, each with its class and its own count. The third report in a row with the same busy services
also prints, once, the first one's IOKit state bits and up to 8 driver personalities from the IOKit catalogue that match
it, each with its class, bundle id and probe score, going on in `tb321fu display: candidates+` lines when they do not
fit on one. Each of these lines fits in the 255 bytes the USB console keeps of a kernel line (USB console).

With `tb321fu-tour=` the kernel takes one stackshot each of `syspolicyd`, `sandboxd`, `tccd`, `logd`, `opendirectoryd`,
`launchd`, WindowServer, `trustd`, `securityd`, `lsd`, NotificationCenter, `chronod`, which manages its widgets, and
`XProtectBridgeService` at 62 and at 100 s of uptime, up to 20 processes each time. Each gets one `waits at 62 s,` and
one `waits,` note with its threads, the idle ones, and for the others how many wait in the same way, for a reply, a lock
or a port, with the port's service name and the process at the end of what they wait for, where XNU knows it. A `tb321fu
waits: round` line before each time gives the number of processes and how many more there were. The `tb321fu waits:`
lines after it give the same for each thread that is not idle, with the first 6 kernel and 14 user return addresses,
those in the shared cache less its slide. No process, file or service of macOS is asked, so the notes also come when
these processes hang. A stackshot that is refused for 2 s, by another one or by a core that refuses signals, is noted as
`no stackshot`. Names are cut at 16 characters.

`scripts/build-tb321fu-legacy-display.py` binds the driver to macOS 27.3's class with
`scripts/legacy-display-26C5035r.json`: every virtual slot keeps the original's pointer authentication diversity, and
the original class code is reached at its fixed collection address.

`package/Panel.cpp` gives the panel a second buffer with `fb-flip=2`, right behind the boot framebuffer in the memory
reserved for the panel. The copier writes the buffer the panel does not read. Then the driver adds the distance of the
two buffers to the source address of each lit pipe and sets the pipes' flush bits, and the display takes the addresses
at its next refresh. Each switch is timed so that a frame stays two refreshes at 120 Hz, or three at 165, and longer
after a copy of more than about 16 ms. It is never written in the last 60 lines before the next refresh, or before the
display's early fetch for it. If the word for that fetch names no line after the picture, no switch is written after
line 2500. Its swap returns to WindowServer before that wait. A buffer is written again once its flush bits are clear
and a refresh has passed. Each buffer has its own row hashes, so rows that changed while a buffer was hidden are written
to it with the next frame. The copier also fills the panel black for a swap with no surface. A switch 50 ms late prints
`the switch waits` with the flush, frame and line words, then again once a second, and the copier writes nothing until
it is done or the driver stops, with three buffers (below) after one more copy.

With `fb-flip=1` the driver only reads and prints. The driver reads the display's bus clock first, then its power and
its register and core clocks, and stops if one of them is off. Then come the SMMU bank of stream 0x1c00, the ten pipes,
the six controls and the two DSI links, the refresh rate over one second, and a hash of the second buffer's memory at
the start of that second, at its end and at 60 s. The last line says `as expected` or names the first word that differs:
the bank has to pass physical addresses, one control has to drive both links, the pipes that control stages have to
cover 1600x2560 from the boot framebuffer at 6400 bytes a row and 4 bytes a pixel, the line counters of both links have
to move and their frame counters to pass the same number of refreshes, give or take one, a refresh has to have more than
2560 lines, the same on both links, an early fetch must not begin inside the picture, the rate has to be 120 or 165 Hz,
and the second buffer's memory has to stay unchanged. `package/PanelWords.h` holds these rules, and
`scripts/ufs-cases/PanelWords.cpp` checks them at every build. With `fb-flip=2` the kernel panics with that word if one
differs, without `fb-map=1` or `fb-half-rate`, and beside `dpu-scanout`. Before WindowServer starts it clears the
display's refresh and underrun status and switches to the first buffer's own address, then copies the boot framebuffer
to the second buffer. It writes the second buffer's address without the flush bits, to see that the word for the address
a pipe reads stays the old one until a flush, and switches there and back. It checks the address the pipes read, the
SMMU faults and the underruns. A failed check puts the first buffer's address back and panics.

Three arguments are for tests with `fb-flip=2`. With `fb-flip-sign=1` the display makes a signature of each refresh it
sends on the two links, which also writes the signature control of both links, and a thread compares them: a signature
that changes without a switch comes from a write into the buffer on the panel. Before WindowServer starts, one row of
the second buffer then has another color, and the kernel panics unless both signatures change once, in the same refresh,
and are the old ones after the switch back. Before the first switch the kernel prints `signature not usable` if the
control does not take the write, no signature comes, it changes while nothing is written, or a refresh was missed five
times. The start then goes on if the word for the address was good, and panics if not. `fb-flip-one=10` writes into the
buffer on the panel for the first 10 of every 20 seconds, for comparison: there one change is allowed for each copy, so
the count holds only copies that ran across a refresh, and may miss some. `fb-flip-compare=64` converts about every 64th
frame once more in full and compares a sixteenth of its rows with the written buffer, 16 times for each buffer in turn,
and prints `stale` when a color differs. That frame takes longer and may stay a refresh more.

With `tb321fu-buffers=3` beside `fb-flip=2` the panel has a third buffer, so the copier begins a copy while the last
switch still waits for its refresh. The third buffer takes the first 0xfa0000 bytes of the free memory at 0xb8000000,
which DarwinBoot lists in `/chosen/darwinboot-memory-outside`. The driver keeps two buffers and prints `tb321fu panel:
2 buffers, 3 asked` with the reason when that table is missing, no run of it begins there, the run is too short, or
`darwinboot-memory-outside-kept` names a part of it. The kernel panics and names the owner's range when another run of
the table overlaps that one, the kernel holds a page of the place, a page refuses a read, a pipe points into it, or its
memory changes within a second. The memory is mapped write combined, as the second buffer is, and cleaned out of the
CPU caches once before its first use. Before WindowServer starts the kernel switches to the second buffer and back,
then to the third and back, with the same checks for both. With three buffers it turns the display's signature on for
this rehearsal by itself, panics when the signature is not usable or the panel does not follow, and then gives both
links the control words they had before, and panics when the signature does not go back. `fb-flip-sign=1` leaves the
signature on. The copier writes the three buffers in turn, so never the last one shown nor the one before it, and no
other can be on the panel. A switch is written only when the last one has taken effect and its frame has stayed two
refreshes. The picture in the buffer is then three frames old, and its own row hashes name the tiles to write. With
`tb321fu-buffers=` each mark of the test script prints a `panel buffers` line: the copies, how many began before the
last switch took effect, the rows a copy, the waits and the refreshes a frame stayed. `tb321fu-buffers=2` changes
nothing else, for comparison. With three buffers the report says `latch not measured`, since no copy waits for it, or
with `fb-flip-one=10` gives the waits of the seconds with one buffer. Where the display has no word for the address it
reads, the count of writes into the shown buffer then proves nothing, and only the signature of a start with
`fb-flip-sign=1` does. No start with three buffers is recorded yet.

The report's `tb321fu panel:` lines give the switches, how many refreshes each frame stayed, the waits, the late
flushes, the underruns, the SMMU faults and the stale copies, and separately for two buffers and for one the writes into
the buffer on the panel and the signatures that changed without a switch. Changes count only between two refreshes in a
row, and `pairs` gives their number. `address not measured` means that the display has no word for the address it reads,
or that the word changed before a flush, and the first of the two counts then rests on the last switch.

`package/Heat.cpp` reads the chip's temperature sensors: the status words of the three TSENS blocks at 0xc228000,
0xc229000 and 0xc22a000, mapped read only, with the places and the format of Linux's `sm8650.dtsi` and `tsens-v2.c`.
With each display report the kernel prints `tb321fu heat: cpu <n> gpu <n> ddr <n>, valid <n> of 24, hottest
<block>.<sensor> of core <n>`, the hottest of the 15 CPU, 8 GPU and one DDR sensors in tenths of a degree Celsius, and
which CPU sensor and core that is. The highest reading since the boot, from every read of the sensors, is in the log's
`[heat]` row, with the longest run at 100 degrees or more, which the watchdog thread counts with `tb321fu-hold=1`. A
sensor that reads not valid is read twice more and then left out, and a group with no valid sensor reads -9999.
`patches/xnu-12377/tb321fu-heat-sysctl.patch` adds the sysctl `kern.tb321fu_heat`, a read only int that reads the
sensors at each call and gives the hotter of CPU and GPU, or -9999 when either has no valid sensor. Apart from the test
script below and the limits of `tb321fu-hold=1`, nothing in the port slows down or stops at a temperature.

The same file reads the CPU clocks and leaves them where the firmware set them. Two boot arguments raise a clock. The
four clock domains are cores 0 and 1, 5 and 6, 7, and 2 to 4, in that order. `tb321fu clocks: domain` lines give each
domain's table of clocks once, and a `tb321fu note:` line the voltage of each row in mV, the table that Linux's
`qcom-cpufreq-hw.c` reads at 0x200. After each `tb321fu heat:` line a `tb321fu clocks: running` line gives, for the four
domains, the clock the hardware runs, the clock asked for, the percent of time the busiest core was busy since the last
report, and the ceiling: the clock asked for, or the highest one of the table for more than one core where the asked one
is above it. The clock of a domain whose cores are all idle reads low. A busy domain under its ceiling is held down by
the hardware: in three boots that began at about 92 degrees, was there in 32 of 34 reports at 94 or more, and kept the
hottest sensor under 98 (2026-12-28). With `tb321fu-small-cores=1` the kernel asks once, with the first report, for the
highest clock of cores 0 and 1 their table has for both of them, 2265 MHz, by the write of Linux's `qcom-cpufreq-hw.c`.
The firmware asks for 1689 MHz there and for the highest clocks of the other cores. A `tb321fu clocks: cores 0 and 1`
line gives the clock asked for before and after. In the same way `tb321fu-l3=1` sets the clock of the L3 cache that all
cores share: to the highest row of its table up to 2035 MHz, which Linux asks for beside the highest CPU clocks. The
firmware leaves it at 1555 MHz. The block is `epss_l3` of Linux's `sm8650.dtsi`, and the write the one of its
`osm-l3.c`. A `tb321fu clocks: l3` line gives the row asked for before and after, the clock before and after and the
range of the table. Without the argument, or with 0, nothing is written and the clock is only read. With L3 raised, and
with both raised, the hottest reading of four scrolls was 97.8 degrees in place of 96.6, and the scrolls were no
smoother (2026-12-31).

With `tb321fu-tour=1` the kernel runs a test script without a person at the tablet. `package/Tour.cpp` reads
`tour/tour.txt` from the payload's GPU addon, or with 2 to 6 `kept.txt`, `restart.txt`, `shutdown.txt`, `safari.txt` and
`load.txt` of the same directory, a line for each step with its time in milliseconds since boot: `picture <name>` takes
a picture of the panel memory, `mark <name> <ms>` counts for a stretch of time, `tap <x> <y> <ms>` holds one finger, and
`drag <x> <y> <x> <y> <pass ms> <total ms> <report ms> frame` moves one finger to a place and back without lifting.
After `tap in` or `drag in` the places count from the top left corner of the window the script touches, and may be
negative. The last number is the time between two touch reports, 8 ms when absent or 0. With `frame` after it and
`tb321fu-touch-frame=1` the drag's reports follow the accepted frames (below). `kept.txt` begins with ten pictures of
the start, from 33 s to 90 s: the first two are taken before WindowServer draws and, with `-noprogress`, show what the
boot menu left on the panel. `restart.txt` opens System Settings from the Apple menu, when that is open (USB console),
scrolls its side list, moves its window there and back and then taps Restart. With `fb-turn` the kernel reads `wide.txt`
in place of `restart.txt`. Its places are those of the turned display. From 400 s on it opens System Settings, scrolls
the Desktop & Dock page twice, at 433 and 460 s, and then drags the window by its title bar, 522 points away and back in
350 ms each, for 10 s: at 474 and 535 s with a touch report every 8 ms, at 491 s with one for each accepted frame. The
kept store's job (USB console) reads macOS's log during the drag at 535 s: 587 copies in 10 s with that read alone, and
403 with sixteen busy loops started by hand as well. One pass at 547 s leaves the window away for
the picture `moved`, and one more brings it back. A drag that the heat cuts leaves the window somewhere on its way, so
every later touch in that window is skipped until its place is read again. Then it measures the striped window of that
job from 560 s on for 10 s, and taps Restart. With `tb321fu-tour-early=1` the first two of these drags and a scroll also
run from 65 to 99 s, while the login keeps the cores busy. The kernel takes these touches up to 97 degrees (below).
Without the argument every step of `wide.txt` before 120 s is left out, and a line tells how many. `safari.txt` needs
`fb-turn` too: it takes pictures 12 and 28 s after the kept store's job (USB console) opened a page of its own in Safari
at 410 s, and taps Restart in the Apple menu from 545 s on, after that job's notes. It types nothing. `load.txt` takes a
picture before the load of stage 7y-load, in its second and its third part and after it, and taps Restart in the Apple
menu at 1460 s. A script with an unknown form, a step out of order, a mark or a touch inside another, or a picture
inside a mark or less than 5 s before one is refused with its line number. The touch thread adds the scripted finger to
the controller's own contacts as contact 10, at each turn of its loop that comes at least that time after the last
report, so the rest of the path is that of a finger. A mark prints thirteen `tb321fu mark:` lines at its end, one more
with `tb321fu-take=1` and one more with `tb321fu-buffers=`: its measured length with the frames, rows and times of the
copier, WindowServer and the GPU, then
the gaps between accepted frames with the cores of WindowServer's swap thread, then how many of those swaps ran on the
core the scheduler chose, that thread's time from wake to run and the wakes of idle cores that took over 1 and 10 ms,
then the temperatures, then the accepted frames that came 0, 1, 2 or more periods of 60 Hz after the last one, rounded,
and for each of the four the swap thread's CPU time and the GPU submits a frame, the frames whose submits could not be
read, which go to the next one, and the touch reports sent. The `top` line names the 8 processes still running at the
mark's end that used the most CPU time from a second before the mark, or from its start when another mark ends there,
and the `crowd` line those that ran on a preferred core each time a foreground thread went to a core to avoid because no
preferred one was free: 8 of them by name, `gone` for a process that ended, `coming` for the cores only woken, and
`rest` for all others. The `maps` line gives the mappings the copier began to keep, used again and dropped during the
mark. The `copies` line gives the copies, the frames' rows and the converted ones, and the summed times of the whole
copies, of their flush, hashes, conversion and second hashes, and of the mapping. The `copies begun` line gives the
copies, those that began 17, 18 and 25 ms or more after the last one, up to 200 ms, then how often the copier slept
until its next place and how late it woke, in the mean and at worst. The time is that at which the copier takes a frame,
before it waits for the GPU. A late wake alone leaves less than 18 ms between two copies. The `hottest` line gives the
hottest of the 24 sensors at the mark's start and at its end, each as group, TSENS block, sensor and tenths of a degree,
then the hottest CPU and GPU reading of the mark, the reads and those at 90 degrees or more. The two `waits` lines take
all sleeps of WindowServer's swap thread in the mark, for the frames up to 25 ms after the last one and those 25 to 100
ms after it: the frames, the time the thread did not run, the time it slept, and the six threads that ended most of it,
each as name, process, thread and kind of wait, then the number and the time of the sleeps in ms. Process -1 stands for
an interrupt, and -2 for the rest once 11 pairs of a thread and a kind of wait were seen between two frames, or 23 in
the mark. The kind is XNU's `block_hint`: 2 a port or a port set, 6 a semaphore, 8 a kernel lock. The `late frames`
lines give the first 32 of those later frames, 12 a line, each as `at+gap/slept/waker/work/core`: the ms from the start
of the mark, the ms since the last frame, the ms of sleep that one thread ended in one kind of wait, and that thread,
for the pair that ended the most, then the swap thread's CPU time in ms since the last frame and the core it ran on when
the frame was accepted. With `tb321fu-take=1` a `cores asked` line gives the same four counts for the mark and the swaps
accepted on cores 0 and 1. Thread 0 stands for an interrupt or the rest. The log's slots repeat the `maps`, `copies`,
`copies begun`, `hottest`, `waits`, `late frames` and `cores asked` lines and the row on touch reports (below) in turn
as `[mark]` rows until the end, since the message buffer loses them within half a minute of a busy system. With
`tb321fu-scroll-reads=1` each mark adds two lines more: `clocks running` with the running clocks of the four CPU clock
domains and of the L3 cache and the row of the L3's table that is asked for, and `frames kept` with the pages of each
frame the copier keeps mapped: their number, the runs of neighbours in memory, the pages in whole 16 KiB and 64 KiB
pieces of such a run that begin at the same place in both, the pages not found, and the GiB of memory they lie in as a
mask. After a mark with 4.5 s or more to the next step the copier's thread also goes to each of cores 7 to 2 for a
moment and times the flush and the read of 16 MiB of a buffer in one run, of a plain buffer and of its newest frame,
with the hash of the copy, the better of two rounds, measures the core's clock, and comes back to core 7. A value that
was not read is -1. No frame is copied in that time. The line before gives the pages of these three in the same way. The
two buffers take 32 MiB from the start on. In the first 3 s of the mark `scroll-a` a thread looks every 3 ms whether
WindowServer's swap thread is still on a core 22 ms after its last frame, and takes up to three stackshots of
WindowServer for one frame and six in all. The `slow` lines give that thread's stack: a place in the shared cache
without its slide, one in another program file as the first four bytes of its UUID and the distance from its begin, and
those in the kernel as they are. These looks cost time, so `scroll-a` is not to be compared with one of a start without
them. With 2 the `memory clock` line gives the clock of the memory too, from the period in picoseconds at 0x240ba050,
which Linux's `debugcc-pineapple.c` and `clk-debug.c` read as well. During a mark the kernel reads the temperatures and
the clocks once a second: the fourth line also gives the hottest CPU and GPU reading and its sensor, how many reads were
at 90 degrees or more, and the lowest clock of each domain in the seconds it was at least 90 percent busy, 0 when there
was none. At 100 degrees a `tb321fu tour: cut` line names the mark, the scripted finger is lifted and the mark ends
early, so its lines cover a shorter time. Until `kern.tb321fu_tour_size` is 1, scripts 2 to 6 skip each touch and print
`tb321fu tour: skipped` with `display size not set`, but for the last tap of the script that is at most 100 by 60 pixels
from the top left corner. The Apple menu is there at any size that fills the panel, so a start in which the test
script's job hangs still gets one touch. A touch whose place counts from a window prints `not in the window` until
`kern.tb321fu_tour_window` holds that window's left, top, width and height in points, when it starts outside the window,
or when it leaves the display. `patches/xnu-12377/tb321fu-tour-size.patch` adds these two sysctls, which any user may
write while such a script runs and nobody otherwise, and `kern.tb321fu_note` (USB console). Before each touch the kernel
reads the temperature, and at 90 degrees or more, or with no valid CPU or GPU sensor, it skips the touch and prints
`tb321fu tour: skipped`. With `tb321fu-tour-early=1` the limit for a touch that begins before 120 s is 97 degrees, since
the login alone heats the hottest core to about 95. The cut at 100 degrees and the restart after 10 s there stay as they
are. A touch that starts later than half its length is skipped the same way.

AppleImage4 waits for an AES service with no time limit, and this board has no AES engine. Until one registers, IOKit
never settles, and the network configuration waits on it. `package/SoftwareAes.cpp` provides one, UniXNU's `NativeAES`
(SoftwareAES at da07dd5c), which serves software keys only and registers itself as an IOAESAccelerator once its known
answer tests pass. A class registration on one thread and a kext load on another can each wait for the other's lock
forever, so the display probe loads IOCryptoAcceleratorFamily first and registers the NativeAES class in the same step
as the display class. The probe prints a line as that step starts and the result of the family load on the metaclass
line after it, so a hang inside the step shows on the console. Once that step passes, the late probe starts NativeAES on
a thread of its own, which prints `tb321fu aes: IOAESAccelerator registered`, or `tb321fu aes: not started (<step>)`
with the results of NativeAES's known answer and interface tests. `scripts/build-tb321fu-legacy-display.py` binds it to
macOS 27.3's class with `scripts/software-aes-26C5035r.json`, slot for slot as it binds the display, and refuses an
entry inherited from IOService where the family has its own.

WindowServer waits on clocksyncd, and clocksyncd gets its TimeSync clock from the address of an Ethernet or Wi-Fi
interface. `package/network/Ethernet.cpp` is an Ethernet controller. The display probe loads IONetworkingFamily and
registers the controller class in the same step as NativeAES, with the family load's result on the same metaclass line,
and the late probe then starts the controller on a thread of its own. It publishes the built in primary interface with
the fixed address 02:00:00:00:00:01, and prints `tb321fu net: Ethernet controller started, hardware address
02:00:00:00:00:01`, or `tb321fu net: not started (<step>)`. Frames go to and come from the Wi-Fi driver once that has
joined a network (below), and every other frame is dropped. Without `tb321fu-wifi`, and with 1 to 5, the interface
reports the link up from the moment macOS enables it. With 6 to 8 the interface reports no link from the start on, and
only a join with 8 brings the link up. So `en0` has no link before the join, after a failed start of Wi-Fi and once the
driver has ended. The build compiles it with Apple's IONetworkingFamily-188 headers at commit bb910e2b and binds it to
macOS 27.3's IOEthernetController with `scripts/net-ether-26C5035r.json`.

Wi-Fi is a WCN7850 behind the first PCIe controller, and OpenBSD's driver runs it (below). With `tb321fu-wifi=1` to 8
the late probe starts `package/wifi/Wifi.cpp` on a thread of its own, which first only reads what the ABL and the port
left. With 1 it ends there. Without the argument nothing of it runs. The thread waits up to 180 s for the GPU ladder and
for touch to be up or refused, since all three send through TCS 0. It refuses unless the ladder passed level 3 and touch
came up or was refused by then, so it needs `tb321fu-touch=1`. It reads the chip's enable pins, its two clock switch
pins and the controller's reset, clock request and wake pins (GPIO 16 to 19 and 94 to 96), the two supply switches of
the controller and its PHY, their clock votes, branches, sources and resets in the GCC, and the PHY's reference clock in
the TCSR. `vrmRead` in `package/gpu/Gpu.cpp` then asks RPMh for the voltage, enable and mode of the nine rails Linux
turns on for the chip and the PHY and for the enable of its RF clock, `clka1`: the command of a vote without its write
bit, one resource a send, with the answer in the TCS's response word, as Linux's `rpmh_read` does. Up to there nothing
is voted, and no register of the PCIe controller or its PHY is touched. A `tb321fu wifi: rail` line gives each rail, and
a note repeats them in the log's slots. The rails count as read when one of the nine gives its MicroOS voltage or more:
RPMh answers with the vote of the application processor and not with the rail's state, so a 0 says only that neither the
port nor the firmware before it votes for the rail. On 2026-12-30 S1C and S3C read 0 while L3I and L1I, which they feed,
gave 1200 and 880 mV. Linux starts from the same state: MicroOS's boot sets the voltage of the seven rails that read 0
here and not of L1I and L3I.

Every register access of the thread but the RPMh ones runs under the access mark of the hold rules above. The RPMh reads
and votes take the path of the GPU ladder's votes, whose wait ends after 1 s. Before each step the thread prints the
step's name. For the steps that a level adds to the one before it, it also waits for two rounds of the log on Data, 5 s
at most, so the log names the step a hang stopped at. Each of these waits takes about 4 s. The steps of a lower level
run without a wait. When a stalled bus stops every core in one of them, the last name in the log can be that of an
earlier step. `tb321fu-wifi-hang=1`, beside `tb321fu-wifi=1` alone, tests the rule: after the reads the thread sets the
mark and spins, the pings stop 10 s later and the bite lands in MicroOS. The line `tb321fu watchdog: no pings: an access
stays open` shows that the rule ended the pings. `scripts/ufs-cases/WifiWords.cpp` runs the rail and switch rules of
`package/wifi/Wifi.h` at every build.

With `tb321fu-wifi=2` or more the thread goes on to `package/wifi/Pcie.cpp`, which turns the PCIe controller and the
chip on, trains the link, reads the chip and turns all of it off again, from 6 on only once the driver has ended. It
votes for the rails that read low as Linux does, first the mode of each, then rail by rail the voltage and the enable,
each word on its own and never less than was read, sends the smallest vote for the bus clocks SN4, SH1 and CN0, holds
the chip's enable pin and the controller's reset pin low, turns on the two supply switches, GPLL0's vote, the clocks and
the PHY's reference clock, resets and sets up the controller and its PHY with Linux's words, opens one window for the
chip's configuration and one for its memory, enables the chip and waits up to 1 s for the link and up to 5 s for the
chip's ids. Then it reads the chip's ids, the size of its memory window and the version word of its firmware interface,
and wants a WCN7850 of revision 1. At 2 and 3 bus mastering stays off at the port and at the chip, so nothing of theirs
reaches memory. From 4 on it is on while the driver runs. A step that fails names itself in
`tb321fu wifi: not started (<step>)`, and the steps before it are taken back. The votes for the rails, the buses and
GPLL0 stay until the reset. `tb321fu wifi: link gen` and a note give the result, and `off again` the supply switches
after it. The first start with it, on 2026-12-30, gave 5 GT/s on two lanes, chip 17cb:1107 revision 01 and version
40170200, and MicroOS joined its network after it.

`package/wifi/PcieWords.h` holds the words and rules with no hardware access, and `scripts/ufs-cases/PcieWords.cpp` runs
them at every build. `kRailReads` there says that a read gives the application processor's own vote, so each rail with a
lower one than MicroOS's gets a vote. RPMh takes the highest vote of all processors, so a rail another one holds higher
stays there. A rail that is up with nobody's vote goes to MicroOS's value. The read back proves only that a vote was
taken, and the link that the chip's rails are up.

With `tb321fu-wifi=3` or more the thread also gets the chip's memory and interrupt ready. At 3 nothing moves by DMA,
since bus mastering stays off. `package/wifi/Window.cpp` takes 96 MiB of kernel memory, which stay taken until the
restart, and enters their pages into the tables of patch 0008. The firmware alone asks for a block of 8.1 MiB on a 16
MiB boundary, which 32 MiB did not have free. `Pcie.cpp` fills the controller's table of stream numbers with Linux's
hash and reads it back. `package/wifi/Msi.cpp` sets up the controller's own message receiver with the target 0x60100000,
an address inside the controller, and takes SPI 141. The handler only masks the line and wakes the thread. After the
chip is read the thread raises the line once by hand at the interrupt distributor. That proves the path from there to
the thread. The chip's own messages arrive there too (first start with 4, 2026-12-31), though Linux uses the GIC's ITS
on this chip, not this receiver. `tb321fu wifi: sid table ok, msi armed, test interrupts 1 after 0, again 1, status
00000000` is the result of a good start. The number after `after` counts interrupts that came before the test, and
`again` is 1 when the line fired once more as soon as it was open. This tablet's distributor keeps the interrupt raised
by hand pending after the handler has taken it, so the test clears it. Before the test did that, the line fired about
42000 times a second. `package/wifi/DmaWords.h` holds the words, and `scripts/ufs-cases/DmaWords.cpp` checks them at
every build. A start with 3 passed on 2026-12-31.

The driver for the chip is OpenBSD's `qwz(4)` with its 802.11 stack. `tb321fu-wifi=4` loads and starts `amss.bin`, 5
also gives the firmware its board data and waits until it is ready, and 6 sets up the station, with no scan and no
network joined. Level 7 also scans all channels three times and then takes the driver's interface down. The scan only
listens: the chip sends nothing and joins no network. Level 8 joins a network (below). From 6 on the chip stays on, at 4
and 5 it is turned off again. While it is on, `tb321fu wifi: <n> min` gives the number of interrupts, the memory of the
window in use, the most so far and the requests that found it full, once a minute. Starts with 4 to 8 passed on
2026-12-31. From 5 on the firmware was ready after 2.0 to 2.9 s with 41 channels, and up to 53 of the 96 MiB were in
use. `scripts/wifi_bsd.py` fetches the 84 files `package/wifi/bsd/pins.txt` lists from the OpenBSD commit in
`upstream.toml`, and refuses a file with another sha256 or license or with an advertising clause. The kernel build
applies the patches of `patches/qwz` to a copy and compiles it with the kernel's C flags, less its overflow checks,
headers and definitions. `package/wifi/bsd/include` holds the OpenBSD kernel headers the files include that are not
among the 84, with only the declarations they use.

`include/shim/prefix.h` renames the functions and variables of these files to start with `qwzk_`, and `kern.h` gives
`bsearch` that name in the object, since names like `malloc` and `m_freem` are XNU's as well. The port's own functions
between the C files and the kernel start with `wifi`. The build refuses a name without one of the two prefixes, an
import other than those of `Kernel.cpp`, `Host.cpp` and `package/wifi/Keys.cpp`, `memcpy`, `memmove`, `memset`,
`memcmp`, `bzero` and the two names of the stack protector, a stack frame over 2 KiB and one of no fixed size.

The C files of `package/wifi/bsd` define the 141 functions and variables of the OpenBSD kernel the driver uses and 2
more. `Dma.c` gives the driver memory of the 96 MiB window, `Pci.c` the chip's registers, configuration space and one
interrupt, and `Run.c` sleep, tasks, timeouts, locks and references. `Start.c` starts and stops the driver. `Mbuf.c`
gives it packet buffers from the window, `Net.c` its one interface and `Base.c` memory, text and random numbers.
`Frames.c` moves the frames, and `Join.c` watches the join. `Scan.c` ends the scan of level 7. After each pass over the
channels it writes `tb321fu wifi: wifi scan <n>: <n> access points, <n> on 2.4 GHz, <n> on 5 GHz, strongest <n> dBm`,
and the same text as a note. It counts all access points heard so far. The line has no name and no address, and 0 dBm
stands for no signal value. Without a finished pass in 30 s the driver ends with `scan time`. The first start with 7
heard 22, 26 and 30 access points in its three passes. The driver's messages go to the kernel log as `tb321fu wifi:`
lines, at most 400 an hour.

With `tb321fu-wifi=8` the Wi-Fi thread first reads the known networks, before the chip is powered. They lie in two
blocks of 4096 bytes, 128 blocks apart, at the start of the last GiB of `userdata`, LBA 70459816 on this tablet. MicroOS
writes them, and this kernel never does. `package/wifi/Keys.h` holds the form: the text `MOSKEYS1`, the version 1, the
number of networks, a generation, a SHA-256 of the block, and for each of up to 16 networks its name and its WPA2 key of
32 bytes, which is not the password. The kernel takes the block with a right hash and the higher generation. With
neither, the start ends with `no known network`. `scripts/ufs-cases/WifiKeys.cpp` checks the fields, the hash and the
choice at every build. The kernel wipes its copy once the driver has the networks, and the driver's copies of the
network keys once the driver has ended. The keys of the running connection stay in memory until the restart, and so do
the driver's copies when one of its threads hangs, or the kernel's own when that happens before the driver has the
networks.

`Start.c` gives the driver each network as a WPA2 network with CCMP before the interface goes up. The driver scans and
joins one of them, 5 GHz and the newer kinds of Wi-Fi before the stronger signal, and does it again after a loss. When
the keys are set, `Join.c` prints and notes `wifi joined, keys set, <band>, <n> dBm`, then `wifi traffic, <n> s, frames
in <n> out <n> dropped <n>, <n> of them with the link down` after 10, 60 and 600 s and then every 900 s up to 4200 s,
each with the line of the interrupts, the fault words and the window, and `wifi left, ...` with the same counts at a
loss. After three failed tries, one try without an end in 15 s, or three passes with no known network, the station goes
down for 60 s and then looks again: `wifi not joined, <reason>, <n> times, next look in 60 s`. The reason is
`wrong key`, `no answer or refused` or `no known network heard`, and a note comes only when it is another one than
before. The driver joins no network outside the list, and none that is open, hidden or WPA3 only. A known network with a
wrong key that the driver prefers keeps another one from being tried. The driver ends with `scan time` when a pass takes
longer than 30 s and with `station stopped` when its interface is up without running for 30 s. The first start with 8,
on 2026-12-31, joined a test phone's hotspot on 2.4 GHz at -38 dBm and had its address from DHCP at 56 s of uptime. In
the first minute 98 frames came in, 2781 went out and 7 were dropped, all within the first 10 s.

A frame from macOS goes on a list of up to 256 and from there, on the driver's own thread, into a buffer of the window.
A received frame is copied into a buffer of macOS and goes on a list of up to 1024, which `en0` gets once the driver's
lock is free. `package/network/FrameCount.h` hands the frames over one by one and counts them. macOS shows no frame and
no byte in for `en0` by itself: XNU leaves that count to its netif nexus, which stays idle for a driver of the older
output model like this one, so `Ethernet.cpp` adds both to the interface, and each frame taken for sending, while the
family counts the bytes out. A frame that finds its list full, or `en0`'s link down, is dropped, and counted, but for
macOS's own frames while the link is down. `en0`'s link goes up when the driver has joined and the notes about macOS's
updates and assistants have come (USB console), and down when the driver loses the network or ends.
`package/network/FrameList.h` and `LinkRule.h` hold these rules, and `scripts/ufs-cases/Frames.cpp` checks them at every
build.

`Host.cpp` reads `firmware/wcn7850_amss.bin`, `wcn7850_m3.bin` and `wcn7850_board-2.bin` from the GPU addon before the
chip is powered, and refuses the start without one of them or with another sha256. The payload check asks for the three
files with `tb321fu-wifi=4` to 8 and refuses them without. At every build `scripts/wifi-cases` runs 200000 steps on
packets of `Mbuf.c` against plain copies, also with no memory left, and counts every buffer at the end. The same program
runs `Scan.c` with networks, with none, with a scan that never ends, one that starts over and an interface that stays
up, and `Frames.c` with 20000 frames each way. A second program runs `Join.c` through a join, a loss, a wrong key, no
answer, no known network, a scan that never ends and a station that stops.

`Kernel.cpp` runs the driver on two threads of its own under one lock: one for its start, tasks and whatever may sleep,
one for the interrupt and the timeouts. Every wait of the driver ends within 30 s, and so does its start. The Wi-Fi
thread ends the driver and turns the chip off when the start fails, a driver thread gives no sign for 10 s, the link is
down for 3 s, the firmware crashes, a scan does not end or the station stops. From 6 on the same thread looks once a
second for a new link state and tells `en0`, and after the scan it prints the interrupts, the fault words and the use of
the window once more. After the start and after the stop one note counts the interrupts, `wifi irqs <n>`: `empty` with
no message in the receiver, `kept` with the message still there after its clear, `control` and `data` for the doorbells
of the two event rings, and `sleeps` for the times the driver sent the link to its low power state.
`package/wifi/bsd/WindowPool.h` hands out the window's pages, and `scripts/ufs-cases/WindowPool.cpp` runs 200000 takes
and gives at every build.

The driver must not print a network name, a hardware address or a key. `0002-no-network-names.patch` empties
`ieee80211_print_essid`, the one function that prints a name. The build reads every message of the patched files,
`Net.c`, `Scan.c`, `Frames.c` and `Join.c` that is not debug output, about 650 calls, and refuses a text argument it
does not know as harmless, a number whose name speaks of an address, a name or a key, and a file that turns debug output
on. In the built objects `ether_sprintf` and `ieee80211_print_essid` may only return, with no call and no load.

`0001-ring-positions.patch` changes `qwz.c` and `if_qwz_pci.c`. The chip writes its place in each ring to memory, and
the unchanged driver would follow a wrong place without end. The patch checks each place the driver follows. A place
outside the ring or between two entries, or more buffers handed back than were posted, prints one line and ends the
driver.

`0003-frames-not-sent.patch` frees a management frame the driver could not send, which would stay in the window for
good, and lets a finished transmission start the next one through `if_start`, so two threads never send at once.

The Adreno 750 GPU has no chip id register: its identity comes from the device tree. With `tb321fu-gpu=<n>` the late
probe also starts `package/gpu/Gpu.cpp` on a thread of its own. The thread climbs the GPU's power ladder to level `<n>`,
1 to 10, and prints one `tb321fu gpu: level <n> ok, ...` line per level, or `refused (<reason>)` on the level that stops
it. Every level but 3 starts with a `tb321fu gpu: level <n> start` line. Level 1 only reads: the GCC's GPU clock
branches and its GPLL0 vote, the GPU clock controller's power and clock registers when its configuration clock counts as
on, the state of the apps RSC's DRV 2 and its TCS 0, whether the GIC has the apps RSC's interrupts enabled, and the CX
level resource `cx.lvl` in the AOP's command database. Level 2 turns the configuration clock `gcc_gpu_cfg_ahb_clk` on,
as Linux's clock driver does at start, and it has no clock source to set. It then reads the GPU clock controller's words
and the configuration clock again, and refuses only when the enable bit stays clear, the configuration clock or the CX
power word reads ffffffff, or a window does not map. Under hardware clock gating the configuration clock reads as off
while nothing uses it, so with its enable and gating bits set it counts as on at levels 1 and 2, as in Linux, which
never reads its off bit. Level 3 votes `cx.lvl` through TCS 0 at 0x180, the level the tablet's own device tree gives the
GPU clock controller's CX supply, only when `cx.lvl` lists that level and none of the apps RSC's interrupts is enabled.
It then powers the GPU's CX domain and turns on the GPU SMMU's clocks in its device tree order. Before the AHB clock it
sets the GPU clock controller's hub clock to 200 MHz from GPLL0, the rate Linux's GPU driver sets for this GPU. Its AHB
step line also shows `gpu_cc_crc_ahb_clk`, `gpu_cc_hub_aon_clk`, `gpu_cc_hub_cx_int_clk`, `gpu_cc_cxo_aon_clk` and
`gpu_cc_demet_clk`, read before the AHB clock's write. Linux sets the AHB clock's enable bit, waits 10 us and reads
nothing back, and on this tablet Linux runs the GPU's management unit (GMU) and the GPU SMMU while that bit reads clear.
So level 3 counts the AHB clock as on when its word is not ffffffff and its off bit is clear, and it prints the enable
bit without testing it. That test and the order of the SMMU read follow breezeczz/UniXNU-caihong: the read starts with
the first identity register and refuses when it reads 0 or ffffffff, before the other two identity registers and the
control and fault registers. Linux's probe of this SMMU finds 24 stream match groups and 22 context banks, the low bytes
of the first two identity registers.

Level 4 votes the MX level resource `mx.lvl` at 0x180 the same way, the level the tablet's own device tree gives the GPU
clock controller's MX supply. It then starts the clock controller's PLL1 at Linux's configuration, 520 MHz, unless it
already runs locked at that rate. A PLL1 locked at another rate, or under the FSM vote, refuses. The level then sets the
GMU clock to 260 MHz from it and turns on the GMU's clocks. Level 5 holds the GMU's CM3 core in reset and maps the GMU's
five buffers at Linux's addresses through context bank 1 of the GPU SMMU, for stream 5, with 4 KiB tables built by
UniXNU's ArmSmmu4K kit. Level 5 writes the bank's ACTLR as 0x32b, the value of the tablet's own device tree, before it
enables the bank. Level 6 reads `firmware/gmu_gen70900.bin` from the GPU addon and refuses it unless its mode, size and
sha256 are the pin of `check-tb321fu-payload.py`. Level 6 then loads the firmware into the GMU's memories, sets up the
GPU's RSC and the GMU as Linux's `a6xx_gmu_fw_start` does, releases the CM3 and starts the HFI queues. After the release
it reads the GMU's and the SMMU's fault registers at once and 1 s later, and an SMMU fault outranks every other refusal.
FSR words pass on the fault mask Linux tests, so a FORMAT field alone is no fault.

Level 7 sends the GMU the HFI messages MicroOS's Linux kernel sends this firmware once the GMU runs, without ACD and
IFPC: the performance table voted from the command database's GX, MX and CX levels, the bandwidth table voted from its
bus resources, CORE_FW_START and START. Each one must be acknowledged. Level 7 then votes the performance level that
`tb321fu-gpu-level=<n>` names, 1 to 11, or performance level 1, 231 MHz, without it, and asks the GMU to raise GX, the
GPU's own power domain. The vote carries the DDR bandwidth word Linux works out for that performance level: the place of
its peak bandwidth in the bandwidth table, and a quarter of that peak over the table's top, scaled to 0xfffe.
Performance level 1 gives `097f0101`, 8, at 680 MHz, gives `37550105`, and 11, at 834 MHz, gives `3fff0106`. Any other
value of the argument, or a peak the table lacks, refuses level 7. Level 7's step 4 line prints the performance level,
the word and its GX vote. Level 8 calls TrustZone's GPU_INIT_REGS and brings up context bank 0 of the GPU SMMU, for
streams 0 and 1, with UniXNU's Adreno740 GPU context: five buffers for the command processor at fixed addresses, with
Linux's permissions, so no user command stream reaches the ring, the memptrs or the power up list. Level 8 then writes
the GPU's registers in Linux's order, loads `firmware/gen70900_sqe.fw` from the GPU addon at its pin into the command
processor and attaches UniXNU's ring. Last, UniXNU's CP_INIT runs on that ring. Level 8 passes when the command
processor has read the ten dwords of its ring, the GPU is idle by Linux's checks and the GPU's unmasked interrupt status
has no fault bit set. The level masks the GPU's interrupts, so the hang detect bit of the masked status is only read.
Every read of a GX register comes after a check that GX is on. The GX request stays held from level 7 to the ladder's
last level, and a level that refuses releases it.

Level 9 loads the GPU's zap shader, `firmware/gen70900_zap.mbn`, the tablet's own Lenovo signed file, from the GPU addon
at its pin, and checks its ELF headers as Linux does. It asks TrustZone whether PAS_AUTH_AND_RESET is available, then
votes the bandwidth of the crypto engine's path to DDR, as Linux's SCM driver does around these calls, and holds that
vote for the rest of the boot. TrustZone then takes the image in three PAS calls: the metadata, the memory region at
0x9b09a000, and the authentication, once the level has copied the image into that region. Last, the level takes the
command processor out of secure mode with CP_SET_SECURE_MODE 0 on its ring. It passes when every PAS call answers 0, the
command processor has read the twelve dwords, the GPU is idle again and its unmasked interrupt status has no fault bit
set.

Level 10 publishes the Metal device WindowServer looks for. The level loads IOGraphicsFamily, registers UniXNU's
`AGXAccelerator`, an `IOAccelerator` that names the `NativeAdrenoMetal` bundle, and attaches UniXNU's submission object
to the ring. The level then checks with two copy tests that the GPU sees the CPU's cached writes, and only then maps
memory coherent. Then the level attaches the GPU's interrupt, publishes UniXNU's `NativeAdrenoGpu` service, which first
checks that the command processor switches page tables itself, unmasks the GPU's interrupts and registers the
accelerator. Each process that opens it gets its own GPU address space. IOKit holds a connection's lock for reading
while one of its calls runs, and takes the lock for writing to map or unmap a buffer. A wait for a GPU job gives the
lock back while it sleeps, so mapping a buffer does not wait for the job. Every 10 s after that the kernel prints
`tb321fu gpu: metal` lines: each new opener with its sandbox verdicts, the client counts, the fences and interrupts, the
memory each client holds, each calling process's calls entered and returned with its oldest call in flight, the imports
and their owners, the VM's page counts, the ring's pointers with the GPU's cycle, busy and always on counters, 32 reads
of `RBBM_STATUS` 1 ms apart while GX is on, each counted by whether a job was pending and which blocks were busy, with
bit 0, the CX AHB master, left out of the idle test, and how many reads had bit 0 clear, the GPU jobs by run time with
the 8 longest, the jobs and GPU time of WindowServer and of all other processes, and the near misses, the hang checks
that found the next job running 500 ms or more with no job retired in that time. A GPU hang prints a `tb321fu gpu: metal
fault` line, then the job it hung on, the GPU's live registers when GX is on, the command processor's state at the stall
and 16 ring words around its read pointer, and ends the GPU for the boot, since the port makes no GPU reset.

Before each step that touches the hardware, levels 3 to 10 print a `tb321fu gpu: level <n> step <m> <name>, ...` line
with the values it starts from, seven of them at level 3. The ladder does not wait after a line, so a step that stops
every core at once can end the console before its own line. The steps follow Linux's GCC, GPU clock, power domain, RSC,
SMMU and GPU drivers, but for the MX vote and the ACTLR value, which come from the tablet's own device tree, and for
what levels 7 to 10 take from breezeczz/UniXNU-caihong: GPU_INIT_REGS after GX is on, the perf vote at the lowest level
by default, context bank 0 through UniXNU's GPU context with no stall, ASID 2 and 39 input bits, the zap's cached
metadata buffer and the readback of its copy, and the Metal device's publish order, interrupt handler and copy tests.
Levels 8 and 9 leave the GPU's interrupts masked, and level 10 unmasks them. Every line fits in the 255 bytes the USB
console keeps of a kernel line.

The touch controller is a Novatek NT36523N on GENI serial engine 4 (SE4) at 0xa90000, with its interrupt on TLMM GPIO
162 and its reset on GPIO 161. SE4's FIFO interface is disabled on this tablet, so Linux runs it in GPI DMA mode on
GPII 2 of the GPI engine at 0xa00000, and so does the port. With `tb321fu-touch=1` the display probe loads IOHIDFamily
before it registers its classes and registers the `Tb321fuTouch` class in the same step, as it does for
IONetworkingFamily. The late probe then starts `package/touch/Touch.cpp` on a thread of its own. Without the argument
nothing of touch runs.

The thread waits up to 120 s for the GPU ladder to end, since both vote through TCS 0 of the apps RSC, and refuses
unless the ladder passed level 3, whose CX vote SE4 runs under. The thread takes the 128 KiB DMA buffer, its IOVA base
0xfffe0000 and the two SMMU streams ShengUfs set up for it (below), and maps no SMMU page itself. Every address the
thread gives the GPI is an IOVA, the base plus the part's offset in the buffer, so every high word is 0. The thread
then reads the SMMU's global fault status and both touch banks' fault words once through ShengUfs and prints them.
Before any write it reads the APPS vote word and the halts of SE4's three clock branches, the DFS words of SE4's clock
source, the pins, and whether the GIC has the interrupts of SE4, GPII 2, GPIO 162's PDC pin, the SMMU's global fault
and the two touch banks enabled. Then the thread votes the floor of the `QUP1` bus and the `qup-config` and
`qup-memory` paths through TCS 0, turns on each SE4 clock branch that reads off through the vote word, sets the SPI
pins and GPIO 162, and brings up SE4 and GPII 2 with Linux's words in Linux's order. GPII 2's status words are polled
in place of its interrupt, which stays off. Every transfer is a GPI transfer in Linux's form, at 9.6 MHz by Linux's
clock table rule.

Linux votes all three of SE4's interconnect paths at 1 kBps before its first transfer. The `QUP1` floor carries
`qup-core`, and `bcmPaths` in `package/gpu/Gpu.cpp` writes the seven BCMs the other two paths cross, SH1, CN0, SN2, SN0,
SH0, MC0 and ACV, in one TCS 0 send in VCD order. Each word is Linux's value for 1 kBps from the BCM's unit and width in
cmd-db, raised field by field to the last word one of the port's own votes wrote with its command done. `Gpu.cpp` keeps
those words in a ledger, and a refused send leaves none for any BCM it carried. A bandwidth BCM with no such word is
written at the top, 0x3fff, since the port reads no BCM back from RPMh. The thread prints Linux's values and each BCM's
ledger word, written word and source.

Before the first transfer the thread binds itself to core 5. A transfer is given up only after 200 ms and twice its own
time spent looking for its end: a step of over 1 ms between two looks counts as 1 ms, and the last look comes after that
time, so a thread that is held for a second finds a transfer that ended meanwhile. The controller is asked once, with no
second try. Two looks 100 ms or more apart print a line. No step waits for the USB console, so touch needs no
`usb-console=1` and no host at the cable.

The first transfers read the controller's identity, state and version, with no write. A controller that already runs
takes no upload. Otherwise the thread reads `firmware/novatek_ts_boe_fw.bin` from the GPU addon, refuses it unless its
mode, size and sha256 are the pin of `check-tb321fu-payload.py`, and loads it with the controller's upload sequence.
Then the thread arms GPIO 162 to latch rising edges, polls the latch every 4 ms and reads one frame per latch. Between
two latches it sends nothing. The controller runs from its own RAM and can reset itself. From then on every frame holds
0xfd or 0xfe and no finger, until the firmware is loaded again. After three such frames in a row the thread lifts every
finger, loads the firmware again with the same upload and prints a `tb321fu touch: controller reset` line with the
frame's byte, the number of loads so far, the result and the uptime. For 0xfe it first stops the controller's processor
and clears its error flag, as MicroOS's driver does. A load that failed is tried again after 2 s unless a finger comes,
and after five loads in a row without 10 s of rest the thread waits 60 s before each further one. An SPI error in a
frame read lifts every finger and stops touch for the boot. Of 20 boots with touch, two had such a reset, about 200 and
620 s after the upload (2026-12-28).

`tb321fu-touch-reset=300` makes the driver meet such a reset on purpose, once, 300 s after it is armed. The thread sends
Novatek's restart command for the controller's processor and loads nothing itself. When no load followed within 3 s it
overwrites the first 4 KiB of the running firmware, and when that brings none either it asks for the load itself. Each
of these three ways prints a `tb321fu touch: reset test, way` line. A load is good when the count of reset frames then
stands still for 3 s, and the thread sends the pen mode command of MicroOS's driver: the running firmware clears the
command once it has taken it. The `reset test done` line and `test` and `command` of the `[touch]` row give the way that
led to the load, 3 when only the thread's own request did, and 0 for a command that was taken. That proves a running
firmware, not that the panel senses a finger. Stages 7y-first to 7y-load may carry the argument.

Every report costs WindowServer's swap thread a pass of its own, about 1.2 ms, and a finger brings two of them a frame
(2026-12-28). With `tb321fu-touch-frame=1` a finger that only moves waits: the thread keeps its newest place and reports
it at the next accepted swap, which wakes the thread, after 16 ms at the latest, or at once when a swap came since its
last report or none for 25 ms. A finger that comes down goes at once, and a lift goes at once after the place the finger
had last. Such a report carries the time the place was read, so the speed at the lift stays that of the finger. A
scripted drag follows the frames only with `frame` in its line, so one start can compare both, and holds back no other
finger without it. The display tick of `vsync=` is no signal for this: WindowServer asks for none (`ticks` is 0 in every
start up to 2026-12-30). Stage 7y-restart alone may carry the argument, and without it nothing is held.

With the argument a mark of the test script also gets a row `began without a touch report`: of the frames with a finger
down and a report in the 100 ms before the last accepted swap, those with no report from 12 ms before that swap to 5 ms
after it, for frames up to 25 ms after the last one and for those 25 to 100 ms after it. A frame before which the swap
thread did not sleep is left out, as in the waits. The swap thread sleeps about 5 ms after a swap (2026-12-30), so a
report in that stretch can still reach the next frame. `scripts/ufs-cases/TouchPace.cpp` runs the rules of both at every
build.

At the first accepted swap the thread waits up to 5 s for `IOHIDResource`, then attaches the `Tb321fuTouch` HID device
to it, starts it and registers it. A device that does not read registered within 5 s stays registered for IOKit's
matching, and the thread refuses `hid device`. The device is a built in touch screen of ten fingers, each with tip, in
range, confidence, contact id, X and Y, in the controller's raw range of 16000 by 25600 over 118 x 190 mm. With
`fb-turn` the thread turns each contact as the copier turns the frame, and the device's ranges and lengths of X and Y
change places. A read of its feature report 2 gives the maximum of 10 contacts. Every contact goes to macOS at its place
on the whole panel, also when the display shows a frame smaller than the panel (Kernel): macOS knows where that frame
lies and drops a finger that comes down beside it (`[Letterbox]` lines of WindowServer, 2026-12-28). The device's
`displayUUID` and `kUSBContainerID` are the display's `IOMFBUUID`. A thread of its own then sets `Built-In`,
`DisplayIntegrated`, `displayUUID` and the Digitizer usage pair on the first IOHIDEventDriver below the device and on
that driver's provider, as UniXNU-sheng's HID probe does, until that service has been registered for 10 s, 180 s at
most, and then names the classes below the device.

Each step writes a `tb321fu touch:` line to the kernel log alone, not to the panel or the USB console: XNU's `printf`
makes the thread that prints also draw what other threads have waiting, 2 KiB or more, and one line of text takes about
11 ms on this panel. Only the `armed` line and a refusal, `tb321fu touch: not started (<step>)`, are printed. The `up`
line after `armed` gives the uptime, the time touch took, the longest time between two looks at a transfer and how long
the `armed` line held the thread. A GPI command or transfer that fails prints a `tb321fu touch: gpi fault` line first,
with the SMMU's global fault status and both touch banks' fault words, which ShengUfs reads under its host lock, the
return of that read, and GPII 2's status words, `TYPE_IRQ`, its write place in the event ring and the thread's read
place. Once armed the thread prints its frame, report, fault and reload counts every 10 s, the first 64 contacts down
and up, and a tap line for each finger that lifts: where the finger went down, how long it stayed, the longest distance
from that place, the most fingers down at once and how many tap lines were left out. Places and distances are in the
device's range. At most 5 tap lines a second and 400 a boot are printed. `package/touch/TouchProtocol.h` holds the parts
with no hardware access, for host cases: the frame parse, the DFS rate, Linux's clock table and the SPI divider, GPII
2's words and the context readback, the TREs and their ring positions, the IOVAs, the event walk, the wait for a
transfer, Linux's values for the two paths and the words written for them, the touch banks' interrupts, the firmware's
segment table, the reset count and the times between two loads, the reports, the tap records and the descriptor.
`Tasks.c` binds the thread to its core, as it binds the display copier. `scripts/build-tb321fu-legacy-display.py`
compiles `Touch.cpp` with Apple's IOHIDFamily-2238.120.5 headers at commit e31e90a2 before the macOS SDK's
Kernel.framework headers, since the SDK's `IOHIDDevice.h` includes three headers the SDK lacks, and with the register
names of QcomGeniSpi's `GeniSpi.h`. The build compiles none of QcomGeniSpi's code and binds `Tb321fuTouch` to macOS
27.3's IOHIDDevice with `scripts/hid-device-26C5035r.json`, as it binds the Ethernet controller.

launchd's `mount-phase-1` and `mount-phase-2` boot tasks run `apfs_boot_util`, which mounts the root container's role
volumes and creates the VM volume when it is missing. Here the root container is the read only OS image and holds no
other volume. So Apple's tool fails to create the VM volume and aborts, and launchd panics 3 s later (stage 6a,
2026-12-09). The kernel mounts Data itself, and `/System/Volumes/VM` is a firmlink to `/private/var/vm` on Data. With
`apfs-boot-shim=1`, after the Data mount, the kernel writes the payload's GPU addon below `/private/var/ngpu` on Data.
The kernel then shows `/private/var/ngpu/bootshim` over `/System/Library/Filesystems/apfs.fs/Contents/Resources` as a
read only union, and prints `owner Data: apfs_boot_util shim stage <n>, status <n>`. Stage 5 means the union is mounted,
the sealed `apfs_checkseal` is still visible through it and an `apfs_boot_util` is visible through it; the tool's own
phase line shows that it is the owner's. This is UniXNU's `macos-apfs-boot-shim.patch` in the profile's series. The
owner tool, UniXNU's `scripts/macos-boot-shims/apfs_boot_util.c`, prints one `apfs_boot_util (owner): phase` line and
returns 0, at `mount-phase-1` with `phase 1` and at `mount-phase-2` with `phase 2` (stage 6c-first, 2026-12-09). The
tool's CDHash is in the payload's trust cache (CI). Stages 7l-first to 7x carry `gpu-addon=1`: the kernel then
writes the addon's `GPUBundles/` files, the Metal bundle and its `NativeAdrenoMetal.publish` marker, to
`/Library/GPUBundles` on Data, protects them, and prints `owner Data: GPU addon <n> files, ...`. No other stage carries
`gpu-addon=1` or a `GPUBundles/` file.

UniXNU found that the sandbox of some programs, such as Safari's `com.apple.WebKit.GPU`, lets them load a Metal driver
only from `/System/Library/Extensions`. Its `macos-gpu-bundles-sandbox-map.patch` leaves the sandbox out when a program
reads, lists or maps a file below `/Library/GPUBundles` that root owns, that carries the restricted flag and whose mode
lets no one else write. The directory itself needs no such flag. A shared writable mapping still asks the sandbox. AMFI
and every other policy check these files as before. `gpu-bundle-mmap=0` turns it off.

The build exports ShengUfs at its pin and applies each patch of `patches/ufs/series` to it alone, or on the one patch
its recipe entry names, then all of them. The recipe lists by patch name the lines each patch may change at the pin, and
a patch staged on another one has a second list in that staging's line numbers. The build refuses a patch that changes a
line outside its ranges, and four fixture patches at every build: a change to `RootLayout.h` line 108, a line added
inside `hostStopQueue`, a change to the store write at `NativeUfs.cpp` line 1328, and a line added inside `hostInWindow`
at `RootCommands.h` line 278. `0006-tb321fu-touch-translate.patch` is staged on `0005-tb321fu-touch-stream.patch`, since
it changes lines that patch adds, and `0008-tb321fu-wifi-stream.patch` on both.

- `0001-tb321fu-mmio-single-access.patch`: every register read is one `ldr` and every write one `str` of a register,
  at a register offset with no writeback. At stage 4 a load with writeback from an SMMU register faulted.
- `0002-tb321fu-host-checks.patch`: before the driver reads the UFS host, it runs the power and clock test of probe 2
  on the UFS_PHY power domain and the AXI and AHB clock branches and refuses to go on when one is off, then refuses a
  host in MCQ mode (`MEM_CFG` bit 0), since the driver rings the single legacy doorbell. Its lines in `RootQueue.h` go
  after line 2 and nowhere else. Probe 2 also prints `MEM_CFG`, the auto hibernate timer, both doorbells and the
  capability bits 24 and 29.
- `0003-tb321fu-probe-readout.patch`: probe 7 plans the UFS stream's SMMU route for a DMA buffer of the size the root
  path takes, writes nothing, and prints the plan, every valid stream group and context banks 63 to 70. Probe 10
  prints the group and bank its route took, and probe 11 every window and data object of the root image.
- `0004-tb321fu-host-lock-busy.patch`: every read, write and cache sync waits for the host lock. After a panic the other
  cores are stopped and one of them may hold the lock, so a command leaves it alone: it waits for the command in flight,
  10.1 s at most, and returns busy before it touches the host when that one does not end. Under the lock each command
  checks again that the host is ready and not poisoned, and a write that its blocks are inside an open window. Both
  window opens take the lock too. At the pin a write or a sync after a panic went on without the lock, and the opens
  took none. `scripts/ufs-cases/HostLock.cpp` checks the rule, and the build stops when the same case passes against the
  series without the patch.
- `0005-tb321fu-touch-stream.patch`: with `tb321fu-touch=1` the driver also allocates the touch thread's 128 KiB DMA
  buffer and gives the GPI's stream 0xb6 a bypass context bank of its own, with ShengUfs's own planner and readbacks,
  right after the UFS stream's and with the UFS queue stopped. ShengUfs's own note says the stream match groups are not
  safe to touch from another thread later. The driver prints a `NativeUfs: touch stream` line before its first SMMU
  write for it. A plan or readback error is kept for the touch thread and never stops storage.
  `native_ufs_touch_faults` reads the SMMU's global fault status and the touch bank's fault words under the host lock
  and writes nothing. `scripts/ufs-cases/SmmuPlan.cpp` plans 0xb6 after the UFS stream's group 105 and bank 69 and
  gets group 104 and bank 68, and plans `conflicting UFS stream mapping` for a firmware match of 0xb6 and for a masked
  one.
- `0006-tb321fu-touch-translate.patch`: with `tb321fu-touch=1` the driver gives the GPI's two streams translating
  context banks in place of 0005's bypass bank: 0xb6, which fetches the rings and writes the events, and 0xa3, which
  moves the transfer data. Each stream takes the next free bank down from the top, and a mapping of its own stream
  elsewhere ends its plan. Before any write the driver refuses a bank the boot chain left translating with the planned
  bank's ASID. For each stream it then routes the stream to its bank with ShengUfs's own code, clears the bank's
  ACTLR.CPRE and fault status as Linux's SMMU reset does, and writes Linux's stage 1 words from UniXNU's ArmSmmu4K kit,
  with the bank's TLB invalidated before SCTLR. The kit's validator checks every word read back, the driver reads the
  stream's route back last, and the CPU walks the page tables from TTBR0 as read back. The tables take one 32 KiB area,
  four pages a bank. The 0xb6 bank maps 0xfffe0000 to the event ring and 0xfffe1000 to the channel rings, and the 0xa3
  bank maps 0xfffe2000 to the RX data and 0xffff0000 to the TX data, read only. No other page is mapped. A refusal
  before the translating SCTLR takes the stream's group out again. The driver prints a `NativeUfs: touch stream` and a
  `NativeUfs: touch bank` line for each stream, the second with the valid bit of the stream's SMR, and the extra stream
  path writes its own bank's words through the same function. `native_ufs_touch_faults` reads the global fault status
  and both banks' fault words. `scripts/ufs-cases/SmmuPlan.cpp` plans 0xb6 at group 104 and bank 68 and 0xa3 at group
  103 and bank 67, and `scripts/ufs-cases/SmmuTranslate.cpp` checks each bank's writes in their order, the refusals, the
  readback rule and the walk over the kit's tables.
- `0007-tb321fu-internal-disk.patch`: each window's disk carries `Protocol Characteristics` with `Physical Interconnect
  Location` set to `Internal`. `diskarbitrationd` counts a disk without it as external and unmounts its volumes while
  nobody is logged in. The App cryptex, which the boot mounts at its own path, was unmounted that way and mounted again
  at `/Volumes/AppCryptex` after the login (logs of 2026-12-29). With the property it stays mounted. The Dock shows a
  question mark for Safari with it too (three boots of 2026-12-30), a picture stored before (USB console). The build
  checks that `NativeUfs.o` and `NativeRamBlock.o` hold the three texts, and refuses the same objects with `External`.

- `0008-tb321fu-wifi-stream.patch`: with `tb321fu-wifi=3` or more the driver gives the Wi-Fi chip's stream 0x1401 a
  translating context bank of its own, with the same functions and at the same moment as touch's two, while the UFS
  queue is stopped. The tables take 50 pages for a window of 96 MiB at 0x10000000 to 0x15ffffff, and no page is mapped
  in it. The Wi-Fi thread fills the leaves in later, which needs no SMMU register. The driver walks the empty tables
  from TTBR0 as read back and prints a `NativeUfs: wifi stream` and a `NativeUfs: wifi bank` line. A refusal is kept for
  the Wi-Fi thread and never stops storage. `native_ufs_wifi_faults` reads the bank's fault words under the host lock
  for the line a start of the driver prints. `scripts/ufs-cases/WifiStream.cpp` runs the plan beside the streams of
  storage and touch, every register write, the walk, and compares the filled tables with those of the ArmSmmu4K kit.

The archive also holds UniXNU's NativeRamBlock with the five patches of `patches/ramblock`:

- `0001-tb321fu-store-write-through.patch`: ShengUfs at its pin has no cached store write, so the patch takes out that
  import and the write back path, and the Data store always writes through. The build also compiles the file without
  the patches, and the symbol check refuses it.
- `0002-tb321fu-store-stops-the-boot.patch`: with `sheng-data-persist=2` the boot stops with a `NativeRamBlock:
  persistent store state <n>` panic when the store was not opened (0), was refused or did not open (4), holds no Data
  of this seed and no reset was asked (7), or failed a write or read (5, with the read or write, its size and its Data
  offset). Without it NativeRamBlock runs Data from the seed alone, or fails the request and every later write. The
  build checks that one stop ends the store open and one sits in the direct I/O path's error branch, and
  `scripts/ufs-cases/PersistStop.cpp` checks the rule.
- `0003-tb321fu-store-counters.patch`: each store commit adds its pages to the write count and then publishes the
  present count with a release store, both under the commit lock, through the new `PersistCount.h`. Direct requests no
  longer count their pages or publish the present count at their end, and the gated path publishes it with a release
  store after its add. `package/BootLog.c` loads the present count with acquire before the write count and prints the
  two loads, so in each `D st=3` row `pres` is at most `wr`. The build checks six parts of that rule and refuses the
  pin, a commit counted outside the lock, a commit with its two counters swapped, a relaxed publication, the plain loads
  of `scripts/ufs-cases/bootlog-plain-loads.txt`, the two loads swapped and a row that prints the counters in place of
  the loads. `scripts/ufs-cases/PersistCount.cpp` checks the counts over two interleaved requests, a rewrite, a partial
  page across a page edge and a failed bitmap write.
- `0004-tb321fu-store-reset-header.patch`: a reset of the Data store first writes an empty header, then clears the
  bitmap and writes the new header. A reset that is cut no longer leaves a store that starts with some of its pages
  gone. `scripts/ufs-cases/PersistReset.cpp` cuts a reset at each of its writes, starts a store three times and starts
  it with another seed.
- `0005-tb321fu-internal-disk.patch`: the Data disk carries the same property as the windows of
  `patches/ufs/0007-tb321fu-internal-disk.patch`.

The build then runs ShengUfs's host checks and its own (`scripts/ufs-cases`) with AddressSanitizer and
UndefinedBehaviorSanitizer, plans the UFS stream's SMMU route and the touch streams' after it from the stage 5a-smmu
readout in `scripts/ufs-cases/smmu-5a-smmu.txt`, disassembles the two register accessors, requires `NativeUfs.o` to
reference `ArmSmmu4KBuild`, `ArmSmmu4KEncodeContext` and `ArmSmmu4KValidateContextReadback` as undefined symbols and to
define none of them, refuses the `kit-calls-missing` fixture that lacks one, checks the archive's symbols, and exports
and patches the pin again to compare every file with the stage it compiled `NativeUfs.cpp` from. The build compiles
`NativeUfs.cpp` with the headers of the UniXNU checkout's `kits/ArmSmmu4K`, and the kernel links the copy of the kit the
display archive compiles. The archive carries the public key of `scripts/policies/26C5035r`. Each header there must name
its profile volume's UUID and image sha256 and cover the size its verification record checked.

## Payload

From the UniXNU checkout, with the files of the kernel, data-seed and trustcache artifacts decrypted, each with `age -d
-i <key> -o <file> <file>.age`. The kernel arguments of `board.toml` carry `usb-console=1`, so a payload built from them
fits stages 4 to 7x (Stages); a `--kernel-arg` replaces the board argument of the same name and removes none, so
`routine` takes a copy of `board.toml` whose `kernel_args` have no `usb-console=1`, and `-noprogress` in place of `-v`
and `vc-text=1`. The kernel then draws nothing on the panel, which keeps the boot menu's picture until macOS draws, and
the kernel log still goes to the log window. With neither, XNU draws its own progress bar, and nothing stops it when
macOS takes the panel. Drawing takes about 11 ms a line once the text scrolls, and the kernel's main thread draws much
of it (2026-12-29).

The kernel of stages 3 to 7x, those from 7y-first on left out, carries the entry probe's bars: blue at kernel entry with
the MMU off, magenta right before the MMU is on, below DarwinBoot's green band. `scripts/prepare-tb321fu-kernel.py`
makes it from the plain `kernel.macho`: UniXNU's `patch-xnu-entry-probe.py`, then UniXNU's source crypto seal with the
payload's kernel arguments, then the LZMA pack. The script refuses anything but an arm64e kernel collection, and a seal
that fails stops it. `unixnu build payload` then takes its output with the same `--kernel-arg` list, and
`check-tb321fu-payload.py --prepared` takes its report (`kernel-probe.lzma.json`) and refuses a payload whose arguments
or kernel differ from what was sealed. Stages 3 to 7x need the report, and the check refuses a kernel probed with
anything but the bars alone (`--no-reset`). Stages 7y-first to 7y-load and `routine` take a kernel with no bars, made
with `--no-bars`, which leaves the probe out. Stage 4:

```
../UniXNU-tb321fu/scripts/prepare-tb321fu-kernel.py kernel.macho kernel-probe.lzma --unixnu . --uefi ../uefi-sheng \
  --kernel-arg autoreset=180
UNIXNU_UNIQUE_CHIP_ID=$(cat ~/keys/tb321fu/unique-chip-id) ./unixnu build payload -D ../UniXNU-tb321fu \
  --os macos-27.3-26C5035r --kernel kernel-probe.lzma --trust-cache trustcache.bin --data-ramdisk data.dbr \
  --kernel-arg autoreset=180
../UniXNU-tb321fu/scripts/check-tb321fu-payload.py out/tb321fu/macos-27.3-26C5035r/tb321fu_macos/payload/payload.img \
  --stage 4 --unique-chip-id-file ~/keys/tb321fu/unique-chip-id --prepared kernel-probe.lzma.json
```

Stage 4-smp takes `--kernel-arg smp=1` in both argument lists, `--stage 4-smp`, and `source = "device:dts/tb321fu.dts"`
in `[device_tree]` of `board.toml`, the device tree with all eight cores. Stages 7o-first to 7x take the same
device tree.

`unique-chip-id` is a random 64 bit value made once for this tablet and kept outside every checkout. The keychain key
derives from it. It is in no repository and no CI run, and the payload and the boot image that carry it are not
published.

The payload's device tree names the Data seed `PackedRAMDisk` (`packed_data_ramdisk` in `board.toml`): DarwinBoot hands
the packed file to the kernel, where a dense copy would take the volume's whole container. `check-tb321fu-payload.py`
refuses a DBRDISK1 seed without that record. `persistent_data` keeps `ephemeral-storage` out of `/chosen`, which UniXNU
sets for a Data seed otherwise, and stages 7y-first to `routine` refuse a payload that has it. The check reads the seed
each entry's `initrd` names: at stages 6a and 6b it refuses one above 1 GiB, and at 6c-first to 7x and `routine` one of
2 GiB or less.

The payload's device tree also sets `/chosen` `kernel-ctrr-to-be-enabled` to 0 (`[adt.chosen.u32]` in `board.toml`).
iBoot writes it on Apple SoCs. This SoC has no CTRR, and XNU's dtrace start asserts without the property.

`/defaults` `vmm-present` is 1 (`[adt.defaults.u32]`). This SoC has no Apple PMGR, and with it AMFI waits for none.
`unixnu build payload` then builds a storage root payload with the packed kernel. macOS also reads it as running in a
virtual machine.

`/defaults` `kern.maxvnodes` is 132096 in the same table, the number XNU computes for a full 8 GiB of memory. The kernel
is built for UniXNU's BCM2837 machine configuration, which caps the vnode table at 1024. The macOS desktop needs more,
and with 1024 a kernel with jetsam killed daemons for vnodes from about 5 minutes into the boot. XNU reads this value
before it applies that cap. The number also bounds the files whose contents stay in memory: a file whose vnode goes to
another file has to be read again. The table of file names is sized from it when XNU starts its file system layer, 2 MiB
here. Before it builds the boot shim, the package workflow checks that `check-tb321fu-payload.py` takes a `/defaults`
node with 132096 and refuses one with 1024.

`tb321fu-no-jetsam.patch` takes `jetsam` and `phantom_cache` out of that machine configuration, as Apple's
`MASTER.arm64.MacOSX` leaves them out. A kernel with jetsam counts only free pages and file pages as available. While
these are low it ends idle daemons with no pause, however much could still be compressed or swapped, and it kills
daemons when vnodes run out. In the first start with the load of stage 7y-load (12 GiB, 2026-12-31) it ended about 3500
daemons in 11 minutes, launchd started them again at once, the load stood nearly still, and nothing was swapped.

Without jetsam the kernel follows Apple's rule for Macs. When less than half of the memory that is not locked is left
outside the compressor, it ends idle daemons, one a second. Below 40 percent it writes to the swap files. When the
compressor or the swap files are nearly full it ends idle daemons with no pause and then takes the action for a full
swap: it kills a process that holds more than half of the compressed pages, or acts on one marked for it. With several
large processes of a similar size it finds none, and page faults wait until a process ends. With the boot argument
`-kill_on_no_paging_space` the kernel kills processes from the lowest priority up once no space is left, idle daemons
and apps first. `vm_max_num_swap_files=<n>` changes the number of swap files, five at most without it. Each takes about
1 GiB of kernel address space, so a large number stops the boot. An open that finds no vnode fails with `ENFILE` after a
wait of 0.1 s. `memorystatus_control` answers `EINVAL` for the high water mark and the limit of one task, the conversion
and the rearming of a limit and both calls on swappable coalitions, as on a Mac.

The freezer stays in the configuration, although Macs have none, because only with it the compressor leaves swapped
pages out of its limits. UniXNU allows five swap files of 1 GiB, and without the freezer their pages would count against
the same limit as those in memory. The patch takes out the freezer's two calls for a kill at that limit: a page fault on
a swapped page would ask for a kill, find no idle daemon and try again without end. It also lets the compressor hold
almost four times the pages of the 8 GiB window, counted before compression, in place of once, since at once the limit
is reached before swapping starts, and a kernel with jetsam asks for kills at the limit in place of swapping. The kill
of a process with more than half of the compressed pages compares it with all of them, the swapped ones included. The
patch defines `memorystatus_swap_all_apps`, which the freezer reads and XNU defines with jetsam alone. The kernel check
refuses a kernel that still holds `_memorystatus_kill_on_vnode_exhaustion` or `_vm_thrashing_jetsam_done`, which jetsam
alone brings. The swap files are not encrypted, unlike a Mac's. The limit for locked memory is 73 percent of the 8 GiB
in place of 80, as on a Mac.

`/product` `artwork-device-subtype` is 0 (`[adt.product.u32]`), and `has-round-cornered-mac-display` and
`partially-occluded-display` are taken out (`[os_overrides]` `remove`). The profile's Mac17,11 is a MacBook Pro with a
camera cutout and round corners. With its values macOS draws a black pill at the top centre and keeps menu titles out of
its way, and this panel has neither cutout nor round corners. `oled-display` and `supports-burnin-mitigation` are taken
out the same way, since the panel is an LCD. The product type stays Mac17,11. At stages 7y-first to 7y-load and
`routine` the payload check wants it so.

The payload carries the root policies as `kernel.macho.vroot` (`root_policies` in `board.toml`). Every payload build
takes `root-policies.bin` of the kernel artifact from `build/tb321fu-source-storage` in the UniXNU tree. From stage 6a
`check-tb321fu-payload.py` takes it with `--root-policies` and `source-storage.json` with `--storage-report`. It refuses
a bundle other than the report's, a header other than the committed one in `scripts/policies/26C5035r`, a key other than
the committed public key, a device tree without the `RootPolicies` record, a `vmm-present` other than 1, and a
`kern.maxvnodes` other than 132096.

From stage 6a the payload also carries `boot-shims.bin` of the trustcache artifact as `kernel.macho.gpuaddon`
(`--gpu-addon boot-shims.bin` to `unixnu build payload`), and its device tree the `GpuAddon` record. At stages 7i-first
to 7x the machine that builds the boot images adds the tablet's GMU firmware to it from `.cache/firmware`, at 7j-first
to 7x its SQE firmware too, at 7k-first to 7x its zap shader, at 7l-first to 7x the Metal bundle of the trustcache
artifact as `GPUBundles/NativeAdrenoMetal.bundle/` with an empty `GPUBundles/NativeAdrenoMetal.publish`, at 7q-first to
7x the touch controller's firmware, and with `tb321fu-wifi=4` to 8 the three files of the Wi-Fi chip, with UniXNU's
`scripts/addon-add-dir.py`; the CI addon carries no firmware, no bundle and no test script, and of the launchd jobs the
log stream and the awake job alone. At 7y-first to `routine` the same machine also adds the login jobs, and at 7y-first
to 7y-load the job of a kept store and its five test scripts, from `package`, and the stress program of the trustcache
artifact as `stress/stress`. At 7y-load it adds `package/tour/load.txt`, `package/load/sums.txt` and the artifact's
`load`, `built` and `built-arm64e` in `load/`. DarwinBoot hands the addon to the kernel. `check-tb321fu-payload.py`
takes the same file with `--gpu-addon`. The check refuses a payload whose addon is no NGPUADD2 file of the size its
header gives, or holds another set of files than these: `bootshim/apfs_boot_util` with mode 755, alone or with the log
stream job, `Library/LaunchDaemons/org.unixnu.tb321fu.logstream.plist` and `logstream/logstream.sh`, which stages
7g-first, 7g and 7m-first to 7x require; either of them with or without the awake job,
`Library/LaunchDaemons/org.unixnu.tb321fu.awake.plist`, which stages 7p-first to 7x require, each job file with mode 644
and the bytes of the file in `package`; at stages 7i-first and 7i, which require it, any of those with
`firmware/gmu_gen70900.bin` with mode 644 at the size and sha256 the check pins; at stages 7j-first and 7j, which
require both, any of those with that file and `firmware/gen70900_sqe.fw`, also mode 644 at its pinned size and sha256;
at stages 7k-first to 7p, which require all three, any of those with both files and `firmware/gen70900_zap.mbn`, also
mode 644 at its pinned size and sha256; and at stages 7q-first to 7x, which require all four, any of those with the
three files and `firmware/novatek_ts_boe_fw.bin`, the touch controller's firmware, also mode 644 at its pinned size and
sha256. With `tb321fu-wifi=4` to 8 it also requires the three files of the Wi-Fi chip (Kernel), and with
`tb321fu-remote=` the file `remote/keys` with mode 644 (USB console), which every other payload is refused with. Stages
7u-first to 7x also require `tour/tour.txt`, the test script, with mode 644 and the bytes of `package/tour/tour.txt`,
and every other stage refuses it. At those stages the check also compares the script's `full` and `small` marks with the
times in `package/LaunchAgents/org.unixnu.tb321fu.tour.js`. Stages 7l-first to 7x also require
`GPUBundles/NativeAdrenoMetal.bundle/`, with a `Contents/Info.plist` that names `NativeAdrenoMetalDevice` and a
`Contents/MacOS/NativeAdrenoMetal` whose one SHA-256 CodeDirectory the trust cache holds, and
`GPUBundles/NativeAdrenoMetal.publish`, empty, with mode 644. A stage refuses a pinned file it does not take, every
other stage from 6a refuses an addon with a `firmware/` entry, and every stage but 7l-first to 7x refuses one with a
`GPUBundles/` entry. Stages 7y-first to 7y-load require `stress/stress` with mode 755 and a CDHash the trust cache
holds, and every other stage refuses it. Stage 7y-load alone takes the files of `load/` and `tour/load.txt`, and
requires them: `load/load` with a CDHash the trust cache holds, `load/built` and `load/built-arm64e` with CDHashes it
does not hold, all three with mode 755. With `tb321fu-tools=1` alone 7y-restart takes, and then requires, two programs
of Apple's Command Line Tools for Xcode 27.3 below `tools/`, `gnumake` and `llvm-cxxfilt`, by mode, size and SHA-256,
with CDHashes the trust cache does not hold. They are neither in this repository nor in an artifact: whoever builds the
boot image takes them from `CLTools_Executables.pkg` of Apple's software update catalog, product 142-28105, 355046523
bytes, SHA-256 `79e98a9a124171de68b51f0bad7ae9fef2dd285a556d9ca54a6177db7bb9608e`. The check also refuses a device tree
without the `GpuAddon` record, and a trust cache with no SHA-256 entry for the tool's CDHash. The check computes the
CDHash from the tool's CodeDirectory: the first 20 bytes of the SHA-256 of the one SHA-256 CodeDirectory blob, and
refuses a tool with a SHA-384 CodeDirectory beside it. The check reads the trust cache as DarwinBoot's
`ValidTrustCaches` does: version 2 modules that start past the offset table on 4 byte bounds, hash types 1 to 4 and
ascending hashes in each module. From stage 6a it needs `--gpu-addon` and `--trust-cache`, and compares the carried
files with them.

The payload FAT is 56 MiB (`size_mib` in `board.toml`) and holds the 23 MiB `kernel.lzma`, the Data seed of about 20
MiB, the trust cache and, from stage 6a, the addon. The 136 MiB plain kernel does not fit the ABL budget.

The payload's device tree gives the kernel the boot core alone at every stage but 4-smp and 7o-first to 7x. `board.toml`
builds it from `dts/tb321fu-one-core.dts`, which takes `dts/tb321fu.dts` and turns `cpu1` to `cpu7` off. ArmCpu starts
the other cores only with `smp=1`, which those stages alone carry, and they build the device tree from
`dts/tb321fu.dts`, with all eight cores. `check-tb321fu-payload.py` refuses a device tree with other than one core, and
at those stages one with other than eight. Before it builds the boot shim, the package workflow checks that the payload
check takes one core and refuses eight at stage 7f, and takes eight and refuses one at stages 4-smp, 7o, 7p, 7q, 7r, 7t,
7u, 7v, 7w and 7x. The workflow also checks that the core rules of `check-tb321fu-adt.py` take the boot core alone and
all eight cores, and refuse cpu 0x100 alone, cpus 0x0 and 0x100, eight cores with PSCI over HVC where the live device
tree has SMC, and a boot core that waits.

XNU refuses to signal a core until that core has handled one IPI. With `armcpu-self-ipi=1` each core signals itself as
ArmCpu starts it, and with `armcpu-spi-ipi=1` ArmCpu sends IPIs as the software pended SPIs 1008 to 1015, one a core, in
place of SGI 0. Stages 7o-first to 7x carry both. The eight SPIs share their group and trigger words in the GIC
distributor, and two cores can start at once, so `patches/armcpu/0001-smp-shared-counts.patch` makes ArmCpu change those
words under one lock taken with interrupts masked. The patch also adds a read of each core's SPI as the distributor
holds it, counts ArmCpu's interrupts and IPIs atomically, and keeps the start step a core has reached when its helper
thread runs late. `0002-ipi-route-halves.patch` adds a read of each core's SPI route as its two 32-bit words. The
package run applies both, in order, to UniXNU's ArmCpu before the kernel build.

`scripts/check-tb321fu-adt.py --payload payload.img --live-dts live.dts` checks what the payload's device tree gives the
kernel against the tablet's live device tree: the DRAM is `RAM_High` of `MemoryMapLib` and the largest run of the live
`/memory` ranges with no live reserved region inside, the DarwinBoot window is `owned_memory_size` of `board.toml` and
fits in it, the table for the free memory outside the window is empty and has `owned_memory_outside_ranges` rows, no
writable UEFI region overlaps a live no-map region, `/chosen` carries `kernel-ctrr-to-be-enabled` as 0, the cores are
the boot core alone or all of the tablet's, and their cluster types, the boot core and the timebase are the tablet's, as
is the PSCI method when there is more than one core.

The kernel runs in a window of 8 GiB at stages 7v to 7x and `routine`, the `owned_memory_size` of `board.toml`. The
stages before run in 6 GiB: the machine that builds their boot images sets the value to `0x180000000` and leaves out
`owned_memory_outside_ranges` for those payloads. `check-tb321fu-payload.py` refuses any other window or table for a
stage: DarwinBoot takes both from the payload's device tree, so the same firmware and kernel serve both.

`owned_memory_outside_ranges = 16` in `board.toml` puts an empty table for free memory outside the window into the
payload's device tree. With that table `firmware/patches/darwinboot-window-high.patch` places the window at the top of
the first run of free memory that holds it, and no more than 8 GiB above the start of the run. DarwinBoot fills the
table from the last memory map of the UEFI, and UniXNU's `window-outside-memory-adoption.patch` gives the kernel the
runs that lie in `RAM_High` below the window. `RAM_High` has 13 GiB, all of it free, so the window starts at
`0x9ffe04000`, 5 GiB less 2 MiB lie below it and the 2 MiB left around it stay unused. The kernel then has 13 GiB less 2
MiB at stages 7v to 7x, 7y-first to 7y-load and `routine`. When the first and the last of these runs lie more than 8 GiB
apart, the kernel takes none of them; UniXNU's patch alone stops at 4 GiB. With the window at `0x9c0004000` and 4 GiB
below it macOS started with 12 GiB: 1048576 pages passed the test, no page was refused and no kernel allocation failed
(2026-12-30). No start with 13 GiB is recorded yet.

`tb321fu-memory-outside.patch` prints the window and each run of the table as `memory outside:` lines, `below` the
window, `above` it or `not used`. The kernel reads every page below the window once and stops a run at the first page
that refuses the read. With `tb321fu-memory-test=1` it then writes a value made from its address to every 8 bytes of
these pages and reads all of them back, about 0.9 s a GiB (2026-12-30). `memory test:` gives the pages, the wrong pages,
the first wrong one and the time. After one wrong page the kernel takes none of them and keeps its 8 GiB. Which pages
the kernel may use depends on the tablet's firmware, so one start with the test is enough for each firmware, and
`routine` does not take the argument. The test covers the pages below the window, not those of the window. The kernel
pings the watchdog every 256 MiB meanwhile. `scripts/ufs-cases/MemoryTest.cpp` runs the values of the test at every
build. `memory-outside=0` leaves this memory alone: the kernel has 8 GiB, with the window at the same place. XNU's cache
routines clean these pages by address, as they do in the window. UniXNU's patch alone flushes the whole data cache each
time a program first runs code from one.

UniXNU's GPU driver keeps a bit for each page of its own buffers, to find one that comes back as an import. Its bits
cover the window and the addresses below 4 GiB. `package/gpu/OwnedPage.h` gives the second part to the 8 GiB below the
window instead, and `scripts/ufs-cases/OwnedPage.cpp` checks that no two pages share a bit.

## Stages

Each bring-up boot has a stage. Stage 1 boots the UEFI alone; from stage 2 `check-tb321fu-payload.py --stage` checks the
payload against its stage. An xnu entry holds only `id`, `title`, `type`, `path`, `initrd`, `args` and `enabled`. No
menu choice adds arguments at boot. The entry's arguments are `-v` and `vc-text=1`, or `-noprogress` in their place at
7y-first to 7y-load and `routine`, the dead man arguments `uefi-watchdog=1` and `autoreset=` (1 to 2400 s, 0 at 7y-first
and `routine`) on every stage, `uefi-watchdog-hang=` (1 to the autoreset less 10 s) on stage 3 only, `usb-console=1` on
stages 4 to 7x, `smp=1` on stages 4-smp and 7o-first to 7x only, and the storage arguments of its stage, nothing else.
The check refuses `smp=1` beside `native-ufs-probe`, `native-ufs-root`, `native-source-storage`, `sheng-log` or
`sheng-data-persist` at every stage but 7o-first to 7x, where ShengUfs's reads, writes and cache syncs wait for the host
lock (Kernel). From stage 6a they also carry `sched_preemption_disable_debug_mode=0` and
`interrupt-masked-debug-mode=0`, which turn off the development kernel's scheduler checks whose default mode panics, and
`apfs-boot-shim=1` (Kernel). From stage 7c-first they also carry `aks=1` and `offline-key-events=1`, the key store
service (Kernel). Stages 7f-first to 7x also carry the display arguments, `offline-mobile-graphics-load=1
offline-legacy-register=1 offline-legacy-gop=1 offline-legacy-unit-scale=2 offline-legacy-pm=1 offline-legacy-validate=1
offline-legacy-transfer=1 offline-legacy-phase=4 offline-legacy-cpu-present=1 fb-half=2 vsync=60`, and `autoreset=480`,
or `autoreset=900` at stages 7m-first to 7x (Kernel). Stages 7c-first to 7x may also carry `initproc-trace=1` and
`crash-trace=1`, the initproc and crash traces (Kernel). Stages 7f-first to 7g may also carry `tb321fu-gpu=1`, `2` or
`3`, the first levels of the GPU's power ladder (Kernel). Stages 7i-first and 7i carry `tb321fu-gpu=4`, `5` or `6`, the
GMU's levels of the ladder (Kernel), and their GPU addon carries the GMU firmware (Payload). Stages 7j-first and 7j
carry `tb321fu-gpu=7` or `8`, the ladder's HFI, GX and command processor levels (Kernel), and their GPU addon carries
the GMU and SQE firmware (Payload). Stages 7k-first and 7k carry `tb321fu-gpu=9`, the ladder's zap level (Kernel), and
their GPU addon carries the GMU, SQE and zap firmware (Payload). Stages 7l-first to 7x carry `tb321fu-gpu=10`, the
ladder's Metal device level (Kernel), and `gpu-addon=1`, which every other stage refuses, and their GPU addon carries
the three firmware files and the Metal bundle (Payload). Stages 7m-first to 7x may also carry `fb-half-rows=0`, which
converts every half float row (Kernel), and no other stage takes it. Stages 7n-first and 7n may also carry
`fb-half-rate=0`, which copies each half float frame on WindowServer's thread (Kernel), and no other stage takes it.
Stages 7o-first and 7o carry `fb-half-rate=10`, at most 10 held copies a second, stages 7p-first to 7t
`fb-half-rate=20`, and stages 7u-first to 7x `fb-half-rate=60` (Kernel). Stages 7o-first to 7x carry `armcpu-spi-ipi=1`
and `armcpu-self-ipi=1`, which every other stage refuses: ArmCpu then signals each core through an SPI of its own, and
each core signals itself once as it starts (Payload). Stages 7p-first to 7x carry `tb321fu-gpu-level=8`, the GPU's
performance level 8 at 680 MHz (Kernel), which every other stage refuses, and their GPU addon must carry the awake job
(USB console). Stages 7q-first to 7x carry `tb321fu-touch=1`, the touch thread and its HID device (Kernel), which every
other stage refuses, and their GPU addon carries the touch controller's firmware beside the GPU's three files (Payload).
Stages 6a to 7x may also carry `exec-log=1`, and no other stage: the kernel then prints every program it starts and
every exit with its wait status and reason (UniXNU's `macos-exec-log.patch`). The check refuses any other value. Stages
7u-first to 7x also carry `fb-map=1`, `tb321fu-tour=1` and `tb321fu-cores`, 124 up to 7w-first and 380 at 7w to 7x, and
may carry `fb-half-checks=1` (Kernel); no other stage takes them. Stages 7y-first to 7y-load and `routine` take
`vsync=60` or `vsync=120`. With 120 the display tick and the published mode run at 120 Hz and WindowServer is offered
refresh rates from 24 to 120 Hz, or 120 Hz alone with `vsync-fixed=1`, and `routine` takes 120 only with it. The copier
still makes at most 60 copies a second. The other display stages take only `vsync=60`. Stages 7u and 7w-8bit alone carry
`text-fixup0=dyld_shared_cache_arm64e.03,5de1134,08060037,1f2003d5`, which turns one branch of QuartzCore in macOS 27.3
(26C5035r) into a `nop`, so WindowServer draws 8 bit frames in place of the half float ones it picks on a virtual
machine. At 7u WindowServer asked for a 10 bit texture the Metal device has no format for and did not start
(2026-12-27), so 7w-8bit alone also carries `tb321fu-xr10=0` (CI). WindowServer asked for the same texture there and did
not start either (2026-12-28). Stage 7x alone carries `tb321fu-measure=1`, with which the Metal device logs what its
threads spend (CI) and the log stream job samples WindowServer and System Settings (USB console). All seven start from a
fresh seed with `data-reset=1`. The kernel keeps 1024 bytes of arguments, and the check refuses a line of more than
1000. The numbers are decimals with no leading zero: XNU reads a leading 0 as octal. Stages 7g-first, 7g and 7m-first to
7x also carry `tb321fu-logstream=1`, which turns the log stream job on (USB console), and no other stage takes it; their
GPU addon must carry the job beside the boot shim (Payload).

Stages 7y-first to 7y-load and `routine` are for a system that stays on the tablet. Where this file names 7x as the last
stage of a rule, the rule holds for them too, 7y-load without `exec-log=1` and `initproc-trace=1`, which would fill the
log with its thousands of processes, and `routine` without the console, the log stream, the trace arguments and
`fb-half-checks`. 7y-restart and `routine` may carry `fb-turn=1` or `fb-turn=3` (Kernel), and no other stage takes it.
With one of them 7y-restart may carry `tb321fu-tour=5` in place of 3. 7y-restart alone may carry
`tb321fu-scroll-reads=1` or `2` (Kernel), only with
`tb321fu-tour=3` and beside neither `tb321fu-remote` nor `fb-half-keep=0`. 7y-restart may carry `tb321fu-measure=2`,
with which the Metal device logs its slow command buffers (CI) and the log stream job puts them in the log window (USB
console), and no other stage takes that value. 7y-restart may carry `tb321fu-logstream=0` in place of 1, which leaves
the log stream job off, and no other stage takes that value. It alone may carry `tb321fu-touch-frame=1`,
`tb321fu-tour-early=1` with `tb321fu-tour=3` and `fb-turn` (Kernel), `tb321fu-desk-end=1` and `tb321fu-tools=1` or `2`
(USB console), `tb321fu-wifi=1` to 7, and with 1 `tb321fu-wifi-hang=1` (Kernel). 7y-restart may carry `fb-flip=1`, and
7y-restart and `routine` may carry `fb-flip=2` (Kernel), 2 only with `-noprogress`, and beside it `tb321fu-buffers=3`.
7y-restart alone may carry with 2
`fb-flip-one=10`, `fb-flip-sign=1` and `fb-flip-compare=64`, none of these three beside `tb321fu-remote`, and
`tb321fu-buffers=2`. 7y-restart and
`routine` may carry `tb321fu-wifi=8`, with which macOS joins the known networks, and beside it `tb321fu-remote=1`,
7y-restart also 2, for a login by SSH (USB console), and 7y-restart with 8 also `tb321fu-xprotect=1` and
`tb321fu-log-at=` with a year, month, day, hour and minute (USB console). 7y-restart and `routine` may carry
`tb321fu-hosts=1`, which points the names of report senders at no address (USB console). 7y-restart may carry
`tb321fu-long=3600` or `4500` for a start of that many seconds (USB console), then with `autoreset=0`, without
`tb321fu-tour`, and with none of `tb321fu-desk-end`, `tb321fu-kick`, `tb321fu-dock`, `tb321fu-stress`, `tb321fu-tools`,
`tb321fu-xprotect` and `tb321fu-log-at`. 7y-load alone carries `tb321fu-load=1`, with which the kept store's job runs
the load program (USB console), and `autoreset=2400`, and it runs no log stream. All six may carry `tb321fu-take=1`,
`tb321fu-front=1` and `tb321fu-swap-core=2`, 3, 4 or 6 (Kernel), `fb-half-keep=0`, `fb-half-grid=0`,
`tb321fu-app-protect=0`, `memory-outside=0`, `materialize-library-apple=0`, `tb321fu-root-space=0`,
`tb321fu-volume-group=0`, `tb321fu-small-cores=0` and `tb321fu-l3=0` (Kernel), the first five also the last two with 1,
`tb321fu-kick=1`, `tb321fu-dock=1` and `tb321fu-stress=1` (USB console) and `tb321fu-repeat-tlbi=0`,
`tb321fu-memory-test=1` and `tb321fu-kernel-bypass=1` (Kernel), and all six carry `tb321fu-hold=1` and `cs-lazy=1`
(Kernel), their boot menu waits 5 s and names its reset `MicroOS`, and their firmware is built with
`DEAD_MAN_LAND_SYSTEM = "TRUE"`. Only 7y-first carries `data-reset=1`; the other four test stages start from the Data
store it leaves, which takes an image with the same Data seed. The device tree of every image, at every stage, has
`/defaults` `sleep-disabled` 1, so XNU refuses each sleep, which this port could not wake from; the payload check asks
for it at these six. Their GPU addon also holds the two login jobs, and at 7y-first to 7y-load the job of a kept store,
its stress program and `tour/kept.txt`, `tour/restart.txt`, `tour/shutdown.txt`, `tour/wide.txt` and `tour/safari.txt`
in place of `tour/tour.txt`, at 7y-load also `tour/load.txt` and the load program with its table (Payload).
`patches/unixnu/payload-system-title.patch` gives UniXNU's payload builder the menu's title and time from
`[payload.system]` of `board.toml`, for a line that holds one of its `arguments`.

| Stage | Boot | Storage arguments |
|---|---|---|
| `1` | the UEFI menu and the dead man, no payload | none |
| `2` | the payload from RAM | none |
| `3` | kernel entry | none |
| `4` | USB console | none |
| `4-smp` | USB console, all eight cores (`smp=1`) | none |
| `4b` | slot a, from RAM | none |
| `5a-hc` | read of the UFS host, its clocks and its power | `native-ufs-probe=2` |
| `5a-smmu` | read of the SMMU and the plan of the UFS route | `native-ufs-probe=7` |
| `5a` | probe of the userdata bounds | `native-ufs-probe=10` |
| `5c` | probe of the storage windows, after the root image write | `native-ufs-probe=11` |
| `6a` | root on userdata, no writes | `native-ufs-root=1 native-source-storage=1` |
| `6b` | the log | those of `6a` and `sheng-log=1` |
| `6c-first` | the Data store, first boot | those of `6b` and `sheng-data-persist=2 data-reset=1` |
| `6c` | the Data store | those of `6b` and `sheng-data-persist=2` |
| `7c-first` | the key store service, first boot | those of `6c-first` and `aks=1 offline-key-events=1` |
| `7c` | the key store service | those of `6c` and `aks=1 offline-key-events=1` |
| `7f-first` | the display, first boot | those of `7c-first` and the display arguments |
| `7f` | the display | those of `7c` and the display arguments |
| `7g-first` | the display and its log stream, first boot | those of `7f-first` and `tb321fu-logstream=1` |
| `7g` | the display and its log stream | those of `7f` and `tb321fu-logstream=1` |
| `7i-first` | the GMU, first boot | those of `7f-first` and `tb321fu-gpu=4`, `5` or `6` |
| `7i` | the GMU | those of `7f` and `tb321fu-gpu=4`, `5` or `6` |
| `7j-first` | the GPU's command processor, first boot | those of `7f-first` and `tb321fu-gpu=7` or `8` |
| `7j` | the GPU's command processor | those of `7f` and `tb321fu-gpu=7` or `8` |
| `7k-first` | the GPU's zap shader, first boot | those of `7f-first` and `tb321fu-gpu=9` |
| `7k` | the GPU's zap shader | those of `7f` and `tb321fu-gpu=9` |
| `7l-first` | the Metal device, first boot | those of `7f-first` and `tb321fu-gpu=10 gpu-addon=1` |
| `7l` | the Metal device | those of `7f` and `tb321fu-gpu=10 gpu-addon=1` |
| `7m-first` | the Metal device, its log stream and the half float row compare, first boot | those of `7l-first` and `tb321fu-logstream=1`, with `autoreset=900` |
| `7m` | the Metal device, its log stream and the half float row compare | those of `7l` and `tb321fu-logstream=1`, with `autoreset=900` |
| `7n-first` | the Metal device, its log stream and the held half float copies, first boot | those of `7m-first` |
| `7n` | the Metal device, its log stream and the held half float copies | those of `7m` |
| `7o-first` | the Metal device, its log stream and the held half float copies on all eight cores, first boot | those of `7n-first` and `smp=1 armcpu-spi-ipi=1 armcpu-self-ipi=1 fb-half-rate=10` |
| `7o` | the Metal device, its log stream and the held half float copies on all eight cores | those of `7n` and `smp=1 armcpu-spi-ipi=1 armcpu-self-ipi=1 fb-half-rate=10` |
| `7p-first` | the Metal device, its log stream and the held half float copies on all eight cores, with the GPU at 680 MHz, first boot | those of `7o-first`, with `fb-half-rate=20` and `tb321fu-gpu-level=8` |
| `7p` | the Metal device, its log stream and the held half float copies on all eight cores, with the GPU at 680 MHz | those of `7o`, with `fb-half-rate=20` and `tb321fu-gpu-level=8` |
| `7q-first` | touch, with the Metal device, its log stream and the held half float copies on all eight cores and the GPU at 680 MHz, first boot | those of `7p-first` and `tb321fu-touch=1` |
| `7q` | touch, with the Metal device, its log stream and the held half float copies on all eight cores and the GPU at 680 MHz | those of `7p` and `tb321fu-touch=1` |
| `7r-first` | touch through both GPI streams translated, with the Metal device, its log stream and the held half float copies on all eight cores and the GPU at 680 MHz, first boot | those of `7q-first` |
| `7r` | touch through both GPI streams translated, with the Metal device, its log stream and the held half float copies on all eight cores and the GPU at 680 MHz | those of `7q` |
| `7t-first` | automatic login to the desktop, touch, the Metal device, its log stream and the held half float copies on all eight cores and the GPU at 680 MHz, first boot | those of `7r-first` |
| `7t` | automatic login to the desktop, touch, the Metal device, its log stream and the held half float copies on all eight cores and the GPU at 680 MHz | those of `7r` |
| `7u-first` | the desktop of `7t-first` with a write combined framebuffer mapping, up to 60 copies a second, preferred cores and the test script | those of `7t-first`, with `fb-half-rate=60 fb-map=1 tb321fu-cores=124 tb321fu-tour=1` |
| `7u` | the same with 8 bit frames | those of `7u-first` and `text-fixup0` |
| `7v` | the same as `7u-first` in a window of 8 GiB | those of `7u-first` |
| `7w-first` | the same as `7v`, with the clocks and limits read | those of `7u-first` |
| `7w` | the same, with cores 0, 1 and 7 kept from work they were not woken for | those of `7u-first`, with `tb321fu-cores=380` |
| `7w-8bit` | the same as `7w` with 8 bit frames | those of `7w`, `text-fixup0` and `tb321fu-xr10=0` |
| `7x` | the same as `7w`, with the cost of WindowServer's frames measured | those of `7w` and `tb321fu-measure=1` |
| `7y-first` | the kept Data store, first boot, to a hang | those of `7w`, with `tb321fu-hold=1 cs-lazy=1 autoreset=0 uefi-watchdog-hang=2460 tb321fu-tour=2` |
| `7y-heat` | the kept Data store, to the restart of the heat limit | those of `7y-first` without `data-reset` and the hang, with `autoreset=1200` and `tb321fu-heat-test=600` or `200` |
| `7y-restart` | the kept Data store, to a restart from the desktop | those of `7y-heat` without the heat test, with `tb321fu-tour=3` |
| `7y-off` | the kept Data store, to a shutdown from the desktop | those of `7y-restart`, with `tb321fu-tour=4` |
| `7y-load` | the kept Data store, 18 minutes of load as of a compiler, to a restart from the desktop | those of `7y-restart` without the log stream, with `autoreset=2400`, `tb321fu-tour=6` and `tb321fu-load=1` |
| `routine` | the installed system | those of `7y-restart` with `autoreset=0`, without the test script, the log stream, `usb-console` and the text on the panel |

At stage 3 the kernel runs on the boot core through IOKit, the BSD start and APFS to `Waiting on` the root IOMedia
(2026-12-07). It takes the watchdog over 492 ms after its first ping and pings it every 10 s. With `autoreset=120` the
pings stop 120 s after the takeover, and the bite lands in fastboot 163 s after `fastboot boot`. With
`uefi-watchdog-hang=60` they stop 60 s after the takeover, and the bite lands in fastboot 104 s after `fastboot boot`.

At stage 4 the kernel console reaches the host over the USB cable from the kernel's first line, 186 lines up to the
deadline line (2026-12-08). With `autoreset=180` the pings stop 180 s after the takeover, and the bite lands in fastboot
222 s after `fastboot boot`. At stage 4-smp all eight cores run from the first `tb321fu cpus:` line at 10 s to the
deadline, and the bite lands in fastboot 223 s after `fastboot boot`. At stage 4b the ABL applies its stock `dtbo_a`
overlay to the image's device tree, the kernel reaches the same deadline with slot a active, and the bite lands in
fastboot 224 s after `fastboot boot`.

## USB console

On a Linux host the console is a `/dev/ttyACM` port. `scripts/read-tb321fu-console.py --out <dir>` waits for `1209:0001`
with serial `TB321FUXNU1`, opens it read only, checks that the opened node is that port, sets raw mode and writes three
files: `console.log`, each line with the host time and the seconds since the first byte, `console.raw`, the bytes as
sent, and `capture.log`, when the port came and went. It never writes to the port, and it sets the line settings
`cdc_acm` starts with (9600 baud, 8 bits, `HUPCL`, `CLOCAL`), so its open sends no line coding while nothing else has
changed them. The host's `cdc_acm` driver sends the line coding once when the port appears, raises DTR and RTS when it
is opened and drops them when it is closed; the console answers these requests and acts on DTR alone. It ends after
`--seconds` (900) or 60 s after the port went away: rc 0 with bytes, 2 when the port never came, 4 when it came and
never opened, 3 when it opened and sent nothing.

The console cuts a kernel line after 255 bytes. Lines from user space, such as launchd's, arrive whole.

The port needs read access for the user, and ModemManager kept off it:

```
SUBSYSTEM=="tty", ATTRS{idVendor}=="1209", ATTRS{idProduct}=="0001", ATTRS{serial}=="TB321FUXNU1", OWNER="<user>", MODE="0600", ENV{ID_MM_DEVICE_IGNORE}="1"
```

WindowServer writes its log through the system log, not to the console. The payload's GPU addon carries a launchd job,
`package/LaunchDaemons/org.unixnu.tb321fu.logstream.plist`, which the kernel writes to `/Library/LaunchDaemons` on Data.
The job runs `package/logstream/logstream.sh`, which ends at once unless the kernel arguments hold
`tb321fu-logstream=1`, and otherwise runs `log stream` for WindowServer, loginwindow, SecurityAgent, Dock, Finder,
WindowManager, ControlCenter, Setup Assistant, `mbuseragent`, Language Chooser, UserNotificationCenter and usermanagerd,
written to `/dev/console`. launchd starts it once loginwindow has launched, and again 10 s after it ends with an error.
The job's lines follow on the USB console. The kernel never removes an addon file from Data, so the job stays on the
Data store after a boot that carried it, and a boot without the argument leaves it off. The stream costs time on the
CPUs: `diagnosticd` and `log` together used 45 s of it by 430 s of uptime in one start of 2026-12-30 and 48 s in
another, more than any other program. The frame figures of a stage with the stream include that load. How much a boot
without it gains is not measured.

The job leaves out messages that contain `GestureEventCollector` or `Invalid event type`. 60 s after the stream starts
the job also prints a report, once a boot. A restart of the job before the report ends starts the report again. First
come `tb321fu login log:` lines with the result of `log show` from 2 s before loginwindow started, then the lines of
each process with their count: up to 120 each of loginwindow and opendirectoryd, up to 40 each of SecurityAgent, authd,
securityd and keybagd. Lines of loginwindow and SecurityAgent later than 5 s into the stream are left out. A
`tb321fu scale:` line gives the display scale job's result, or `no result` about 240 s after the stream started.
`tb321fu modes:` lines give the number of display modes macOS lists and up to 64 of them, each with its points and
pixels. `tb321fu displays:` lines give the display settings macOS saved, the first 12000 characters of each
`com.apple.windowserver*` file as XML: those in `/Library/Preferences`, and a copy of the user's, `ByHost` included,
that the scale job makes. At most 8 files of each are printed, and every cut has a line of its own. A `tb321fu tour:`
line gives the result of the test script's job, `off` without `tb321fu-tour=`, or `no result` at 870 s of uptime, at 600
s with 3 to 6. With `tb321fu-measure=1` the report also samples WindowServer and System Settings with `/usr/bin/sample`,
for 7 s from 721 s of uptime on, the clock of the test script, in the script's third scroll. `tb321fu sample:` lines
give, for each of the two, the call tree of WindowServer's swap thread or of the main thread, with the depth and the
samples of each call seen in 7 of 700 or more, up to 300 or 150 lines, then for each thread the samples it waited, was
in a call to a driver, or worked. When the swap thread is not in the sample, a line says so and the tree is the busiest
thread's. A sampler that still runs at 800 s is stopped. With `tb321fu-measure=2` the report reads the `nmv2-slow` lines
from the boot up to then with `log show`, 90 s at most, and writes their number and the 20 longest, 470 characters each,
to `kern.tb321fu_note`, which root alone may write. The kernel prints each as a `tb321fu note:` line and keeps 180 of
them, 21 for the report with `tb321fu-measure=2`, four for the voltages of the CPU clocks, one of the kernel's store
bypass, five of refused launches, up to 18 of processes that ended (Kernel), eight of the awake job and up to two more
with `tb321fu-remote=`, up to 40 of the waits at 62 and 100 s (Kernel) and up to 86 of the kept store's job (below), 81
in a boot that ends at 780 s and fewer with `tb321fu-load=1`, up to 12 more when launchd started that job again, one
more with the full screen window, 24 more with `tb321fu-desk-end=1`, 21 more with `tb321fu-dock=1`, 2 more with
`tb321fu-tour-early=1`, up to 22 more with `tb321fu-wifi=8`, 5 more with `tb321fu-xprotect=1`, 5 more with
`tb321fu-tools=1`, up to 8 more with 2, up to 29 more with `tb321fu-tour=5` and up to 68 more with `tb321fu-load=1`, and
with `tb321fu-long=` 24 of the job in place of the 86, or up to 121 with `tb321fu-wifi=8`, which the log window's slots
repeat as `[note]` rows. Past 180 the last ones are lost. The job reads four files of the user's, the scale result, the
mode list, that copy and the test result, up to 512, 8192, 65536 and 1024 bytes: each must be a plain file of uid 501
that starts with this boot's session id. The report prints printable ASCII only.

The display scale job, `package/LaunchAgents/org.unixnu.tb321fu.scale.plist`, is in the store's Data seed. WindowServer
starts at 800x1280 points and changes to its default, 1600x2560 points, about 70 s into the boot (2026-12-27). At login
the job's script saves 800x1280 points at 1600x2560 pixels, or with `fb-turn` 1280x800 at 2560x1600, as the user's
display setting, also when the display is already in that mode. The script then reads the mode every 5 s until it has
held for 60 s, and stops after 180 s. The script sets the mode a second time when the mode changed, or after 60 s when
the first try failed. Each read and each try runs in a process of its own. After a login where the mode held, the script
writes that size to `~/Library/Preferences/org.unixnu.tb321fu.scaled` and at each later login on the same Data only
reads the mode, so a size picked in Settings stays until a start with the display turned the other way. The script
writes one line to `~/Library/Logs/tb321fu-scale.log`, with the boot's session id, the first and the last mode and the
result of each try. Before that the script copies the user's saved display settings to `tb321fu-displays.log` beside it
and writes every display mode macOS lists to `tb321fu-modes.log`. The package run runs the same script on the runner's
display: the script lists the modes, begins a display change and cancels it, writes the mode list, copies the display
settings and writes a result file. A missing or failed call stops the run.

The test script's job, `package/LaunchAgents/org.unixnu.tb321fu.tour.plist`, is in the store's Data seed too. Its script
first reads the kernel arguments and without `tb321fu-tour=` writes `off` and ends. With 1 it draws the movement the
kernel's script measures (Kernel): twice a window over the whole screen with diagonal stripes that slide 600 pixels a
second, so every row changes in every frame, and six times a clear window with a striped band 200 pixels high that moves
up and down by 40: before the first of three swipes that send macOS's notices away, after each, and twice later. Each
window opens 3 s before its mark and closes 1 s after. After the last mark the job sets the display to 1600x2560 points
for 15 s and back, for the session only. Last it sets 1598x998 for 10 s and back, a size smaller than the panel, which
the driver shows in the middle of it (Kernel). While it stands, a second process of the job lays an almost clear window
over the whole display and writes down where it was clicked, from the top left in points: the kernel's script taps the
panel at pixel 400, 1000, which is 399, 219 in that frame. The window takes events of every type and hands them to
AppKit. With `tb321fu-tour=2` the job takes this last step alone, at 695 s of uptime. With 2 to 6 the job first looks at
the display's size at 385 s and sets 800x1280 points, or 1280x800 with `fb-turn`, for the session when another one is
saved, since the scripts' taps and marks are for that size. Before that check it sets `kern.tb321fu_tour_size` to 0, and
to 1 once the display has that size. While the value is 0 the kernel takes no touch of the script but the last tap in
the top left corner. With `tb321fu-tour-early=1` beside 3 and `fb-turn` the job sets it at login too, when the display
has that size by 100 s, opens System Settings, writes the place of its window to `kern.tb321fu_tour_window` as soon as
two reads 0.4 s apart agree, and opens the Desktop & Dock page. A touch before that is skipped. In the first start with
it (2027-01-03) the size was set at 59 s and the place at 60.8 s. With the same argument the kept store's job notes as
soon as it runs, from 45 s on, and once more after the early marks, at about 100 s, the 15 programs with the most CPU
time so far, each with its seconds, those in user space and the highest priority of its threads, without the kernel's
own. At 4 or lower the whole program runs in the background. With 3 and `fb-turn` it opens the Desktop & Dock page at
418.2 s, or up to 7 s later once System Settings runs, so that each start scrolls the same page. The picture `settings`
shows whether it opened. With 3 it looks for the open Apple menu from 406 to 407 s: a window above the menu bar's level,
narrower than half the display, over the place of the script's second tap. The kernel sends that tap only when there is
one. At 409 s the job writes `tapped`, or opens System Settings itself when there was no menu (`not open`) or it is
still there (`still open`). The mark `open-a` then measures another way to open it, and with `tb321fu-tour-early=1` a
System Settings that runs since the login. In two starts of a first login (2026-12-30 and 2026-12-31) no menu bar was
there at 400 s, and Calendar opened from its widget under that place. With 3 it then reads the place of the System
Settings window from macOS's window list, at 419 s and once more at 457.5 s, and writes it to
`kern.tb321fu_tour_window`, so the script's touches in that window find it wherever it opened. Both reads end before the
next scroll of `wide.txt`, since they can delay WindowServer's frames. Without a place by then the later touches in the
window are skipped. Before each read it writes a window of one point, so a touch after a failed read is skipped. The
saved size stays and comes back at the next login. Before each step the job reads `kern.tb321fu_heat` and skips the step
at 90 degrees or more or with no value. The job reads it once a second while a window is open too, and closes the window
at 100 degrees. The result, one word or error for each step and for the last one also `tap 399 219`, `tap none in
1598x998` with whether this window or another lay on top at that place when it opened and at the end, and the count of
each event type it got, or the error, goes to `~/Library/Logs/tb321fu-tour.log` with the boot's session id. The package
run opens both windows for a second on its runner, finds its own window in the window list and a small one of its own at
the level of a menu, reads a click of its own at 399, 219, looks up that System Settings takes the address of the page,
and runs the job there as at login, where it has to write `off` within 2 s.

One more job is for a kept Data store. `package/kept/kept.sh` runs with `tb321fu-tour=2` to `6` or with `tb321fu-long=`.
It adds a line with the
boot's number and session id to `/Users/Shared/tb321fu-kept` and prints all of them, the swap files, the local snapshots
and what macOS holds about the port's jobs as background items as `tb321fu kept:` lines. At 110 s of uptime it looks in
`/Library/Logs/DiagnosticReports` for macOS's reports of a shutdown that stalled (`shutdown_stall*`) and of a hang
(`.spin`) whose name was not there at the last start. The job notes their number, sizes and names up to the date, since
the rest is the computer's name. For the newest it notes the number of programs and threads, the waits that occur most,
each with the program and what it waits for, and the last two functions of the first thread of the thirteen processes of
the `waits,` notes, in a second note when they are long, each note cut at 470 characters. A report without the text of
the programs is first read again with `spindump -i`, for 62 s at most. When that gives none either, the notes tell the
report's shape: the tag or key of its lines in order, up to 40, and how often each occurs. A line with neither reads
`text`, or `long` over 40 characters. A report that names no program is taken again at the next start if it is still the
newest. Older ones are not read. With `tb321fu-kick=1` it starts `guidedbrowsingd` through launchd every 2 s from 45 to
165 s of uptime and ends that process each time, which repeats the start of a program of the App volume while the
desktop comes up. At the end it starts the program once more and leaves it running. The `kick:` notes give the first
start, the number of starts and tries, launchd's last two answers and the process ids. With `tb321fu-dock=1` it asks for
Safari at 220 s of uptime as the logged in user, removes the Dock's icon file, ends the Dock once, which launchd starts
again, and asks once more, 17 s at most each time. The `dock restart:` note gives the Dock's old and new process id and
both answers: where LaunchServices has Safari, as `default`, `cryptex` or `elsewhere`, whether the `Info.plist` at the
default path can be read, and the kind macOS gives that path. Without a first answer the Dock is left alone. The icon
file, `com.apple.dock.iconcache` in the user's cache folder, holds the picture of each tile. By its code the Dock of
26C5035r draws a picture it finds there without looking at the tile's path or bookmark, and it stores its question mark
there too when it draws a tile whose bookmark does not resolve at that moment, so one such moment can leave the question
mark for good. The `dock icons:` note gives the file's size and date before, with `removed` when it is gone, and those
of the file there after the restart, or `none`. The Dock is stopped before the removal and killed after it, so it cannot
write the file once more. For 30 s from just before the Dock's end `log stream` also reads the Dock's messages down to
debug level, and those of other programs that name Safari, with no log setting changed. The `dock log:` notes give their
numbers and up to twelve kinds of the Dock's, without those of the library that resolves bookmarks and with those on
tiles, icons and addresses first, and six of the others: seconds, number, program, fixed text, and the error's domain
and code. macOS hides most names in them, so a kind does not tell which tile it is about. The way each bookmark is
resolved is therefore told apart by its messages: a `dock log: bookmarks` note gives the number of resolutions and of
the different ways, that is sets of kinds of messages of the same thread and library in the 5 s after
`STARTING RESOLUTION`. For the most common way and the three rarest a note gives how often it came, its number of kinds
and its last three, and for a rarer one two more the kinds that it alone has and those it lacks, three of each. A rare
way can be the tile that differs, but also a resolution cut short or other work of the library on the same thread. One
that only lacks kinds may be cut short. With `fb-turn` and `tb321fu-tour=3` the job opens the test script's full screen
window with the moving stripes as the logged in user, 3 s before the mark `full-a`, so every row of the display changes
in each of its frames. The note `full screen window:` gives the return code and the result, `full-a ok`, `late`, the
heat that skipped or cut it, or the error, and the console prints it too. Without `ok` the mark's numbers are those of a
still desktop. With `tb321fu-desk-end=1` or `tb321fu-tools=` no window opens. With `tb321fu-tour=5` the job writes a
page of its own to `/Users/Shared/tb321fu-page.html` and opens it in Safari at 410 s with `open` as the logged in user,
not through the Dock. The page asks for no network and has three fields: a white square that moves on blue by CSS, a 2D
canvas, green with a white square that moves, and a WebGL canvas, green when it works, red when Safari gives no WebGL or
takes it away, and black when the script did not run or nothing was drawn. The first `safari:` note, at 440 s, gives the
result of `open`, whether Safari runs and is in front, and the number and size of its windows. `safari processes:` lists
Safari and all processes of WebKit with process id, state and first second, read once a second from 408 s on, with the
last second of each that ended. A process that starts and ends between two reads does not show. `safari metal:` gives
the opens of the GPU driver since about 408 s from the kernel's own report, which the job reads every few seconds: how
many the kernel counted for all programs and how many of them were read, then those of Safari and WebKit with the answer
of the MAC policies (`macf 0` for allowed), and the submits and allocations of each process the kernel has a row for.
With fewer read than counted a missing open proves nothing. From macOS's log the `safari sandbox` notes count the
messages about the sandbox's refusals by program, action and target, those of `/Library/GPUBundles` first. No such
message does not prove that nothing was refused, since a sandbox rule can refuse without one. `safari messages` counts
the messages of each process, `safari driver` gives those of the Metal bundle, and `safari kinds` up to twelve kinds,
errors on the GPU and ended processes first, as fixed text with the error's domain and code and no address. The reading
ends 84 s after 440 s at the latest. When Safari or WebKit wrote a crash report since, the `crash:` notes below come
once more. The page is then deleted. With `tb321fu-stress=1` it runs `package/stress/stress.c` for 60 s from 240 s of
uptime on, which looks for memory errors in pages of its own, with threads kept on each core (Kernel). For 14 s one
thread writes to one page, 4 KiB on this kernel, while another makes the page read only and reads it again and again: a
word that still changes is a late write. Each round starts once the writer has written again. For the next 14 s the
second thread takes a copy on write of the page instead, and a change in the copy is a late write. In both tests each
core writes against each other core for one second, and a write the writer itself no longer finds is a lost one. In the
last 32 s a second program, on all cores, raises counters under `os_unfair_lock` and in `dispatch_sync`, and gives
serial queues blocks that check their number and their order. One block in four has a QoS class of its own, so
libdispatch changes the QoS of the thread that runs it, and the program crashes when XNU refuses that. The threads that
queue the blocks change their own QoS too, and all of them compare their thread's port name with the one XNU gives. In a
fourth part all cores use `dispatch_sync`, and once in 16 rounds `dispatch_async`, on three serial queues, two of which
target the third, so only one block may run at a time. After a crash, a hang or a stop while busy the second program
starts again with another part. A hang means that it gave no result for 5 s and used under 5 ms of processor time in
them. A program that works on without a result is stopped after 20 s, or 5 to 10 s after the end, and counted as stopped
while busy. Up to 320 more processes run beside the tests the whole time, each for about 2 s. They check their own
memory, so new address spaces start all the time. The `stress:` notes hold counts alone: the rounds of each core from
core 0 on, the errors, and for up to twelve pairs of cores the writer, the other core and the number, then the processes
and how the second program ended. A process ended by signal 9 can also be macOS short of memory. The last note tells the
page size and the bytes tested at once, how often XNU refused a QoS and a name differed, whether the second TLBI was on,
and how many threads were not on their core, and with more than 0 of these the core numbers do not hold. A line `rc 142`
means the program was stopped after 75 s, and `rc 2` follows a line with what failed. At 125 s it also reads the
messages of the Dock and of the widget service `chronod` from macOS's log, for 64 s at most. The first `dock errors:`
note gives the result codes of `log show` and of the reader, and for the first 120 s after the boot the number of the
Dock's messages and how many of them are errors. With a code other than 0 the numbers may be too low. Up to ten kinds of
errors follow, those about Safari first: the second of the first one and their number, the library, the fixed text of
the message, up to 90 characters, and the error's domain and code. Nothing else of what the message fills in is noted.
The first `widgets:` note counts the messages of `chronod` up to 75 s, gives the seconds of the first and the last, and
counts those of the subsystems `com.apple.chrono` and `com.apple.WidgetKit` by category. The `failed` and `kinds` notes
go to 120 s and give the seconds of the first and the last message of a kind, their number and the first one's text: up
to three kinds of failures, then up to twelve kinds that speak of extensions, descriptors, a stale list, reloads,
requests or answers, in order of time. A request for descriptors with no answer to it points to a lost answer when the
first `kinds` note shows all kinds (`4 of 4`) and `log show` ended with 0. No request at all proves nothing alone, since
debug messages are not read. The `last` note holds the last three messages up to 75 s. Texts are cut at 66 or 84
characters, and paths of users up to the first space, quoted text other than an identifier of Apple's, mail addresses,
long numbers and the names of the account and the computer are replaced by `~` or `#`. At 180 s of uptime it notes the
memory sizes XNU gives programs, the most they may lock, the swap in use and the memory size `system_profiler` shows,
within 17 s. It also notes in `kern.tb321fu_note` the space used and free on Data, the files of
`/private/var/db/keybags`, the process id and age of `usermanagerd`, the uptime at which loginwindow, the Dock and the
Finder started, and the number of reports (`.ips`) of this boot for each program, by name alone. Report folders it
cannot read count as errors. The `crash:` notes hold the newest crash report of up to four programs, reports of earlier
boots included: the date, the program, the signal, the exception and the first six functions of the thread that crashed,
each with its library, or the offset in the library when the report has no name for it. Library names are cut at 16
characters and function names at 26. For a crash inside libdispatch one more note gives the number of functions on that
thread and names libdispatch's own below the first six, up to 44 characters each, with their places counted from 0, or
`none`, and two more hold the reason libdispatch gives, up to 140 characters, and the registers x0 to x28 of the thread,
or one when the report has no registers. For any other crash with text in the report or SIGTRAP one note gives the text
the libraries left there, up to 180 characters with paths of users, up to the first space, quote or semicolon, and mail
addresses replaced, and after SIGTRAP the registers x0 to x8. Nothing else of a report is noted. A report without an
exception is skipped, and one that cannot be read has only its date and the program. With no crash to tell, one note
gives the number of programs with reports. The reader is stopped after 12 s at the latest. When it fails, its result
code comes first. The `dock:` note tells about Safari's tile in the first user's saved Dock, within 22 s: the file type
and the path it holds and whether that path is there, whether macOS's default path is, where LaunchServices has Safari
for root, where a new bookmark of the default path leads, and the path the tile's bookmark holds and where it leads.
When the script behind the note crashes, the note keeps what it had read, and the notes after it follow. `default`
stands for the default path, `cryptex:` for `/System/Volumes/Preboot/Cryptexes/App`, and a path that is neither the
system's nor Safari's own reads `elsewhere`. The job then compares the folders in `Library/Containers`, `Library/Group
Containers` and `Library/Daemon Containers` of each user and of root with the list of the last start and notes how many
are gone, have another inode or are new, with the names of the first two kinds, the errors and the folders read. The
list is `/private/var/db/tb321fu-containers`, mode 600; a start whose folders gave an error or no entry leaves it as it
is. Then it counts `usermanagerd`'s messages in the log of this boot about its persona file: how often it read the file,
how often it could not, and how often it found no personas for a user and began to make new ones. The number of all its
messages and the result of `log show` follow. With 0 for the first two and a result of 0 the log holds neither message,
which does not show whether the file was read. Last at this time it notes how many of `containermanagerd`'s messages are
about a deleted container, with the first two. With `tb321fu-heat-test=` it asks for neither. It also notes what kind of
name macOS gives a router with a DHCP request: a model name, one that holds the name of an account, or another. The name
itself is not noted. Reading the folders ends after 32 s at the latest and the log queries after 42 and 110 s. At 430 s
of uptime, before the scrolls of `wide.txt`, it notes the space on Data again, the pages stored in and occupied by the
compressor, the pages swapped in and out, the files of `/private/var/vm` with their size, and the ten programs that used
the most CPU time since they started, added up by the first 16 characters of the name. From 120 to 1380 s it reads every
minute how many vnodes there
are, how many of them are on the free list and how often one was cleared of its file since the start, deleted files
included, with five readings to a note. Without `fb-turn`, `tb321fu-heat-test=` and `tb321fu-load=1` it looks at 454 s,
after the marks of `restart.txt`, for files over 64 MiB on Data that were written in this boot, at background priority
and for 22 s at most. It notes their number, the result of `find`, which is not 0 when the search was stopped or could
not read everything, and the space they take for each folder, down to the fourth level, with all users,
`/private/var/folders` and `/private/tmp` as one folder each. At 180 s it asks macOS for a check for updates with
`softwareupdate --background`. At 290 s it asks for the state of the automatic check with `softwareupdate --schedule`.
One note has the return code of the first, whether macOS calls the check on or off, and how many other files hold update
settings. From the log of the update programs and of the installer up to that time the job then counts the messages that
a download or an install began, the checks that began, those refused as turned off and those refused for another or a
hidden reason, and the old settings macOS removed, beside the number of all messages. One download can give several
messages. The lists of settings and updates that a check reads from Apple do not count as downloads, nor does `Starting
background download now`, which macOS writes in every background run. The note before it has the number of new files
over 1 MiB in macOS's folders for updates, documentation and settings left out, and how many folders could not be read.
One more note has the fixed text of the first three kinds that were counted. The first six kinds of all messages on
checks and installs follow with their fixed text. With the five settings off macOS refuses background downloads of
assets that a program asks for. No check of the settings was found in the schedule by which `mobileassetd` fetches the
models for Siri and Apple Intelligence, so the awake job turns those two off as well. One note has how many downloads
its download service and it itself began, how many of the service's got bytes and how many are done, how many lists of
assets it fetched, whether it takes background updates as allowed, how many downloads macOS refused because of the five
settings, the number of kinds of asset, and the number and size of the files made in this boot in
`/System/Library/AssetsV2` and in the two folders for moving wallpapers. The return code of `find` in it is 1 when one
of the folders is missing. A second note counts the downloads of moving wallpapers, XProtect's malware lists and Apple's
experiments (`triald`), begun, done and refused, and says whether macOS took Siri as on and Apple Intelligence as
wanting models. Up to two more name 14 kinds of asset, each with how many downloads began, how many of them fetched only
the list of the kind, how many got bytes, how many are done, and the size of its files made in this boot. With
`tb321fu-load=1` it does none of this, and with `tb321fu-wifi=8` it counts all of these once more at 522 s, after the
scrolls of `wide.txt` and before its last window drag and the restart. With `tb321fu-wifi=8` it also runs `nettop`,
which reads the traffic of each connection every 5 to 6 s, and notes at 75, 311 and 522 s the bytes in and out of `en0`
and of the 8 programs with the most. At 311 and 522 s one more note gives the sum and up to 8 programs for the internet.
Another gives the sum and up to three programs each for the home network, for multicast and for connections that name no
other end, such as a UDP socket that sends to many. A private or link local address and one with the first 64 bits of
the tablet's own count as the home network. In these notes a connection that macOS moves to `kernel_task` still counts
for the program that had it before, unless it was never read before the move. `nettop` gives no connection for most of
what it counts for `kernel_task`. That rest is told first in the second note, as `ended or in no row`, and can include
bytes that a place has too. A third note takes the three places from the routes of `en0`, with no program: bytes out of
every connection, also one that has ended, and bytes in by TCP alone, since the kernel does not count UDP there. Every
route by a router, as the default route, counts as the internet, and one without a router as the home network. A route
that macOS makes anew, as after a lost join, counts from zero. No note has an address, host or port. The readings with
the addresses are in two files on Data that root alone can read, which are removed after the last note, or by the next
start with this job. The numbers of a program are the least it moved, since a connection that opens and closes between
two reads is missed. Only sockets of one program that share a port and name no other end can be counted twice, when one
of them is left out of a read. At 446 s it notes the open ports of macOS as `lsof` gives them, one note for TCP and one
for UDP: how many other devices can reach, how many are open to this device alone, and each program with its ports of
the first kind. A list over 300 characters ends with `and more`. No address is in the notes. With `tb321fu-xprotect=1`
beside it the job also updates XProtect's malware lists, at 180 s if it has an address by 220 s: it runs `xprotect
version`, `check`, `update` and `version` again, notes the return code, the seconds and the output of each, then the
size of the lists. `ConfigDataInstall` stays off. When the note of the second count is missing, the start says nothing
about the time after the first count. With `tb321fu-wifi=8` it also notes `lease yes` with the uptime of the first DHCP
lease or, at 500 s, `lease no`, with no address. The notes are written at most once in a boot: a job that launchd starts
again writes only how the desktop is then and a minute later, for the first two such starts, which it counts with
`again` lines in `/Users/Shared/tb321fu-kept`: whether WindowServer, loginwindow and logind run, and from `launchctl
print` the state, the number of starts and the last end of the first two, with the processor time of audiomxd and
configd so far. With `tb321fu-desk-end=1` the job asks macOS at 300 s to log the user out with `launchctl reboot
logout`, then ends WindowServer with SIGKILL at 360, 420 and 480 s, to show whether macOS comes back to its login window
and draws it whole. It notes the same before the log out, 45 s after each step and at 555 s. Before the last kill it
asks launchd for `NATIVE_METAL_DISABLE_UBWC=1` in the environment of WindowServer, with which the Metal bundle leaves
its textures uncompressed, and a note tells whether launchd and the new process name it, and whether macOS shows the
other variables of that process at all. An image for this argument needs `fb-turn` and `tb321fu-tour=3` and takes
`tour/ends.txt` as its `wide.txt`, which only takes a picture before and after each step. The job restarts at 570 s.
With `tb321fu-tools=1` the job shows whether a program that only Apple's signature vouches for starts here. From 180 s
of uptime on it runs `gnumake --version` as Apple signed it, then three copies of it: an unchanged one, one with a
changed letter in the text it prints and one with a changed byte in its signature, then `llvm-cxxfilt --version`, which
needs almost the same libraries as `clang`. Each gets one note: the bytes changed, the return code, 124 when it was
stopped after 20 s, the first line of its output, the reason in a crash report, who refused it, the bad blocks
`cs-lazy=1` found meanwhile, how many lines the kernel's page check, AMFI, `amfid`, `syspolicyd` and the launch
constraints wrote, and the line that names the refusal, or the first one. A program that starts at the same moment can
write such a line too, so a refusal whose line does not name the program says that. An image for this argument needs
`fb-turn` and `tb321fu-tour=3` and takes `tour/tools.txt` as its `wide.txt`, which takes two pictures and touches
nothing. The job restarts at 460 s. With `tb321fu-tools=2` the job brings Apple's Command Line Tools onto Data and
builds with them. With `tb321fu-wifi=8`, and as long as they are not there, it asks for 8 GiB of free space, waits for a
lease until 300 s of uptime and fetches two of the nine packages of product 142-28105 with `curl` from Apple's server:
`CLTools_Executables.pkg` and `CLTools_macOSNMOS_SDK.pkg`, the SDK of macOS 27.3, 427 MB together. Both have to have the
SHA-256 in the script and a signature `pkgutil` accepts. A fetch that stopped goes on in the next start. `pkgutil
--expand-full` unpacks them, no installer runs, and the result moves to `/Library/Developer/CommandLineTools` in one
step, about 2.5 GiB. The tools stay on Data for the starts after this one, which need no network. macOS 27.3 comes with
`/Library/Developer/CommandLineTools`, empty but for the link `.beta`, which is kept. Tools that came another way are
left as they are and not used. As the logged in user the job then asks for the versions, builds and runs a C program and
a Swift program that uses Foundation, and compiles a C file for iOS 15, for which no SDK is needed. With nobody logged
in nothing is built. Each step gives one note, with the seconds and the largest memory of a build. A step that fails
gives the return code and who refused the program, as above, and ends the test. The last note says whether all steps
passed. The job restarts a minute later, with `tb321fu-wifi=8` not before 620 s, so that the counts of the network come
first, and at 1080 s at the latest. An image for it takes `tour/tools.txt` as its `wide.txt` too. With
`uefi-watchdog-hang=` it writes 8 GiB to Data over and over from 1200 s of uptime on and a line every 5 s from 2400 s
on, with `tb321fu-heat-test=` it asks for a sleep at 440 s, and with 3, 4 or 5 it restarts or shuts down at 780 s, with
6 it restarts at 1570 s, when the menu of the test script did not. With `tb321fu-long=` it restarts at that time. The
package run checks that the job does nothing without one of those arguments.

With `tb321fu-wifi=8` and without `tb321fu-load=1` the job also reads from macOS's own log how much each program moved,
once after the ask for a check at 180 s for an earlier start, once after the count of downloads at 290 s for this one,
and at 522 s for the time since. One note has the web fetches that CFNetwork ended, the other the connections that the
Network framework closed: their number, the KiB in and out in all, then `trustd` and its `ValidUpdater`, which fetch the
list of revoked certificates, `SubmitDiagInfo`, which sends reports to Apple, and the four other programs that moved the
most, each with its number, its KiB in and out and the largest one. No address or name of a host is in them. A fetch
appears in both notes, also one that failed, and one that still runs in neither. A download that a program leaves to the
system counts for `nsurlsessiond`. So each is followed by up to four notes on the fetches over 8 MiB, but not at 522 s:
for the three largest the size, the program that ended it and the time, then the other programs whose log lines have the
same task id, and the names that begin with `com.apple.` in those lines. The first of these notes has the names in all
lines of `nsurlsessiond`. Long numbers in a name are noted as `#` and the user's names as `~`. When the lines of a fetch
name no other program, it can have begun before the span the notes are about. After the first it notes the files over 8
MiB on Data that were written since that start began, by folder as at 454 s. The earlier start is the one before this in
the `boot` lines of `/Users/Shared/tb321fu-kept`, or with `tb321fu-log-at=` and a time as `202612311210` the one that
ran then. With that argument the notes end 700 s after that start, or a minute before the next one began, and hold only
the two sums by program, without large fetches, names and files. None of these notes waits for a network or needs one.

With `tb321fu-long=3600` or `4500` the job only watches the desktop and does nothing on the screen, and none of the
notes above are written unless named here. Every 300 s and once more 240 s before the end it notes the free memory, the
memory of files, the wired memory, that of programs, the compressed memory, what was swapped out, the size of the
kernel's zones as `zprint` gives it, the swap in use, the crash reports of this boot with the names of the first, the
hottest CPU or GPU sensor, the load, the bytes written to the disk, the space on Data, and the minutes WindowServer kept
its process id. The battery is not in it, since macOS has no driver for it. At 300 s, every 900 s and the last time a
further note has the memory of all programs as `top` gives it, the three that grew the most since the first such note,
and the three largest, processes of one name added up. The last time it also notes the slid pages of the shared cache,
the pages of the compressor, the files of `/private/var/vm` and the CPU time by program as above. With `tb321fu-wifi=8`
it reads the link of `en0` every 5 s and notes each of the first 12 changes with its uptime. A drop of less than 5 s can
be missed here, but the driver notes each join and each loss by itself. A second note every 300 s has the link, how
often it went up and down and when it last did, the lease with its length and the time of day it began, the frames,
errors and bytes of `en0`, and the number and size of new files in the folders for assets and updates. Every 900 s and
at the last note it takes one reading of `nettop` and notes the traffic by program, of the connections open at each such
reading, and the downloads of assets, the fetches and connections of each program and the updates since the time before.
Two such spans can share up to 150 s. At the end it calls `shutdown -r now`, and 190 s later `reboot -q` if macOS is
still up. No deadline of the kernel runs beside it. A second process of the job, which starts first and reads no clock,
calls `reboot -q` 400 s after that many seconds of its own, and again every 10 s if that fails. Its own process group
keeps this process alive when the job dies, which launchd then starts again.

With `tb321fu-load=1` the kept store's job runs `package/load/load.c` from 300 s of uptime on, which loads the tablet as
a compiler does. The program first writes 6000 small files, about 210 MiB, to `/private/var/tb321fu-load`. For about 25
s it then tests the cores one by one, each with a thread kept on it: a chain of additions, which gives the clock the
core really runs, a walk over 64 MiB in random order, and the sort step of the load with store bypass, the `SSBS` value
of a thread, off and on. With it on, a load may run ahead of an older store whose address is not known yet. For a second
more all cores read 64 MiB each, which gives the speed of the memory. Two `load:` notes hold the results, one number a
core, with 0 for a core the thread could not be kept on, and the store bypass the program started with. Before the
parts, three processes of the first kind run one after another on core 4 with store bypass on and nothing beside them,
unless core 4 cannot be kept. One `load:` note gives the user and system seconds of each and their page faults, which
shows how much of the time in the parts comes from processes that wait for each other. Then eight threads start one
process after another. Each process maps 300 of the files, 60 in the last part, fills memory with records, sorts and
links them, reads all of them again and writes a file of 0.5 to 4 MiB under another name, which is renamed at the end.
The first 10 minutes take 304 MiB of memory a process: 5 minutes on all cores, then 5 with seven threads and their
processes each kept on one of cores 0 to 6, which shows how much of the heat comes from core 7. These processes turn
store bypass off for the first half of the 5 minutes and on for the second, whatever the kernel starts them with. The
second half begins on a warmer tablet. Part 2c, 40 s, repeats the second half while the kernel's stacks are read
(below). On the Cortex-A720 and X4 a write to `SSBS` can take effect late, Arm's errata 3456091 and 3194386, so the
program puts the barrier behind it that Linux uses (`spec_bar`, `arch/arm64/kernel/proton-pack.c`). Built for Linux on
arm64 it needs a core with the `SSBS` register. The next 2 minutes take 1632 MiB, 12.75 GiB for all eight and so more
than macOS leaves free, with 13 GiB or with the 8 of `memory-outside=0`, and the last 5 minutes 32 MiB with a sync of
each file. After each of these processes come four that read three files and write one, and after every 96 of them, 480
in the last part, one that joins the last 96 files to one of 500 MiB, syncs it and reads it again from the disk. A
process that takes over 400 s is ended and counts as an error. Each result has to be the one in `package/load/sums.txt`,
which comes from the same program on a PC. At the end one more file of 500 MiB is made, and all files are read again and
deleted. A `load:` note a minute gives the right results of all, the errors by kind if there are any, the results a
minute, the page faults, the largest process and the memory: free, files, wired, held by the compressor and for how
much, swapped in and out, and the used and whole size of the swap files. Each part begins and ends with a note, part 2
as 2a, 2b and 2c. The one at the end gives the results a minute over the part and the user and system seconds a process
of the large kind took, by core where they are kept on one. The first six errors have one each with the time and the
exit code or signal, and the last note says `all right`, or `errors` and then the exit code. From 5 s into part 2c the
job runs `spindump` for 10 s, with a sample every 20 ms, and reads where the load's processes were in the kernel. The
first `load, kernel:` note has the samples in the kernel and outside it, and one place in the kernel with its address,
from which the others follow. Up to four more list the places with the most samples, each with its caller: `k+` and the
offset in the kernel, the end of a driver's name or `u` and the start of its UUID with the offset in it, or the last
eight digits of the address, in hexadecimal. The report itself is deleted. Every 15 s the job counts the lines about
processes the kernel killed for memory, and how many of them were idle daemons, in at most one note a minute and twelve
in all. Before the load it starts `built` and `built-arm64e` once each, two programs in no trust cache, and notes the
result: a compiler's own programs are signed like them.

The addon also carries a second launchd job, `package/LaunchDaemons/org.unixnu.tb321fu.awake.plist`, which runs macOS's
own `/usr/bin/caffeinate -d -i` once at load. `caffeinate` holds off the display's idle sleep and the system's for as
long as it runs. The port has no way to put a core to sleep and wake it again, and no key reaches macOS: the keys are
read in UEFI alone. launchd does not start the job again when it ends. Beside `caffeinate` the job removes the Dock's
stored tile pictures, `com.apple.dock.iconcache` in each user's cache folder, once for each Data. The Dock stores a
question mark there for a tile it cannot draw, as for Safari while the App volume was not mounted, and takes it from
there at every later start. The job started 1.5 to 4.7 s before the first Dock in 27 starts. When a Dock runs already
and there was a file, the job stops the Dock, removes the file again and kills the Dock, and launchd starts it anew. The
file `/private/var/db/tb321fu-dock-icons` on Data marks the removal as done. The mark is written only when a file was
removed, none is left and the lookup of the Dock worked, so a start on an empty Data, one without Safari's `Info.plist`
on the App volume and one with a file left leave the removal to the next start. The note `once, dock icons:` in the
log's slots gives the bytes removed, the files left, the way and the mark, and a start with the mark writes none. The
same job turns macOS's automatic updates off once for each Data, since an update of macOS would replace the system this
port is made for. The job writes `false` to five settings of `/Library/Preferences/com.apple.SoftwareUpdate.plist`:
download, installs of macOS, of critical updates, of configuration data and of Background Security Improvements. The
setting for the check itself, `AutomaticCheckEnabled`, has no effect: 27.3 removes it from the file and takes the check
as on. Only Apple's internal builds have a setting that can change that. The job does not write `AutomaticCheckEnabled`,
and macOS still asks Apple for updates by itself. The file `/private/var/db/tb321fu-updates` marks the five settings as
written, and with the mark the job changes no setting again. macOS shows its update settings in System Settings, and one
turned on there later stays on. Every start reads the five values from the file and notes `once, updates read:` with
them and the number of those that are on. A setting missing from the file counts as on. With `tb321fu-wifi=8` the kernel
takes `en0`'s link up after a join only once this note and `once, assistants read:` are there (Kernel). `routine` has
the job and both notes too, but not the job of the kept store with its counts. When a value could not be turned off the
first time, the note begins `once, updates not read:` and the link stays down. Every addon of a package run carries the
job, and stages 7p-first to 7x require it (Payload).

The job also turns off the reports that macOS sends to Apple, since Setup Assistant, which asks about them, never runs
here. In 27.3 a missing answer counts as yes on a beta build. The answers are in `/Library/Application
Support/CrashReporter/DiagnosticMessagesHistory.plist`. The job sets `AutoSubmit` and `ThirdPartyDataSubmit` to `false`,
`AutoSubmitVersion` to 18, without which macOS drops the `false`, and removes `SeedAutoSubmit`, which beta builds read
first. The file `/private/var/db/tb321fu-reports` marks this as done, and with the mark the job only fills in an answer
that is missing, so reports turned on in System Settings stay on. Every start notes `once, reports read:` with the four
values and how many of the two kinds of report are on, and a start that changes one also has the values from before.
When a value could not be set, the note begins `once, reports not read:`. The job sets the reports before it notes the
updates, so no start with this job has a network before that. The link does not wait for a value that could not be set.

That answer alone does not end the sending: with it, `SubmitDiagInfo` still sent 1.8 MB in the test start of 2027-01-02.
Eight jobs of macOS send reports or usage data to Apple and do nothing else. Four belong to the system:
`SubmitDiagInfo`, which sends the files of the `DiagnosticReports` folders when `osanalyticshelper`,
`diagnostics_agent`, `analyticsd` or `ReportCrash` asks it, `cloudtelemetryd`, `rtcreportingd` and `symptomsd-diag`.
Four run in the session of a user: `securityuploadd`, `parsec-fbf`, `geoanalyticsd` and `dprivacyd`. None of them can be
turned off with `launchctl disable` while System Integrity Protection is on (Kernel). The awake job notes `once, senders
of reports:` with the number of these jobs that launchd has loaded, for the system and for the users, and the names of
those that run. The same note comes again 480 s later. The note only tells, and holds nothing back. Other programs send
usage data beside their work, as the App Store, the sign in with an Apple Account, the update check, `triald` and
`promotedcontentd` do. The note leaves them out.

With `tb321fu-hosts=1` the job also points three names of Apple at no address, for 7y-restart and `routine`. Before
`en0` has a link it puts `0.0.0.0` and `::` for each into `/etc/hosts`: `iphonesubmissions.apple.com` and
`radarsubmissions.apple.com`, to which `SubmitDiagInfo` sends reports, and `unlinkability.apple.com`, from which
`DPSubmissionService` takes its settings for `dprivacyd`. Of the other system programs and libraries of 26C5035r only
`diagnostics_agent` and `OSAnalyticsPrivate` have one of these names, and both belong to the reports. Apps were not
read. The lines stand once, between two marker lines that name the argument, and are written new when they differ. The
rest of the file stays as it is, byte for byte, with its owner and mode. A start without the argument takes the lines
out again. When only one of the two markers is there, one is there twice or they are in the wrong order, or the file is
missing or a link, the job changes nothing. The note `once, names of report senders:` gives the number of names in the
file and what was done. With the argument a second one 480 s later gives how many of them lead nowhere when macOS looks
them up. System Integrity Protection covers the link `/etc`, not the file, and macOS's `mDNSResponder` answers from it
before it asks a server. Not run on the tablet yet.

The other senders still send: `cloudtelemetryd`, `rtcreportingd`, `symptomsd-diag`, `securityuploadd`, `parsec-fbf` and
`geoanalyticsd` use names that other parts of macOS need too, or have no name of a server in their own text.
`SubmitDiagInfo` has a second way, by a relay to `gateway-oblivious.apple.com`, which the three names do not end. Which
reports take that way is not known.

The job turns off Siri, dictation and Apple Intelligence too, since their models can take 7 GB and more and this port is
used for builds. It writes `false` to `Assistant Enabled` and `Dictation Enabled` in `com.apple.assistant.support`, to
`Dictation Enabled` in `com.apple.assistant.public` and to `device` in `com.apple.CloudSubscriptionFeatures.optIn`, in
the preferences of each user and as that user. With an Apple Account signed in, macOS keeps the Apple Intelligence
switch under the account's number, so the job writes that one as well. The file `/private/var/db/tb321fu-assistants`
marks a user whose switches are all off by the user's number. A user made later, or an account signed in later, gets
this at the next start, not before. After that the job only fills in a switch that is missing, so one turned on in
System Settings stays on. Every start notes `once, assistants read:` with the number of users, of switches, of those
that are on and of those turned off in this start, with no name. When a switch could not be turned off, or there is no
user yet, the note begins `once, assistants not read:`, and `en0`'s link stays down. `ConfigDataInstall`, one of the
five update settings, also stops the full video of the default wallpaper and Apple's experiments, as read in macOS's
code. It does not stop all updates of XProtect's malware lists: macOS updated them once by itself on 2026-12-31 with the
five settings off. The job also marks `en0` as an expensive network, as macOS does for a phone's hotspot, and the same
note says whether macOS shows the mark. Background downloads of macOS that avoid such a network then wait.
`mobileassetd` allows it by default for downloads that a program asks for. Whether a wallpaper video that someone picks
waits is not known. `sudo ifconfig en0 -expensive` takes the mark away until the next start. `en0`'s link does not wait
for it. The job turns off the kernel's own lines about TCP and UDP connections with `net.inet.tcp.log.enable` and
`net.inet.udp.log.enable`, since they hold addresses and filled the log in the first start with a network, and the note
gives both values as read back.

With `tb321fu-remote=1` beside `tb321fu-wifi=8` the job starts macOS's own SSH server for one other computer in the same
network, so that builds can be started from there. Without the argument nothing of it runs and nothing is left turned
on, and macOS's own Remote Login stays as it is in System Settings. When that one is on, it holds the port, this server
ends at once, and the filter below lets the same one computer alone reach it. The image carries the public half of one
key and the address of that computer as `remote/keys` in the GPU addon, one line of an `authorized_keys` file:
`from="<address>",restrict,pty ssh-ed25519 <key>`. Neither is in this repository, and the payload check asks for the
file with this argument, refuses it without, and takes only an ed25519 key for one private IPv4 address. The job reads
that line, takes the one account of this Mac and writes the server's settings anew at each start to
`/private/var/db/tb321fu-remote`: the key alone lets in, no password, no other account and no root, no forwarding of
ports, agents or displays, no tunnel. The server's own penalties for failed logins are off: only that one computer
reaches it, so they could only lock that one out. An account name with other letters than `a` to `z`, digits, `_` and
`-`, or a second account, leaves the server off. `tb321fu-remote=2`, for 7y-restart alone, lets root in by the same key,
for an install that needs it. The packet filter takes TCP port 22 from that address and drops it from every other one,
over IPv6 too, before the server sees a byte. TCP packets in fragments are dropped from everyone, since a filter by port
does not see them. The rules lie in the anchor `com.apple/tb321fu`, which macOS's own `/etc/pf.conf` reads. When they
are not in place the server does not start. The host key is made on the tablet at the first such start and stays in the
same folder, for root alone. The note `once, remote:` says who may log in and gives the fingerprint of the host key, or
why the server is off, with no address and no name. A second note follows when the server ends, and the job does not
start it again. The package run starts the server on the runner's Mac with these settings: the key gets in, a password,
another key, root, another account, a forwarded port and another address do not.

## Boot image

Header v2: gzip of the board's BootShim (`firmware/BootShim/BootShim.S`) and the FD as the kernel, the stock device tree
`006.dtb` in the DTB section with the `[[bootimg.dtb_node]]` nodes of `board.toml` added, and an AVB footer for the 96
MiB `boot` partition. The one node is `/reserved-memory/splash_region`: without it the ABL powers the panel down before
the jump. The builder refuses a stock device tree other than the one `dtb_sha256` in `board.toml` names, and a kernel
and ramdisk past the ABL budget of 87547904 bytes.

`--partition recovery --overlay <file>` builds the image for the 100 MiB `recovery_b` instead. The ABL starts that
partition once when the reboot reason is recovery, and the start after it is the active slot's `boot` again. For a
recovery image the ABL takes the overlay from the image and not from `dtbo_b`, so `<file>` is the first 4096 bytes of
the tablet's `dtbo_b`, a table with one entry, and `[bootimg.recovery]` in `board.toml` pins its sha256.

The recovery image is filled with zeros to 104787968 bytes, so the AVB signature block is always there and the footer in
the last 4096 bytes. The ABL reads this block at every start of the slot, `boot` included, and a block it cannot parse
stops the start. A write that is cut off must therefore leave a footer that names a whole block. The report gives the
place and size of the block as `avb_block`.

The builder runs `scripts/check-tb321fu-avb.py` on every image before the image gets its name, for `boot` and for
`recovery`. The check reads the footer and the block with the limits of the ABL's libavb 1.2: the versions, the end of
the release string, sizes in steps of 64 bytes, every field inside its data, descriptors that start and end in steps of
8 bytes, and flags 0. The block must hold one sha256 descriptor, of this partition and over the whole image, and
`avbtool` must read the image and verify it against the key. A build that fails leaves no image and no report under that
name.

The builder takes only firmware built with `DEAD_MAN_LAND_SYSTEM = "TRUE"` for `recovery`, and refuses a payload with
`data-reset` or `uefi-watchdog-hang`, with a value or without: the image starts many times. `tb321fu-heat-test` is
taken: its start ends in a restart by itself, and the next one mounts Data again. The ABL starts no kernel from
`recovery_b` while the header of `pvmfw_b` has a kernel size above 0. Images start from `recovery_b` since 2026-12-28.

## License

GPL-2.0-or-later, see [LICENSE](LICENSE). Files from other projects keep their own license, with the texts in
[LICENSES](LICENSES):

- APSL-2.0: `patches/xnu-12377/sheng-kernel-stack-shift.patch` (UniXNU/UniXNU-sheng@68800685),
  `sheng-user-va-47bit.patch` (UniXNU/UniXNU-sheng@1dea4c65), `kqueue-wl-discover-only.patch` (UniXNU/UniXNU@4a9aab78),
  `pipe2-return-values.patch` (UniXNU/UniXNU@f7ea553b), `shared-region-neighbour-retry.patch` (UniXNU/UniXNU@4b71847b,
  pull request 448), `macos-gpu-bundles-sandbox-map.patch` (UniXNU/UniXNU@f7ea553b, after patches of
  Droid-VM/UniXNU-droidvm@80b62946, whose `LICENSE` is BSD-2-Clause-Patent, and Droid-VM/macOS-DroidVM@c56d69fc,
  Copyright (c) 2026 Droid-VM contributors, whose `LICENSE` is MIT), `macos-materialize-library-apple.patch`
  (UniXNU/UniXNU@6ee8c562 with the repair of @55331475), `tb321fu-volume-group.patch`
  (UniXNU/UniXNU@f7ea553b, a part) and `rootvnode-union-refcount.patch`
  (UniXNU/UniXNU@4a9aab78), each with its BSD-2-Clause-Patent notice, `tb321fu-discover-owner.patch`,
  `tb321fu-prelink-text-hint.patch`, `tb321fu-cpu-start-ttep.patch`, `tb321fu-owner-root-open-gate.patch` and
  `tb321fu-exit-trace-gate.patch`, the `osfmk/conf/files.arm64` part of `tb321fu-uefi-watchdog.patch`, and the
  `osfmk/conf/files.arm64`, `osfmk/console/serial_console.c` and `osfmk/kern/debug.c` parts of
  `tb321fu-usb-console.patch`, `tb321fu-panic-log.patch`, `tb321fu-source-storage-start.patch`,
  `tb321fu-boot-watchdog-policy.patch`, `tb321fu-user-va-width.patch`, `tb321fu-initproc-trace.patch`,
  `tb321fu-lockdown-mode-state-public.patch`, `tb321fu-heat-sysctl.patch`, `tb321fu-text-fixup-skip.patch`,
  `tb321fu-bootstrap-8g.patch`, `tb321fu-avoided-cores.patch`, `tb321fu-swap-wake.patch`, `tb321fu-failed-calls.patch`,
  `tb321fu-launch-refusal.patch`, `tb321fu-corpse-cause.patch`, `tb321fu-repeat-tlbi.patch`, `tb321fu-core-bind.patch`,
  `tb321fu-store-bypass.patch`, `tb321fu-kernel-bypass.patch`,
  the `osfmk/arm/caches.c`, `osfmk/arm64/arm_vm_init.c` and `machine_routines.c` parts of
  `tb321fu-memory-outside.patch`, `tb321fu-no-jetsam.patch`, `tb321fu-exit-note.patch`, `tb321fu-take-over.patch`,
  `tb321fu-front.patch`, `tb321fu-root-free-space.patch`, `tb321fu-app-cryptex-protected.patch` and the
  `osfmk/conf/files.arm64` and `bsd/dev/arm64/sysctl.c` parts of `tb321fu-hold.patch` and `tb321fu-tour-size.patch`:
  changes to Apple's XNU, each with a dated notice line in every file it changes. The two patches in
  `socs/sm8650/patches`, from loolooc/UniXNU-sm8650-common@0ecf7ae0 with its BSD-2-Clause-Patent notice in
  `socs/sm8650/LICENSE`, change XNU's `start.s` and `bsd_init.c` too, without a dated notice line of their own
  (2026-11-04). `bsd/kern/lockdown_mode.c`, which `tb321fu-lockdown-mode-state-public.patch` changes, carries Apple's
  APSL 1.1 notice, and the change to it is offered under APSL 2.0, as section 7 of APSL 1.1 allows. The
  `IOBlockStorageDevice.cpp` that `scripts/build-tb321fu-source-storage.py` writes from IOStorageFamily-337.100.1 for
  each kernel build carries one too. The Ethernet controller is compiled with the headers of
  apple-oss-distributions/IONetworkingFamily at IONetworkingFamily-188 (commit bb910e2b), which the kernel build
  fetches. The touch device is compiled with the headers of apple-oss-distributions/IOHIDFamily at
  IOHIDFamily-2238.120.5 (commit e31e90a2), which the kernel build fetches too.
- BSD-2-Clause-Patent: `socs/sm8650/soc.toml` (loolooc/UniXNU-sm8650-common@0ecf7ae0, Copyright (c) 2026, UniXNU
  contributors), `PlatformSecLib`, `PlatformPeiLib`, `tb321fu.dsc` and `tb321fu.fdf` in
  `firmware/overlay/Platforms/Lenovo/tb321fuPkg` (Mu-Silicium and EDK2), the workflows in `.github/workflows` (UniXNU),
  `scripts/tb321fu_symbols.py` (the symbol reader of `patch-xnu-entry-probe.py` in UniXNU@0c1bac3d, limited to the
  kernel's own fileset entry), `firmware/patches/darwinboot-lzma-kernel.patch`, `darwinboot-calm-start.patch` and
  `darwinboot-window-high.patch`, written for DarwinBoot in UniXNU under its license, and
  `patches/unixnu/payload-system-title.patch`, a change to UniXNU's `scripts/unixnu/payload.py`, and
  `patches/unixnu/seed-floor-1gib.patch` and `seed-desktop.patch`, changes to its `make-macos-data-seed.py` and
  `seed-data-grow.py`. Also the patches in `patches/ufs` and the fixture patches in `scripts/ufs-cases`, changes to
  `NativeUfs.cpp`, `SmmuTakeover.h`, `RootQueue.h`, `RootLayout.h` and `RootCommands.h` of UniXNU/ShengUfs@99d8bcd3,
  whose SPDX lines name BSD-2-Clause-Patent, the patches in `patches/ramblock`, changes to `NativeRamBlock.cpp` and
  `PersistOverlay.h` in `drivers/RamBlock` of UniXNU@0c1bac3d with the new `PersistStop.h` and `PersistCount.h`, the
  patches in `patches/gopframebuffer`, changes to `NativeLegacyRequest.h`, `NativeLegacyDisplay.cpp`,
  `Test/request-state.c` and `Test/check-fence-wait.py` of UniXNU/GopFramebuffer@b0d812d5, the patches in
  `patches/armcpu`, changes to `ArmCpu.cpp` of UniXNU/ArmCpu@d90e457b, Copyright (c) 2026, ArmCpu contributors, whose
  `LICENSE` is BSD-2-Clause-Patent,
  `package/SourceStorage.cpp`, `SourceRootPolicies.cpp`, `SourceRootBinding.cpp` and `SourceStorageGate.h`, from
  `package` of UniXNU/UniXNU-sheng@1dea4c65, Copyright (c) 2026, UniXNU contributors, `package/KeyStore.cpp`, written
  after `package/KeyStoreProbe.cpp` of the same commit, `package/Display.cpp`, written after
  `package/LegacyDisplayProbe.cpp` of the same commit and, for its default surface factory and surface allocation, after
  the support file `scripts/build-gop-legacy-display-27.py` of UniXNU/UniXNU-sheng@73b84d06 writes,
  `scripts/build-tb321fu-legacy-display.py`, written after the display part of that script and, for its AES and Ethernet
  parts, after those parts of the same script at UniXNU/UniXNU-sheng@1dea4c65, `scripts/legacy-display-26C5035r.json`,
  from UniXNU/UniXNU-sheng@73b84d06, `package/SoftwareAes.cpp`, written after `package/SoftwareAesProbe.cpp` of
  UniXNU/UniXNU-sheng@1dea4c65, `scripts/software-aes-26C5035r.json`, from that commit, `package/network/Ethernet.cpp`,
  written after `package/ShengEthernet.cpp` of that commit, `scripts/net-ether-26C5035r.json`, from that commit,
  `scripts/build-tb321fu-source-storage.py`, written after `build-sheng-source-storage.py` in UniXNU@0c1bac3d, and
  `package/gpu/Gpu.cpp`, `Gpu.h` and `Metal.cpp`, written after `PadA750ClockObserve.inc`, `PadA750RpmhObserve.inc`,
  `PadA750SmmuObserve.inc`, `PadA750GmuClocks.inc`, `PadA750GmuDma.inc`, `PadA750GmuFirmware.inc`,
  `PadA750HfiStartup.inc`, `PadA750GpuDma.inc`, `PadA750Cp.inc`, `PadA750Zap.inc`, `PadA750ClientVm.inc` and
  `PadA750Graphics.inc` in `package` of breezeczz/UniXNU-caihong@53670d2, with its publish order and interrupt handler,
  and its coherence proof after `PadA750Coherence.inc` and `PadA750ImportedRead.inc` of the same commit, and the views
  of UniXNU's Adreno740 sources in `scripts/build-tb321fu-legacy-display.py`, written after `pad_a750_vm_sources.py` and
  `build_pad_a750_dma.py` in its `scripts`, Copyright (c) 2026, UniXNU contributors, whose `LICENSE` is
  BSD-2-Clause-Patent. `package/touch/Touch.cpp`, `TouchProtocol.h` and `package/gpu/OwnedPage.h` are written here. The
  HID device's attach and its publish thread in `Touch.cpp` are written after `package/HidInputProbe.cpp`, and its
  feature report answer after `package/KeyboardCover.cpp`, of UniXNU/UniXNU-sheng@1dea4c65, Copyright (c) 2026, UniXNU
  contributors, whose `LICENSE` is BSD-2-Clause-Patent. `scripts/hid-device-26C5035r.json` is from that commit, and so
  is the value of `text-fixup0` in `scripts/check-tb321fu-payload.py`, from its `board.toml`. `Touch.cpp` takes SE4's
  register names from `GeniSpi.h` of `drivers/QcomGeniSpi` (eac47bae) in UniXNU@0c1bac3d, Copyright (c) 2026,
  NativeGeniSpi contributors, whose `LICENSE` is BSD-2-Clause-Patent, and the kernel links none of QcomGeniSpi's code.
  The kernel built here carries ShengUfs, Copyright (c) 2026, blu-sharky, whose `LICENSE` is BSD-2-Clause, and
  `NativeKeyStoreEvents.cpp` of UniXNU/AppleKeyStoreState@6ff4f11d, Copyright (c) 2026, NativeKeyStoreEvents
  contributors, whose `LICENSE` is BSD-2-Clause-Patent, and `NativeLegacyDisplay.cpp` and `NativeGOPPresenter.cpp` of
  UniXNU/GopFramebuffer@b0d812d5 and `NativeAES.cpp` of UniXNU/SoftwareAES@da07dd5c, each Copyright (c) 2026,
  ArmVirtPlatform contributors, whose `LICENSE` is BSD-2-Clause-Patent. `scripts/build-tb321fu-legacy-display.py` runs
  `scripts/build-adreno740-accelerator.py` and loads `scripts/xnu_symbols.py` of UniXNU@0c1bac3d from the build tree.
  The package workflow builds the boot shim with `build_boot_shims` of `scripts/build-boot-runtime.py` and appends its
  CDHash with `scripts/trust-append-module.py`, both of UniXNU@0c1bac3d, which it loads from its UniXNU checkout.
  `addon_files` and `trust_entries` of `scripts/check-tb321fu-payload.py` are written after `addon_hashes` and the trust
  module read of `scripts/build-boot-runtime.py` in UniXNU@0c1bac3d, Copyright (c) 2026, UniXNU contributors. The
  package workflow builds the trustcache artifact's Metal bundle with the patches of `patches/mesa` and
  `scripts/build-turnip-darwin.py`, `scripts/build-boot-runtime.py`, `scripts/rust-pac-rewrite.py` and the symbol
  renames of `scripts/build-adreno-metal-plugin.py` of UniXNU@0c1bac3d, Copyright (c) 2026, UniXNU contributors, and the
  bundle links the Mesa code those patches change. The bundle's compile flags, link line and property list follow
  `scripts/build_pad_native_metal_r3.py` of breezeczz/UniXNU-caihong@53670d2, Copyright (c) 2026, UniXNU contributors,
  whose `LICENSE` is BSD-2-Clause-Patent.
- BSD-2-Clause: `MemoryMapLib`, `Include/DXE.inc` and `Include/APRIORI.inc` in the same package, in the form of
  Mu-Silicium's OnePlus `giuliaPkg` (as in UniXNU/uefi-sheng@66421cb7), with the regions of the tablet's own XBL
  memory map, and `firmware/overlay/Resources/Configs/tb321fu.toml` and `firmware/BootShim/BootShim.S` from
  Mu-Silicium. The trustcache artifact's Metal bundle carries xxHash's `xxhash.h` in Mesa@85fda3b3's `src/util`,
  Copyright Yann Collet.
- BSD-3-Clause: `socs/sm8650/dts/sm8650.dtsi` (loolooc/UniXNU-sm8650-common@0ecf7ae0, from UniXNU's SM8550 file and
  Linux's `sm8650.dtsi`, Copyright (c) 2023, Linaro Limited), `dts/tb321fu.dts`, generated from the MicroOS board device
  tree, and Berkeley SoftFloat 3e's `softfloat.c` and `softfloat.h` in Mesa@85fda3b3's `src/util`, Copyright The Regents
  of the University of California, in the trustcache artifact's Metal bundle.
- MIT: `DeadManLib`, `Include/Library/DeadManLib.h` and `Include/DeadManShared.h` in the same package, written after
  `BootReset.c` in hannana-26/UniXNU-houji-ios27, and `osfmk/arm64/tb321fu_watchdog.c` of
  `patches/xnu-12377/tb321fu-uefi-watchdog.patch`, written after `BootReset.c` in hannana-26/UniXNU-houji-ios27 and
  UniXNU/UniXNU-sheng@1dea4c65, with the SMC call of their `smc2`, `osfmk/kern/tb321fu_leave.h` of
  `patches/xnu-12377/tb321fu-avoided-cores.patch`, `osfmk/kern/tb321fu_wake.h` of
  `patches/xnu-12377/tb321fu-swap-wake.patch`, `osfmk/kern/tb321fu_take.h` of
  `patches/xnu-12377/tb321fu-take-over.patch`, `osfmk/kern/tb321fu_front.h` of `patches/xnu-12377/tb321fu-front.patch`,
  `osfmk/arm64/tb321fu_memory_test.h` of `patches/xnu-12377/tb321fu-memory-outside.patch`, and
  `osfmk/arm64/tb321fu_hold.h` and `tb321fu_power.c` of `patches/xnu-12377/tb321fu-hold.patch` with
  `package/KeptClock.c`, `package/Rtc.h`, `package/RtcWindows.h`, `package/PowerKey.c`, `package/PowerKey.h`,
  `package/Beat.c` and `package/CallTrace.c`, written for this port, and `osfmk/arm64/tb321fu_usb_console.c` of
  `patches/xnu-12377/tb321fu-usb-console.patch`, whose DWC3 endpoint, control transfer and CDC ACM descriptor code comes
  from `usb/Dwc3.c` of FFT-infra/QcomXnuUsbDebug@ab6e3635, itself from `usb_dwc3.c` of AsahiLinux/m1n1 v1.4.17
  (Copyright The Asahi Linux Contributors), and `package/BootWatchdogPolicy.c`, from `package/BootWatchdogPolicy.c` of
  UniXNU/UniXNU-sheng@1dea4c65 (Copyright (c) 2026, UniXNU contributors), cut to its entry point, and
  `package/BootLog.c`, cut from `package/BootLog.c` of the same commit to its header, message buffer and Data row, with
  its open rule in `package/BootLogOpen.h` and its compose function at 083094d kept as
  `scripts/ufs-cases/bootlog-plain-loads.txt`. The SMMU identity read of `package/gpu/Gpu.cpp` follows
  `drivers/Adreno740/NativeAdrenoService.cpp` of UniXNU@0c1bac3d, Copyright (c) 2026 NativeAdreno contributors, whose
  `LICENSE` is MIT. The kernel's GPU ladder links `ArmSmmu4K.c`, `ArmSmmu4KContext.c`, `ArmSmmu4KProgram.c`,
  `ArmSmmu4KStreams.c`, `ArmSmmu4KMmio.c` and `ArmSmmu4KLive.c` of `kits/ArmSmmu4K` in UniXNU@0c1bac3d, Copyright (c)
  2026 ArmSmmu4K contributors, whose `LICENSE` is MIT, which `scripts/build-tb321fu-legacy-display.py` compiles from the
  UniXNU checkout. ShengUfs's `patches/ufs/0006-tb321fu-touch-translate.patch` calls `ArmSmmu4KBuild`,
  `ArmSmmu4KEncodeContext` and `ArmSmmu4KValidateContextReadback` of that copy and `0008-tb321fu-wifi-stream.patch` the
  last two, both compile with the kit's headers alone, and `scripts/ufs-cases/SmmuTranslate.cpp` and `WifiStream.cpp`
  compile `ArmSmmu4K.c` and `ArmSmmu4KContext.c` for the host. The display archive's Metal device links sixteen sources
  of `drivers/Adreno740` in UniXNU@0c1bac3d, four of them through that script's views, and
  `NativeAdrenoAccelerator.cpp`, Copyright (c) 2026 NativeAdreno contributors, whose `LICENSE` is MIT. The accelerator
  includes `drivers/AdrenoMetal/OriginalAcceleratorABI.h` of the same commit, Copyright (c) 2026 NativeMetal
  contributors, whose `LICENSE` is MIT. The Metal device also links `AdrenoPM4.c` of `kits/AdrenoPM4`, Copyright (c)
  2026 AdrenoPM4 contributors, whose `LICENSE` is MIT. The trustcache artifact's `apfs_boot_util` is built from
  `scripts/macos-boot-shims/apfs_boot_util.c` of UniXNU@0c1bac3d, whose SPDX line names MIT. The trustcache artifact's
  Metal bundle is UniXNU/NativeMetal@72721e42, whose SPDX lines and Cargo workspace name MIT, with the patches in
  `patches/nativemetal` (MIT). The first three take out the pieces NativeMetal adapted from
  brunostjohn/ios-on-switch-lmao; the bundle carries no code of that project. The bundle links Mesa@85fda3b3's compiler
  archives of `src/freedreno`, `src/compiler`, `src/util` and `src/c11` (MIT, The Mesa Project), with NativeMetal's copy
  of Mesa's register headers under Mesa's freedreno copyright (Rob Clark, Ilia Mirkin and others, MIT), and Rust
  1.98.0's std, core, alloc, panic_unwind, unwind and std_detect and the crates.io packages std builds for it,
  addr2line, gimli, object, cfg-if, hashbrown, libc, rustc-demangle, adler2, miniz_oxide and memchr (MIT, alone or as
  one choice; Copyright The Rust Project Contributors for std).
- Apache-2.0 with the LLVM exception: Rust 1.98.0's compiler_builtins in the Metal bundle, MIT AND Apache-2.0 WITH
  LLVM-exception AND (MIT OR Apache-2.0), and libc++'s `std::atomic` wait and notify, which the bundle takes inline from
  the SDK's headers, with the texts in `LICENSES/Apache-2.0.txt` and `LLVM-exception.txt`.
- BSD-3-Clause-Clear, BSD-3-Clause, BSD-2-Clause, ISC, MIT and public domain: the 84 files of openbsd/src@1c14508b that
  `package/wifi/bsd/pins.txt` lists with the license each names. The kernel build fetches and links them, and each keeps
  its notice. `patches/qwz` changes three of them, `qwz.c`, `if_qwz_pci.c` and `net80211/ieee80211_proto.c`, under their
  licenses. BSD-3-Clause-Clear are `qwz.c`, `qwzreg.h`, `qwzvar.h` and `if_qwz_pci.c`, Copyright (c) 2018-2021 The Linux
  Foundation and (c) 2021-2022 Qualcomm Innovation Center, Inc., two of them also with the ISC notice of Stefan
  Sperling. The BSD files are Copyright (c) Atsushi Onoe, Sam Leffler (Errno Consulting), David Young, Aaron D. Gifford,
  Artur Grabowski, Niels Provos, Damien Bergamini, the WIDE Project and The Regents of the University of California. The
  ISC files are Copyright (c) Damien Bergamini, Stefan Sperling, Christian Ehrhardt, Reyk Floeter, David Gwynne, Theo
  Buehler and Markus Friedl, the MIT files Copyright (c) Thomas Pornin and Mike Belopuhov. The files in
  `package/wifi/bsd` itself are written for this port and MIT, but `Kernel.cpp`, `Host.cpp` and `WindowPool.h`, which
  are GPL-2.0-or-later like the rest of the port.
- BSL-1.0: `impl/threads_posix.c` and `threads_win32.c` of Mesa@85fda3b3's `src/c11`, Copyright yohhoy 2012, in the
  Metal bundle.
- CC0-1.0: BLAKE3 1.8.2 in Mesa@85fda3b3's `src/util/blake3`, in the Metal bundle.
- Zlib: foldhash 0.2.0, Copyright (c) 2024 Orson Peters, a package std builds, in the Metal bundle.

`Touch.cpp`, `TouchProtocol.h`, the paths vote of `Gpu.cpp` and `patches/ufs/0006-tb321fu-touch-translate.patch` take
facts from two GPL-2.0-only sources and no line of either. The NT36523N's registers, frame layout and upload sequence
come from MicroOS's `packages/kernel-y700/patches/0008-Input-add-Novatek-NT36523-SPI-touchscreen-driver.patch`. The
rules of the GPI transfers, of SE4's clock and setup, of its paths and of the touch banks come from Linux v7.4-rc2: the
TREs, context words and command order of `drivers/dma/qcom/gpi.c`, the GSI settings of `drivers/spi/spi-geni-qcom.c`,
the init, the GPI mode select, the clock level rule and the paths' vote of `drivers/soc/qcom/qcom-geni-se.c`, the DFS
rate of `drivers/clk/qcom/clk-rcg2.c`, the clock and pin words of `drivers/clk/qcom/gcc-sm8650.c` and
`drivers/pinctrl/qcom/pinctrl-sm8650.c`, the paths' BCMs and their words of `drivers/interconnect/qcom/sm8650.c`,
`icc-rpmh.c` and `bcm-voter.c`, the banks' words, reset and fault reads of `drivers/iommu/arm/arm-smmu/arm-smmu.c` and
`arm-smmu-impl.c`, and the page attributes of `drivers/iommu/io-pgtable-arm.c` and `drivers/iommu/dma-iommu.c`.

`package/Heat.cpp` takes facts from four files of Linux v6.12 and no line of any: the addresses of the TSENS blocks and
the clock domains, the place of each sensor and the cores of each domain from `arch/arm64/boot/dts/qcom/sm8650.dtsi`,
whose SPDX line names BSD-3-Clause, the status word's place and format from `drivers/thermal/qcom/tsens-v2.c`, and the
clock registers and the table's format from `drivers/cpufreq/qcom-cpufreq-hw.c`, and the L3 clock's register from
`drivers/interconnect/qcom/osm-l3.c`, whose SPDX lines name GPL-2.0.

`package/Panel.cpp` and `package/PanelWords.h` take facts from files of Linux commit 7475ea8b and no line of any: the
places of the pipes, controls and links from `drivers/gpu/drm/msm/disp/dpu1/catalog/dpu_10_0_sm8650.h`, their registers
from `dpu_hw_sspp.c`, `dpu_hw_ctl.c`, `dpu_hw_intf.c`, `dpu_hw_util.c` and `dpu_hwio.h` beside it, the wait for the
flush bits from `dpu_encoder_phys_vid.c`, the address a pipe reads from
`drivers/gpu/drm/msm/registers/display/mdp5.xml`, and the clock words from `drivers/clk/qcom/gcc-sm8650.c` and
`dispcc-sm8550.c`.

`package/wifi/Wifi.cpp`, `package/wifi/Wifi.h` and `vrmRead` in `package/gpu/Gpu.cpp` take facts from eight files of
Linux commit 7475ea8b and no line of any: the switches, clock words and resets from `drivers/clk/qcom/gcc-sm8650.c` and
`gdsc.c`, the reference clock from `drivers/clk/qcom/tcsrcc-sm8650.c` and the pins' words from
`drivers/pinctrl/qcom/pinctrl-sm8650.c`, whose SPDX lines name GPL-2.0-only, and the read command and its answer from
`drivers/soc/qcom/rpmh.c` and `rpmh-rsc.c`, the RF clock's enable from `drivers/clk/qcom/clk-rpmh.c` and the rails'
words from `drivers/regulator/qcom-rpmh-regulator.c`, whose SPDX lines name GPL-2.0. The pin numbers and the rails'
voltages are those of MicroOS's device tree.

`package/wifi/Pcie.cpp` and `package/wifi/PcieWords.h` take facts from more files of the same Linux commit and no line
of any: the controller's registers and order from `drivers/pci/controller/dwc/pcie-qcom.c`, `pcie-designware.c`,
`pcie-designware.h` and `pcie-designware-host.c`, the configuration space from `drivers/pci/pci.h` and
`include/uapi/linux/pci_regs.h`, the PHY's tables and order from `drivers/phy/qualcomm/phy-qcom-qmp-pcie.c`,
`phy-qcom-qmp.h`, `phy-qcom-qmp-qserdes-com-v6.h`, `phy-qcom-qmp-qserdes-txrx-v6.h`, `phy-qcom-qmp-pcs-v5.h`,
`phy-qcom-qmp-pcs-v6.h` and `phy-qcom-qmp-pcs-pcie-v6.h`, and the clock rules from `drivers/clk/qcom/clk-rcg.h`,
`clk-rcg2.c`, `clk-branch.c` and `clk-alpha-pll.c`, whose SPDX lines name GPL-2.0, `pci_regs.h` with the syscall note,
the pipe clock's mux from `clk-regmap-phy-mux.c` and the bus clocks from `drivers/interconnect/qcom/sm8650.c`, whose
SPDX lines name GPL-2.0-only, the vote for them from `icc-rpmh.c` and `bcm-voter.c` beside it, already named here, and
the addresses from `arch/arm64/boot/dts/qcom/sm8650.dtsi`, whose SPDX line names BSD-3-Clause. The chip's window
register and version word come from OpenBSD's `sys/dev/pci/if_qwz_pci.c` at commit 1c14508b, whose head holds an ISC and
a BSD license, with no line of it.

`package/wifi/DmaWords.h`, `Window.cpp`, `Msi.cpp` and `patches/ufs/0008-tb321fu-wifi-stream.patch` take facts from four
files already named here and no line of any: the stream table and its hash from `pcie-qcom.c`, the message words and
their target from `pcie-designware.h` and `pcie-designware-host.c`, and the streams and the interrupt from
`sm8650.dtsi`.

`package/Rtc.h` takes facts from four files of Linux v7.4-rc2 and no line of any: the arbiter's registers, its map and
the owner rule from `drivers/spmi/spmi-pmic-arb.c`, the counter and its control register from
`drivers/rtc/rtc-pm8xxx.c`, whose SPDX lines name GPL-2.0-only, and the addresses from
`arch/arm64/boot/dts/qcom/sm8650.dtsi` and `pmk8550.dtsi`, whose SPDX lines name BSD-3-Clause. `package/PowerKey.h`
takes facts from two files of Linux v6.18 and no line of either: the subtype, the status register and the key's bit in
it from `drivers/input/misc/pm8941-pwrkey.c`, whose SPDX line names GPL-2.0-only, and the address from `pmk8550.dtsi`.
