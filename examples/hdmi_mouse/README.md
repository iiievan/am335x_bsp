# HDMI Mouse (Шаг 1: Hot-Plug / Cold-Plug USB1) на BeagleBone Black Rev C

Базовый пример для пошаговой отладки USB-мыши (например, Logitech B100
`046D:C077`) на порту **USB1 Type-A** через **SEGGER RTT**. На первом шаге
экран HDMI не требуется: пример проверяет стабильность холодного и горячего
подключения/отключения, чтение Device Descriptor и разбор Configuration
Descriptor без сброса питания `VBUS` между обычными переподключениями.

## Сборка и запуск

1. Настрой и собери цель `am335x_hdmi_mouse` в **AM335x Debug**:
   ```bash
   cmake --preset debug
   cmake --build --preset hdmi-mouse-debug
   ```
   Канал лога задаётся общим параметром `AM335X_HDMI_LOG` (`RTT`, `UART0` или `BOTH`,
   по умолчанию `RTT`).
2. Открой проект Ozone [`ozone/am335x_hdmi_mouse.jdebug`](ozone/am335x_hdmi_mouse.jdebug),
   нажми **Download & Reset**, открой **RTT Terminal** (канал 0) и нажми **Go**.

## Что проверять на железе (Logitech B100)

1. **Холодное подключение (cold-plug):** воткни мышь в `USB1 Type-A` до запуска
   прошивки. В RTT должны появиться:
   * `USB1 Host session started (... HSENABLE=0)`
   * `VBUS valid, DRVVBUS=1; waiting for USB device`
   * `Device attached, reset complete, low-speed`
   * `Device descriptor: VID:PID=046D:C077 ...`
   * `Configuration: ...` и строка `Interface 0 ... class=03/01/02 ... [HID Boot Mouse]`
     вместе с `Endpoint 0x81 (Interrupt IN) maxPacket=4 bInterval=10`
   * `Session #1 online (VID:PID=046D:C077) - unplug to test hot-disconnect`
2. **Горячее отключение (hot-unplug):** выдерни мышь из порта. В RTT сразу
   появятся:
   * `USB1 device disconnected (IRQ1=... DEVCTL=19 ... DRVVBUS=1)`
   * `Session #1 ended after ... ms (disconnected)`
   * `USB1 ready for next hot-plug (VBUS remains ON)`
3. **Многократное горячее переподключение:** воткни и выдерни мышь 3–5 раз подряд
   (в том числе быстро и с паузами). Номер сессии должен расти (`Session #2`,
   `Session #3`...), адрес EP0 каждый раз сбрасываться в `0` после `ResetBus()`,
   а `VBUS` оставаться стабильно включённым без `VBUS_ERROR`.

## Что дальше

После подтверждения стабильного hot-plug/cold-plug в RTT:
1. Добавить `SET_CONFIGURATION`, `SET_IDLE(0)` / `SET_PROTOCOL(0)` и опрос
   Low-Speed `Interrupt IN` (поддержка `Speed::kLow` в `ConfigureInterruptIn`
   уже добавлена) для вывода координат `(dx, dy)` и кнопок в RTT.
2. Подключить `StartHdmiDisplay` и вывести курсор с экранными кнопками на HDMI.
3. Перенести USB1 на прерывания `AINTC` (`IRQ 19`) и подключить собственный HCD
   под TinyUSB.
