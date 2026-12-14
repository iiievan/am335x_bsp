# USB0 CDC ACM Virtual COM Port (`FreeRTOS` + TinyUSB `0.21.0`)

Пример **USB Device** на порту **USB0** (`mini-B`, `IRQ 18`) BeagleBone Black Rev C поверх
собственного C++ адаптера `DCD` (`src/hal/USB/tusb_dcd_am335x.cpp`) и стека **TinyUSB `0.21.0`**.

При подключении кабеля `mini-B` к ПК плата определяется как стандартный виртуальный COM-порт
(`BeagleBone Black CDC VCP`, `VID:PID = CAFE:4001`, High-Speed `480 Мбит/с` или Full-Speed)
без установки сторонних драйверов в Windows 10/11 и Linux (`/dev/ttyACM0`).

## Команды интерактивной консоли

Открой появившийся COM-порт в любом терминале (PuTTY / tio / TeraTerm) и набери:
* `help` — список команд;
* `stats` — телеметрия `USB0 DCD` (скорость, адрес, число сбросов, SETUP-пакетов, прерываний `IRQ 18`, занятый `FIFO`);
* `uptime` — время работы платы в миллисекундах;
* `led` — переключение светодиода `USR0`;
* любой другой текст — эхо обратно в терминал.

## Сборка

```bash
cmake --preset debug          && cmake --build --preset usb0-cdc-console-debug
cmake --preset relwithdebinfo && cmake --build --preset usb0-cdc-console-relwithdebinfo
cmake --preset release        && cmake --build --preset usb0-cdc-console-release
```
