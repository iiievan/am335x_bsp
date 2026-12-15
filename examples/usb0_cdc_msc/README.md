# USB0 Composite `CDC + MSC` (`FreeRTOS` + TinyUSB `0.21.0`) на BeagleBone Black Rev C

Композитное USB-устройство на порту **USB0** (`mini-B`, `IRQ 18`), объединяющее на одном кабеле:
* **CDC ACM Virtual COM Port** (интерактивная консоль управления, `EP1 IN 0x81`, `EP2 OUT/IN 0x02/0x82`);
* **Mass Storage Class (microSD на `MMC0`)** (`EP3 OUT/IN 0x03/0x83`, `CFG_TUD_MSC_EP_BUFSIZE = 4096`).

Оба класса работают одновременно поверх собственного C++ адаптера **DCD**
(`src/hal/USB/tusb_dcd_am335x.cpp`) и защищены общим мьютексом арбитража тома FreeRTOS (`g_sd_mutex`).

* **VID:PID:** `CAFE:4003` (IAD Composite — Windows автоматически загружает `usbccgp.sys` + `usbser.sys` + `USBSTOR`).
* **Расход аппаратного FIFO:** `328 B` в Full-Speed (`64 + 8 + 64 + 64 + 64 + 64`) или `2120 B` в High-Speed (`64 + 8 + 512×4`).
* **Команды CDC-консоли:** `help`, `stats`, `sd`, `eject`, `attach`, `ro`, `rw`, `led`, `uptime`, `reboot` / `reboot cold`.

## Сборка

```bash
cmake --preset debug          && cmake --build --preset usb0-cdc-msc-debug
cmake --preset relwithdebinfo && cmake --build --preset usb0-cdc-msc-relwithdebinfo
cmake --preset release        && cmake --build --preset usb0-cdc-msc-release
```
