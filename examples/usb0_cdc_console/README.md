# USB0 CDC ACM Virtual COM Port (`FreeRTOS` + TinyUSB `0.21.0`) на BeagleBone Black Rev C

Интерактивный пример **USB Device** на порту **USB0** (`mini-B`, `AINTC IRQ 18`) поверх
**FreeRTOS**, вендорного стека **TinyUSB `0.21.0`** (`thirdparty/tinyusb/src`, без правок апстрима)
и собственного C++ адаптера **DCD** (`src/hal/USB/tusb_dcd_am335x.{hpp,cpp}`) при полностью
включённых `MMU`, `I-Cache`, `D-Cache` и `Branch Prediction`.

При подключении разъёма `mini-B` (`USB0`) к ПК плата определяется как стандартный виртуальный
COM-порт (`CDC ACM`, `USB\Class_02&SubClass_02&Prot_00`, `VID:PID = CAFE:4001`) штатным
драйвером Windows 10/11 (`usbser.sys`) и Linux (`/dev/ttyACM0`) без установки сторонних `.inf`
файлов и предоставляет интерактивную CLI-консоль.

Загрузочные и системные логи при этом остаются на `UART0` (и `SEGGER RTT` в `Debug`/`RelWithDebInfo`),
чтобы ни одна ранняя запись инициализации платы не терялась до энумерации USB.

---

## Архитектура задач FreeRTOS

| Задача | Приоритет | Стек (слов) | Ответственность |
|---|---:|---:|---|
| `UsbDev` | `3` | `4096` | Инициализация `tusb_rhport_init(0, &dev_init)` на `USB0` (`IRQ 18`) и цикл обработки событий стека `tud_task()` |
| `CdcCli` | `2` | `2048` | Отслеживание открытия/закрытия терминала хостом (`tud_cdc_connected()`), приём символов из `tud_cdc_read()`, построчный разбор команд и вывод ответов через `tud_cdc_write()` / `tud_cdc_write_flush()`; мигает `USR0` при обмене |
| `Heartbeat` | `1` | `1024` | Индикация жизни планировщика FreeRTOS (мигание `USR1` каждые `500` мс) + периодическая диагностика `USB0 DCD diag` при незавершённой энумерации |

---

## Проверенная связка на стенде

| Компонент | Что использовалось при проверке |
|---|---|
| Плата | BeagleBone Black Rev C (`AM335x`, Cortex-A8, `MMU: ON`, `I-Cache: ON`, `D-Cache: ON`, `Branch Pred: ON`) |
| Питание и развязка | Внешнее питание PowerBank; `USB0` (`mini-B`) и J-Link подключены к ПК через 12 Мбит/с USB-изоляторы (Full-Speed) |
| ОС и USB-стек | FreeRTOS (`configSUPPORT_STATIC_ALLOCATION = 1`) + **TinyUSB `0.21.0`** (`CFG_TUD_ENABLED = 1`, `CFG_TUD_CDC = 1`) |
| DCD-адаптер | `src/hal/USB/tusb_dcd_am335x.cpp` поверх `HAL::USB` (`UsbSubsystem`, `FifoAllocator` 32 КиБ, `UsbIrq` IRQ 18) |
| Идентификация в Windows | `Устройство с последовательным интерфейсом USB (COM7)`, `USB\Class_02&SubClass_02&Prot_00`, драйвер Майкрософт (`Устройство работает нормально`) |
| microSD (`Release`) | Карта `SD16G` (SD 2.0, 1-bit bus, 12 МГц), загрузка `MLO` → `0:/APP.BIN` (`70 300` байт, CRC OK) |

---

## Точки USB0 и раскладка аппаратного FIFO

Контроллер `USB0` работает в Peripheral-режиме (`MODE = 0x180`, `IDDIG_MUX = 1`, `IDDIG = 1`)
с динамическим выделением 32 КиБ FIFO через `HAL::USB::FifoAllocator`:

| Точка | Адрес | Направление | Тип | MaxPacketSize (Full-Speed / High-Speed) | Назначение |
|---|---|---|---|---:|---|
| `EP0` | `0x00` / `0x80` | Двунаправленная | Control | `64 B` / `64 B` | Энумерация, многопакетные дескрипторы (`75 B`), `SET_LINE_CODING` |
| `EP1 IN` | `0x81` | Device → Host | Interrupt | `8 B` / `8 B` | Уведомления CDC ACM (`Notification`) |
| `EP2 OUT` | `0x02` | Host → Device | Bulk | `64 B` / `512 B` | Приём данных от терминала ПК |
| `EP2 IN` | `0x82` | Device → Host | Bulk | `64 B` / `512 B` | Передача данных в терминал ПК |

* Итоговый расход FIFO: **`200 B`** в Full-Speed (`64 + 8 + 64 + 64`) и **`1096 B`** в High-Speed (`64 + 8 + 512 + 512`).
* **Параметры скорости (`AM335X_USB0_HS_NEGOTIATION`):**
  * По умолчанию `AM335X_USB0_HS_NEGOTIATION=OFF` (`HS=0`, **Full-Speed 12 Мбит/с**) — рекомендуется при работе через 12-мегабитные USB-изоляторы (`ADuM3160`/`ADuM4160`), чтобы исключить ложное эхо High-Speed Chirp-K.
  * При прямом подключении `mini-B` к ПК без Full-Speed изолятора можно включить High-Speed (`480 Мбит/с`):
    ```bash
    cmake --preset debug -DAM335X_USB0_HS_NEGOTIATION=ON
    cmake --build --preset usb0-cdc-console-debug
    ```

---

## Сборка и запуск

В `CMakePresets.json` настроены пресеты для всех трёх конфигураций сборки:

```bash
# Debug (-O0 -g3, RTT + UART0, CFG_TUSB_DEBUG=1)
cmake --preset debug
cmake --build --preset usb0-cdc-console-debug

# RelWithDebInfo (-Os -g3, RTT + UART0, CFG_TUSB_DEBUG=0)
cmake --preset relwithdebinfo
cmake --build --preset usb0-cdc-console-relwithdebinfo

# Release (-Os -g0, только UART0 без SEGGER_RTT, образ MLO + APP.BIN для microSD)
cmake --preset release
cmake --build --preset usb0-cdc-console-release
```

### Конфигурации логирования

| Конфигурация | RTT | UART0 (`115200 8N1`) | `CFG_TUSB_DEBUG` | Артефакты / запуск |
|---|:---:|:---:|:---:|---|
| **Debug** | Вкл | Вкл | `1` *(ошибки/предупреждения TinyUSB)* | `examples/usb0_cdc_console/ozone/am335x_usb0_cdc_console.jdebug` |
| **RelWithDebInfo** | Вкл | Вкл | `0` *(выключен)* | `examples/usb0_cdc_console/ozone/am335x_usb0_cdc_console_relwithdebinfo.jdebug` |
| **Release** *(microSD)* | Выкл | Вкл | `0` *(выключен)* | `MLO` + `APP.BIN` (`70 300` байт) |

### Пошаговый запуск и проверка

1. Загрузите прошивку через Ozone (`Debug` / `RelWithDebInfo`) или скопируйте `MLO` и `APP.BIN` (`Release`) на microSD и подайте питание на BeagleBone Black.
2. Подключите кабель `mini-B` (`USB0`) к компьютеру. Через ~0.5 с в логе (`RTT` / `UART0`) появится строка `USB0 mounted (...)`, а в системе — новый виртуальный COM-порт (например, `COM7` в Windows или `/dev/ttyACM0` в Linux).
3. Откройте этот порт в любом терминале (`PuTTY`, `TeraTerm`, `tio`, `minicom`; скорость для USB CDC VCP может быть любой, например `115200 8N1`). После открытия порта плата выведет приветствие и приглашение `>`.

### Команды интерактивной консоли

| Команда | Действие |
|---|---|
| `help` | Вывести список доступных команд |
| `stats` | Показать живую телеметрию `USB0 DCD`: скорость, USB-адрес, счётчики `resets`, `setups`, `xfers`, `errs`, `IRQs` и занятый объём `FIFO` |
| `uptime` | Показать время работы системы в миллисекундах (`HAL::USB::NowMs()`) |
| `led` | Переключить пользовательский светодиод `USR0` |
| *любой другой текст* | Вернуть эхо `Echo: <текст>` |

---

## Проверенные логи с железа

### `RelWithDebInfo` (SEGGER RTT + UART0)

```text
[    0.000]: [I][brd_ini]: === AM335x FreeRTOS application starting ===
[    0.000]: [I][MMU]: === InitMem: MMU & Cache initialization ===
[    0.000]: [I][MMU]: Initializing MMU page tables...
[    0.000]: [I][MMU]: Mapping DDR: 0x80000000 - 0x88000000
[    0.000]: [I][MMU]: Mapping OCMC: 0x40300000 - 0x40400000
[    0.000]: [I][MMU]: Mapping Device: 0x44000000 - 0x80000000
[    0.000]: [I][MMU]: MMU page tables initialized
[    0.000]: [I][MMU]: Enabling MMU...
[    0.000]: [I][MMU]: MMU enabled
[    0.000]: [I][PERF]: Cortex-A8 PMU Hardware initialized
[    0.000]: [I][MMU]: === InitMem complete ===
[    0.000]: [I][MMU]: MMU: ON, I-Cache: ON, D-Cache: ON, Branch Pred: ON
[    0.000]: [I][brd_ini]: Logging ready: RTT=1 UART=1
[    0.000]: [I][usb0_cdc]: AM335x FreeRTOS + TinyUSB 0.21.0 Device (USB0 CDC ACM Console)
[    0.002]: [I][tusb_dcd]: USB0 TinyUSB DCD started (USBSS=4EA2080D WRAP=4EA20800 MODE=180 HS=0)
[    0.010]: [I][usb0_cdc]: TinyUSB Device task running on USB0 (IRQ 18, CDC ACM VCP)
[    0.563]: [I][usb0_cdc]: USB0 mounted (full-speed, addr=51, IRQs=37, FIFO=200B)
[   17.155]: [I][usb0_cdc]: CDC host terminal opened (full-speed, addr=51, IRQs=90, FIFO=200B)
```

### `Release` (загрузка `APP.BIN` с microSD, лог на `UART0` + сессия в `PuTTY` на `COM7`)

Вывод загрузчика и прошивки в `UART0` (`COM5`):

```text
bootloader started...
UART0 initialized...
[    0.045]:    [I][brd_ini]:   DDR initialization successful!
[    0.051]:    [I][main]:      Board initialization succeeded
[    0.056]:    [I][LOG_TEST]:  Outputs RTT=0 UART=1; record 1/2
[    0.073]:    [I][LOG_TEST]:  Outputs RTT=0 UART=1; record 2/2
[    0.079]:    [I][sd_boot]:   Mounting microSD on MMC0
[    0.092]:    [I][sd_disk]:   card: SD 2.0 standard capacity 'SD16G', 3903488 blocks (1906 MiB), 1-bit bus, clock limit 12000000 Hz
[    0.104]:    [I][sd_disk]:   read begin: LBA 0, blocks 1
[    0.110]:    [I][sd_disk]:   read OK: LBA 0
[    0.114]:    [I][sd_disk]:   read begin: LBA 2048, blocks 1
[    0.121]:    [I][sd_disk]:   read OK: LBA 2048
[    0.125]:    [I][sd_boot]:   FAT mounted; opening 0:/APP.BIN
[    0.131]:    [I][sd_disk]:   read begin: LBA 10240, blocks 1
[    0.137]:    [I][sd_disk]:   read OK: LBA 10240
[    0.142]:    [I][sd_disk]:   read begin: LBA 10252, blocks 1
[    0.149]:    [I][sd_disk]:   read OK: LBA 10252
[    0.153]:    [I][sd_boot]:   Loading APP.BIN: 70300 bytes to 0x80000000
[    0.452]:    [I][sd_boot]:   APP.BIN CRC OK; starting application at 0x80000000
[    0.000]:    [I][brd_ini]:   Logging ready: RTT=0 UART=1
[    0.000]:    [I][usb0_cdc]:  AM335x FreeRTOS + TinyUSB 0.21.0 Device (USB0 CDC ACM Console)
[    0.002]:    [I][tusb_dcd]:  USB0 TinyUSB DCD started (USBSS=4EA2080D WRAP=4EA20800 MODE=180 HS=0)
[    0.010]:    [I][usb0_cdc]:  TinyUSB Device task running on USB0 (IRQ 18, CDC ACM VCP)
[    0.512]:    [I][usb0_cdc]:  USB0 mounted (full-speed, addr=55, IRQs=37, FIFO=200B)
[  109.380]:    [I][usb0_cdc]:  CDC host terminal opened (full-speed, addr=55, IRQs=90, FIFO=200B)
```

Диалог в терминале виртуального COM-порта (`COM7`, `PuTTY`):

```text
AM335x BBB TinyUSB 0.21.0 CDC Console
Type 'help' + Enter
> stats
USB0 DCD: full-speed addr=55 resets=2 setups=35 xfers=76 errs=0 IRQs=114 FIFO=200B
> stats
USB0 DCD: full-speed addr=55 resets=2 setups=41 xfers=94 errs=0 IRQs=139 FIFO=200B
> stats
USB0 DCD: full-speed addr=55 resets=2 setups=41 xfers=106 errs=0 IRQs=152 FIFO=200B
```
