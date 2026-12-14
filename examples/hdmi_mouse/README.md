# HDMI Mouse (Шаг 2: HID Report Descriptor + координаты, кнопки, колесо + Hot-Plug)

Пример работает с USB HID-мышью (проверено на Logitech B100 `046D:C077`) на
порту **USB1 Type-A** через **SEGGER RTT**. На этом шаге к стабильному
холодному и горячему переподключению добавлены:

* транспортно-независимый драйвер [`DRIVERS::HID::HidMouse`](../../src/drivers/hid/HidMouse.hpp)
  (готов к переиспользованию поверх будущего HCD и TinyUSB);
* `SET_CONFIGURATION`, чтение и hex-дамп **HID Report Descriptor** (46 байт у B100),
  `SET_IDLE(0)` и опциональный `SET_PROTOCOL(Boot)`;
* опрос Low-Speed `Interrupt IN` (`EP1`, `maxPacket <= 8`) с разбором кнопок
  (`L`/`R`/`M`), относительных смещений `(dx, dy)`, колеса прокрутки (`wh`)
  и накопленной позиции `pos=(x,y)`.

## Параметры CMake

| Параметр | По умолчанию | Назначение |
|---|---|---|
| `AM335X_HDMI_LOG` | `RTT` | Канал вывода: `RTT`, `UART0` или `BOTH` |
| `AM335X_HDMI_MOUSE_RAW` | `ON` | Добавлять сырые байты пакета `raw=...` в строку лога |
| `AM335X_HDMI_MOUSE_BOOT_PROTOCOL` | `OFF` | При `ON` отправляет `SET_PROTOCOL(Boot)` (3 байта без колеса); при `OFF` используется родной Report Protocol (4 байта с колесом на B100) |

## Сборка и запуск

```bash
cmake --preset debug
cmake --build --preset hdmi-mouse-debug
```

Также доступны пресеты `hdmi-mouse-relwithdebinfo` и `hdmi-mouse-release`.

Открой проект Ozone:
* Debug: [`ozone/am335x_hdmi_mouse.jdebug`](ozone/am335x_hdmi_mouse.jdebug)
* RelWithDebInfo: [`ozone/am335x_hdmi_mouse_relwithdebinfo.jdebug`](ozone/am335x_hdmi_mouse_relwithdebinfo.jdebug)

После **Download & Reset** открой **RTT Terminal** (канал 0) и нажми **Go**.

## Что проверить на железе (Logitech B100)

1. При подключении (холодном или горячем) в RTT появляются:
   * `Device descriptor: VID:PID=046D:C077 ...`
   * `Interface 0 alt=0 class=03/01/02 eps=1 [HID Boot Mouse]`
   * `SET_CONFIGURATION(1)`
   * `GET_DESCRIPTOR(Report) interface=0 length=46` и дамп 46 байт Report Descriptor
   * `SET_IDLE(interface=0, 0) OK`
   * `Interrupt IN 0x81 -> local RX EP1, max=4 interval=10 frame(s)`
   * `Session #1 mouse ready (VID:PID=046D:C077) - move, click, or unplug`
2. При движении мышью, кликах ЛКМ/ПКМ/СКМ и вращении колеса идут строки:
   ```text
   [I][mouse]: btn=L-- [L:DOWN] dx=+0 dy=+0 wh=+0 pos=(12,-8) wh_tot=0 raw=01 00 00 00
   [I][mouse]: btn=L-- dx=+5 dy=-3 wh=+0 pos=(17,-11) wh_tot=0 raw=01 05 FD 00
   [I][mouse]: btn=--- [L:UP] dx=+0 dy=+0 wh=+0 pos=(17,-11) wh_tot=0 raw=00 00 00 00
   ```
3. При выдёргивании мыши сессия чисто завершается со статистикой пакетов,
   `VBUS` остаётся включённым, и следующее подключение открывает `Session #2`.
