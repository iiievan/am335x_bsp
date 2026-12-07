# AM335x bare-metal bootloader

`am335x_boot` runs in SRAM at `0x402F0400`. In Release and RelWithDebInfo
it initializes DDR, mounts the FAT partition on microSD, verifies
`APP.BIN` and starts the app at `0x80000000`.

## Build and boot

See the [BSP build guide](../../START_HERE.md). Building any application in
Release produces its own pair of `MLO` and `APP.BIN`. Build
`am335x_boot` directly if you only need the common MLO.

```text
cmake --preset release
cmake --build cmake_build_release --target am335x_boot
```

The standalone image is `cmake_build_release/bootloader/MLO`. For a new
card, see [the Windows preparation guide](../../tools/START_HERE.md).
Place MLO first and APP.BIN second in the root of the prepared FAT32
partition. On the stock BBB with eMMC priority, use S2 (BOOT) while
applying power to boot from microSD. Check UART0 at 115200 8N1 for DDR
initialization, FAT mount, and APP.BIN CRC messages.

The MLO build compiles its FatFs source with `-mno-unaligned-access`.
The bootloader runs with the MMU off, and the first partition's LBA field
in the MBR is not aligned to a 32-bit word.

## Ozone

- **Debug** and `ozone/am335x_boot.jdebug` run the SRAM bootloader with
  symbols and without starting an app from microSD.
- **RelWithDebInfo** and `ozone/am335x_boot_relwithdebinfo.jdebug` debug the
  optimized SD bootloader itself in SRAM.
- Build `am335x_ddr_lab` in **Debug** or **RelWithDebInfo** for the
  destructive DDR calibration test in SRAM. Open the matching Ozone project
  ([Debug](ozone/am335x_ddr_lab_debug.jdebug) or
  [RelWithDebInfo](ozone/am335x_ddr_lab.jdebug)). This target emits only its
  RTT-enabled ELF.

To attach to the core, run `openocd_attach.cmd bootloader` or
`./openocd_attach.sh bootloader`. Use the bootloader ELF while MLO is still
executing in SRAM or the application ELF after the jump to DDR.
Use the argument `ddr_lab` to attach to a running DDR Lab session.
[OpenOCD and GDB quick reference](../../OPENOCD_GDB.md).

![BBB connections](./pictures/connections.jpg)
