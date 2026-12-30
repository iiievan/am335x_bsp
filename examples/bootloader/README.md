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
[OpenOCD and GDB quick reference](../../docs/OPENOCD_GDB.md).

![BBB connections](./pictures/connections.jpg)

## Dual-media boot (`MMC1` eMMC + `MMC0` microSD)

`startup.s` preserves the TI ROM `Booting Parameters Structure` pointer (`r0`)
across BSS initialization into `am335x_rom_boot_params_ptr`. `MLO` reads
`Current Booting Device` (`offset +8`: `0x08` = `MMC0` microSD, `0x09` = `MMC1`
eMMC) before copying the vector table and loads `APP.BIN` from the same
controller that booted `MLO`, automatically falling back to the second MMC
controller if needed. This enables fully standalone booting from onboard eMMC
even with the microSD slot empty.

## JTAG Debug Park (`CCCC` without pressing `S2`)

Before touching `DPLL_DDR`, `EMIF0`, `VTP`, or enabling IRQs, `MLO` disables
`WDT1` (TRM §20.4.3.8) and checks two triggers:

1. **One-shot `RTC_SCRATCH0/1` handoff (`0x4A544147` / `~0x4A544147`):** armed
   by the `debug` / `jtag` command in the `usb0_cdc_msc` CDC console prior to a
   Warm Reset (`PRM_RSTCTRL.RST_GLOBAL_WARM_SW`). Immediately cleared on entry
   so the next reset boots normally.
2. **UART0 break window (`AM335X_BOOT_UART_BREAK_MS`, default `350 ms`):**
   pressing `d`, `c`, or `Ctrl+C` on `UART0` (`115200 8N1`) during startup also
   parks `MLO` in SRAM (useful when recovering a broken `APP.BIN` under a
   Replicape cape that blocks `S2`).

While parked in SRAM, `MLO` keeps `WDT1` disabled, leaves DDR3 uninitialized
for `tools/AM335x_DDR_Init.jlinkscript`, prints `'C'` every ~1 s on `UART0`,
toggles `USR0..USR3` in an alternating pattern, and accepts `'r'` on `UART0` to
issue a Warm Reset back into normal boot.
