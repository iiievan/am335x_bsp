# HDMI Mouse + TinyUSB (`FreeRTOS`) на BeagleBone Black Rev C

Интерактивный пример на **FreeRTOS + TinyUSB `0.21.0`**, объединяющий вывод **HDMI**
(`TDA19988` + `LCDC` в `RGB565` при включённом `D-Cache`), хост **USB1** поверх собственного
C++ адаптера `HCD` (`src/hal/USB/tusb_hcd_am335x.cpp`, аппаратные прерывания `AINTC IRQ 19`)
и графический интерфейс «Beagle Paint» (`MouseUi` + дублирующий экранный лог `ScreenLogSink`).

По функциональности интерфейса пример полностью повторяет bare-metal
[`examples/hdmi_mouse`](../hdmi_mouse/README.md), но переводит USB-стек на **TinyUSB `0.21.0`**
с поддержкой **USB-хабов** (`CFG_TUH_HUB = 1`), **HID-мышей** (включая колесо в Report Protocol)
и сенсорной панели **`MPI7002`** (`0483:5750`) через межзадачную очередь FreeRTOS.

---

## Архитектура задач FreeRTOS

| Задача | Приоритет | Стек (слов) | Ответственность |
|---|---:|---:|---|
| `UsbHost` | `3` | `4096` | Инициализация `tusb_rhport_init(1, &host_init)` на `USB1` (`IRQ 19`), цикл `tuh_task_ext(20, false)` + `TinyUsbHost::ServicePort(PortId::kUsb1)` (холодное подключение, восстановление VBUS / `HOSTMODE`), приём HID-отчётов в `tuh_hid_report_received_cb()` и отправка `UiEvent` в очередь `g_ui_queue` |
| `HdmiUi` | `2` | `4096` | Подъём HDMI (`TDA19988` + `LCDC`), отрисовка `MouseUi`, обработка событий из `g_ui_queue`, обновление `ScreenLogSink` и очистка кэша `cp15_D_cache_clean_buff()` для фреймбуфера; при отсутствии HDMI-панели автоматически продолжает работу в headless-режиме (`RTT`/`UART0`) |
| `Heartbeat` | `1` | `1024` | Индикация жизни планировщика FreeRTOS (мигание `USR1` с периодом `500` мс) |

---

## Проверенная связка на стенде

| Компонент | Что использовалось при проверке |
|---|---|
| Плата | BeagleBone Black Rev C (`AM335x`, Cortex-A8, `MMU: ON`, `I-Cache: ON`, `D-Cache: ON`, `Branch Pred: ON`) |
| ОС и USB-стек | FreeRTOS (`configSUPPORT_STATIC_ALLOCATION = 1`, фикс `INTC_THRESHOLD = 0xFF`) + вендорный **TinyUSB `0.21.0`** (`thirdparty/tinyusb/src`, без правок апстрима) |
| HCD-адаптер | `src/hal/USB/tusb_hcd_am335x.cpp` поверх `HAL::USB` (`UsbSubsystem`, `FifoAllocator` 32 КиБ, `Endpoint`, `UsbIrq` IRQ 19) |
| Дисплей | HDMI-панель `MPI7002` (`1024×600`, `60.04 Гц`, PCLK `49 МГц`, `RGB565`) |
| USB-мышь | Logitech B100 (`VID:PID = 046D:C077`, Low-Speed, `HID_PROTOCOL_REPORT`, 4-байтный отчёт с колесом, 46-байтный Report Descriptor, `IRQs = 60`, `FIFO = 72B`) |
| microSD (`Release`) | Карта `SD16G`, загрузка `MLO` → `0:/APP.BIN` (`121 576` байт, CRC OK) |

---

## Сборка и запуск

В `CMakePresets.json` настроены готовые пресеты для всех трёх конфигураций:

```bash
# Debug (-O0 -g3, RTT + UART0, CFG_TUSB_DEBUG=1)
cmake --preset debug
cmake --build --preset hdmi-mouse-tinyusb-debug

# RelWithDebInfo (-Os -g3, RTT + UART0, CFG_TUSB_DEBUG=0)
cmake --preset relwithdebinfo
cmake --build --preset hdmi-mouse-tinyusb-relwithdebinfo

# Release (-Os -g0, только UART0 без SEGGER_RTT, образ MLO + APP.BIN для microSD)
cmake --preset release
cmake --build --preset hdmi-mouse-tinyusb-release
```

### Отладка через J-Link и Ozone

* **Debug:** `examples/hdmi_mouse_tinyusb/ozone/am335x_hdmi_mouse_tinyusb.jdebug`
* **RelWithDebInfo:** `examples/hdmi_mouse_tinyusb/ozone/am335x_hdmi_mouse_tinyusb_relwithdebinfo.jdebug`

### Конфигурации логирования

| Конфигурация | RTT | UART0 (`115200 8N1`) | `CFG_TUSB_DEBUG` | Бейдж на экране |
|---|:---:|:---:|:---:|---|
| **Debug** | Вкл | Вкл | `1` *(ошибки/предупреждения TinyUSB)* | `FR+TUSB DBG` |
| **RelWithDebInfo** | Вкл | Вкл | `0` *(выключен)* | `FR+TUSB RWDI` |
| **Release** *(microSD)* | Выкл | Вкл | `0` *(выключен)* | `FR+TUSB REL` |

---

## Ожидаемый вывод при запуске (`Release`, UART0)

```text
[    0.000]:    [I][brd_ini]:   Logging ready: RTT=0 UART=1
[    0.000]:    [I][fr_usb]:    AM335x FreeRTOS + TinyUSB 0.21.0 Host + HDMI UI (FR+TUSB REL)
[    0.118]:    [I][fr_usb]:    TDA19988 ID=0x0331, initial CEC ENAMODS=0x40
[    0.235]:    [I][fr_usb]:    HPD=1 RX_SENSE=1
...
[    0.737]:    [I][fr_usb]:    LCDC EOF0, pixel clock 49000000 Hz
[    0.963]:    [I][tusb_hcd]:  USB1 TinyUSB HCD started (USBSS=4EA2080D WRAP=4EA20800 MODE=080 HS=0)
[    0.971]:    [I][fr_usb]:    TinyUSB Host task running on USB1 (IRQ 19, HUB+HID enabled)
[    0.994]:    [I][fr_usb]:    FreeRTOS HDMI UI active at 1024x600
[    1.019]:    [I][tusb_hcd]:  USB1 VBUS valid, DRVVBUS=1
[    2.693]:    [I][fr_usb]:    HID[1:0] Mouse mounted (VID:PID=046D:C077 mode=REPORT desc=46B)
[    2.701]:    [I][fr_usb]:    TinyUSB device mounted: daddr=1 VID:PID=046D:C077 speed=1 (IRQs=60 FIFO=72B)
```

Если на холодном старте контроллер MUSB застрянет в `DEVCTL=0x39` (`HOSTMODE=0`) или
просядет `VBUS`, `TinyUsbHost::ServicePort()` автоматически перезапустит сессию USB1
и смонтирует устройство без вмешательства пользователя.
