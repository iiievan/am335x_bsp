# USB0 Mass Storage (`microSD` на `MMC0`, FreeRTOS + TinyUSB `0.21.0`) на BeagleBone Black Rev C

Пример **USB Mass Storage Class (Bulk-Only Transport)** на порту **USB0** (`mini-B`, `AINTC IRQ 18`)
поверх **FreeRTOS**, вендорного стека **TinyUSB `0.21.0`** (`thirdparty/tinyusb/src`, без правок
апстрима), собственного C++ адаптера **DCD** (`src/hal/USB/tusb_dcd_am335x.{hpp,cpp}`) и блочного
драйвера microSD **`HAL::MMCSD::Card`** (`MMC0`) при полностью включённых `MMU`, `I-Cache`,
`D-Cache` и `Branch Prediction`.

При подключении кабеля `mini-B` (`USB0`) к ПК вставленная в слот `MMC0` карта microSD через ~4 секунды
появляется в проводнике как стандартное USB-хранилище (`AM335x BBB microSD MSC USB Device`) со всеми
разделами (например, `BOOT` и `DATA`) — можно читать, записывать и удалять файлы (`MLO`, `APP.BIN` и др.)
без вынимания карты из платы.

---

## Архитектура задач FreeRTOS

| Задача | Приоритет | Стек (слов) | Ответственность |
|---|---:|---:|---|
| `UsbMsc` | `3` | `4096` | Инициализация `MMC0` и `HAL::MMCSD::Card` (`4-bit @ 25 МГц` с автоматическим откатом на `1-bit @ 12 МГц`), запуск `tusb_rhport_init(0, &dev_init)` на `USB0` (`IRQ 18`) и цикл `tud_task()` с обработкой SCSI-коллбэков (`READ10`, `WRITE10`, `INQUIRY`, `TEST_UNIT_READY`, `READ_CAPACITY_10`, `START_STOP_UNIT`, `SYNCHRONIZE_CACHE(10)`) |
| `Monitor` | `1` | `1024` | Индикация жизни планировщика FreeRTOS (мигание `USR1` каждые `500` мс) и вывод статистики блочного обмена (`rd`, `wr`, `err`, `IRQs`, `xfers`) при изменении счётчиков; `USR0` переключается при каждом обмене с картой |

---

## Проверенная связка на стенде

| Компонент | Что использовалось при проверке |
|---|---|
| Плата | BeagleBone Black Rev C (`AM335x`, Cortex-A8, `MMU: ON`, `I-Cache: ON`, `D-Cache: ON`, `Branch Pred: ON`) |
| Питание и развязка | Внешнее питание PowerBank; `USB0` (`mini-B`) и J-Link подключены к ПК через 12 Мбит/с USB-изоляторы (Full-Speed) |
| ОС и USB-стек | FreeRTOS (`configSUPPORT_STATIC_ALLOCATION = 1`) + **TinyUSB `0.21.0`** (`CFG_TUD_ENABLED = 1`, `CFG_TUD_MSC = 1`, `CFG_TUD_MSC_EP_BUFSIZE = 4096`) |
| DCD-адаптер | `src/hal/USB/tusb_dcd_am335x.cpp` поверх `HAL::USB` (`UsbSubsystem`, `FifoAllocator` 32 КиБ, `UsbIrq` IRQ 18, корректная обработка SCSI `STALL`/`CLEAR_STALL`) |
| Накопитель | microSD `SD16G` (SD 2.0 SDSC, `3 903 488` блоков по `512 B` = `1906 MiB`, разделы `BOOT` и `DATA`), работа на шине `4-bit @ 25 МГц` |
| Идентификация в Windows | `AM335x BBB microSD MSC USB Device` (штатный драйвер USBSTOR), монтирование разделов `BOOT (D:)` и `DATA (E:)`, чтение/запись/удаление `MLO` (`53 КБ`) и `APP.BIN` (`79 КБ`) |
| microSD (`Release`) | Самозагрузка образа `MLO` → `0:/APP.BIN` (`80 108` байт, CRC OK), записанного на карту через этот же USB MSC драйвер |

---

## Точки USB0, буферизация и раскладка аппаратного FIFO

Контроллер `USB0` работает в Peripheral-режиме (`MODE = 0x180`, `IDDIG_MUX = 1`, `IDDIG = 1`)
с динамическим выделением из 32 КиБ FIFO через `HAL::USB::FifoAllocator`:

| Точка | Адрес | Направление | Тип | MaxPacketSize (Full-Speed / High-Speed) | Назначение |
|---|---|---|---|---:|---|
| `EP0` | `0x00` / `0x80` | Двунаправленная | Control | `64 B` / `64 B` | Энумерация, `GET_MAX_LUN`, `BULK_ONLY_RESET`, `CLEAR_FEATURE(ENDPOINT_HALT)` |
| `EP1 OUT` | `0x01` | Host → Device | Bulk | `64 B` / `512 B` | Приём команд SCSI (`CBW`) и данных `WRITE10` |
| `EP1 IN` | `0x81` | Device → Host | Bulk | `64 B` / `512 B` | Передача данных `READ10` и статусов SCSI (`CSW`) |

* Итоговый расход аппаратного FIFO: **`192 B`** в Full-Speed (`64 + 64 + 64`) и **`1088 B`** в High-Speed (`64 + 512 + 512`).
* **Размер SCSI-буфера:** `CFG_TUD_MSC_EP_BUFSIZE = 4096` байт (`8` секторов по `512 B`), благодаря чему `HAL::MMCSD::Card` автоматически использует многоблочные команды `CMD18` / `CMD25`.
* **Опции CMake:**
  * `AM335X_USB0_HS_NEGOTIATION` (по умолчанию `OFF` -> Full-Speed `12 Мбит/с` под USB-изолятор; при прямом кабеле к ПК можно включить `ON` -> High-Speed `480 Мбит/с`).
  * `AM335X_USB0_MSC_READ_ONLY` (по умолчанию `OFF` -> чтение и запись; при `ON` том отдаётся хосту только на чтение).

---

## Сборка и запуск

В `CMakePresets.json` настроены пресеты для всех трёх конфигураций сборки:

```bash
# Debug (-O0 -g3, RTT + UART0, CFG_TUSB_DEBUG=1)
cmake --preset debug
cmake --build --preset usb0-msc-sd-debug

# RelWithDebInfo (-Os -g3, RTT + UART0, CFG_TUSB_DEBUG=0)
cmake --preset relwithdebinfo
cmake --build --preset usb0-msc-sd-relwithdebinfo

# Release (-Os -g0, только UART0 без SEGGER_RTT, образ MLO + APP.BIN для microSD)
cmake --preset release
cmake --build --preset usb0-msc-sd-release
```

### Конфигурации логирования и артефакты

| Конфигурация | RTT | UART0 (`115200 8N1`) | `CFG_TUSB_DEBUG` | Артефакты / запуск |
|---|:---:|:---:|:---:|---|
| **Debug** | Вкл | Вкл | `1` *(ошибки/предупреждения TinyUSB)* | `examples/usb0_msc_sd/ozone/am335x_usb0_msc_sd.jdebug` |
| **RelWithDebInfo** | Вкл | Вкл | `0` *(выключен)* | `examples/usb0_msc_sd/ozone/am335x_usb0_msc_sd_relwithdebinfo.jdebug` |
| **Release** *(microSD)* | Выкл | Вкл | `0` *(выключен)* | `MLO` + `APP.BIN` (`80 108` байт) |

### Пошаговый запуск и безопасная работа с томом

1. Вставьте карту microSD в слот `MMC0` BeagleBone Black.
2. Загрузите прошивку через Ozone (`Debug` / `RelWithDebInfo`) или с microSD (`Release`, удерживая кнопку `BOOT`/`S2` при подаче питания, если на встроенной eMMC остаётся штатный Linux).
3. Подключите кабель `mini-B` (`USB0`) к компьютеру. Через ~0.6 с контроллер смонтируется (`USB0 MSC mounted`), а через ~3–4 с Windows откроет разделы карты в проводнике.
4. Перед отключением кабеля или перезагрузкой платы выполните **«Безопасное извлечение устройства»** в ОС — прошивка обработает SCSI `START_STOP_UNIT` (`Host safely ejected microSD`), чтобы кэш ФС на стороне ПК гарантированно сбросился на карту.

> **Важно про замену `APP.BIN`:** если переписать `APP.BIN` на microSD образом другой прошивки без поддержки MSC, после следующей перезагрузки USB-диск исчезнет (останется новая прошивка). Сценарий сервисного обновления без потери доступа к накопителю запланирован на следующих шагах (композит `CDC + MSC` и/или работа со встроенной `eMMC` на `MMC1`).

---

## Проверенные логи с железа

### `Release` (самозагрузка `MLO` + `APP.BIN` с microSD, записанных через USB MSC; лог на `UART0`)

```text
bootloader started...
UART0 initialized...
[    0.045]:    [I][brd_ini]:   DDR initialization successful!
[    0.051]:    [I][main]:      Board initialization succeeded
[    0.057]:    [I][LOG_TEST]:  Outputs RTT=0 UART=1; record 1/2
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
[    0.153]:    [I][sd_boot]:   Loading APP.BIN: 80108 bytes to 0x80000000
[    0.494]:    [I][sd_boot]:   APP.BIN CRC OK; starting application at 0x80000000
[    0.000]:    [I][brd_ini]:   Logging ready: RTT=0 UART=1
[    0.000]:    [I][usb0_msc]:  AM335x FreeRTOS + TinyUSB 0.21.0 Device (USB0 microSD Mass Storage)
[    0.005]:    [I][usb0_msc]:  microSD ready: SD 2.0 SDSC 'SD16G', 3903488 blocks (1906 MiB), 4-bit @ 25 MHz, mode=READ/WRITE
[    0.018]:    [I][tusb_dcd]:  USB0 TinyUSB DCD started (USBSS=4EA2080D WRAP=4EA20800 MODE=180 HS=0)
[    0.026]:    [I][usb0_msc]:  TinyUSB MSC task running on USB0 (IRQ 18, EP buf=4096B)
[    0.651]:    [I][usb0_msc]:  USB0 MSC mounted (full-speed, addr=61, IRQs=46, FIFO=192B)
[    2.034]:    [I][usb0_msc]:  MSC stats: rd=1212 blks wr=0 blks err=0 (IRQs=10058 xfers=501)
[    4.042]:    [I][usb0_msc]:  MSC stats: rd=1218 blks wr=0 blks err=0 (IRQs=10122 xfers=523)
[   18.050]:    [I][usb0_msc]:  MSC stats: rd=1508 blks wr=0 blks err=0 (IRQs=12734 xfers=869)
```

### `RelWithDebInfo` (JTAG / SEGGER RTT + UART0, повторная проверка после удаления файлов в `Release`)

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
[    0.000]: [I][usb0_msc]: AM335x FreeRTOS + TinyUSB 0.21.0 Device (USB0 microSD Mass Storage)
[    0.270]: [I][usb0_msc]: microSD ready: SD 2.0 SDSC 'SD16G', 3903488 blocks (1906 MiB), 4-bit @ 25 MHz, mode=READ/WRITE
[    0.283]: [I][tusb_dcd]: USB0 TinyUSB DCD started (USBSS=4EA2080D WRAP=4EA20800 MODE=180 HS=0)
[    0.291]: [I][usb0_msc]: TinyUSB MSC task running on USB0 (IRQ 18, EP buf=4096B)
[    0.864]: [I][usb0_msc]: USB0 MSC mounted (full-speed, addr=63, IRQs=47, FIFO=192B)
[    2.299]: [I][usb0_msc]: MSC stats: rd=1217 blks wr=0 blks err=0 (IRQs=10122 xfers=526)
[    4.307]: [I][usb0_msc]: MSC stats: rd=1223 blks wr=0 blks err=0 (IRQs=10186 xfers=548)
```

## 2026-12-16 — separate MSC-only bulk diagnosis

The same write stall occurs with CDC+MSC (EP03/83) and with this MSC-only
example (EP01/81), even after the independent Cortex-A8 context overlay.
USB Reset and re-enumeration recur about every 20–22 s. MMCSD reports no
errors; successful storage operations and the RTOS monitor keep progressing
between resets. CDC, eMMC and the FreeRTOS port are not changed here.

Build the target `am335x_usb0_msc_sd` in Release. Initially preserve Full-Speed,
the 4096-byte MSC buffer, single buffering, PIO, and 4-bit SD at 25 MHz.
This is a diagnostic overlay, not a protocol fix.

- `AM335X_USB0_MSC_TRACE=ON` (default): record metadata only.
- `AM335X_USB0_MSC_BUFFER_SIZE=4096` (baseline). Use 512 only in a subsequent
  separate experiment if needed; allowed sizes 512, 1024, 2048, 4096, 8192, 16384.
- `AM335X_USB0_HS_NEGOTIATION=OFF`.
- `AM335X_USB0_MSC_READ_ONLY=ON` for an initial read-only check; RW needs OFF.
  Read-only does not protect the Windows host from a defective USB driver.
  Use a designated test host (previous BSODs on a work PC), a backup/spare SD
  and no valuable files; stop after the first fault. Do not deliberately
  reproduce BSODs on the work PC.

The trace hooks in the shared DCD, TinyUSB usbd.c and msc_device.c are
compiled out for other examples. Only this example includes the recorder.
No USB payload, filename, file data, or memory dump is logged.

A 48-entry transaction-level ring records metadata in RAM. The existing
16-entry PIO trace is directed to EP1 rather than EP3 for this target.
The monitor captures the first in-flight command after WRITE10 with no
transaction or sampled PIO progress for >=2.5 seconds, even if both DCD
slots are inactive. It also captures the first subsequent USB reset after
WRITE10, at the RESET IRQ before software clears EP slots. Hardware registers
may already have been reset by the USB core. The snapshot includes raw
and enabled IRQ masks, RX/TX CSR, count, active flags, data progress, and
recent PIO history. An unread pending snapshot is never overwritten.
Initial enumeration resets and normal idle awaiting a CBW are not stalls.
The monitor prints a bounded snapshot outside the IRQ guard, never from ISR.
It may perturb timing once a fault has already been detected.

Return the complete log from `MSC-only trace=1` to `END SNAPSHOT`, including
any BUS_RESET snapshot. Parameters a/b/c/d are hexadecimal:

| Event | a | b | c | d |
| --- | --- | --- | --- | --- |
| CBW | SCSI opcode | CBW tag | expected bytes | LBA for READ/WRITE10 |
| ARM / ARM_BUSY / ARM_FAIL | requested bytes | USBD EP flags | in_isr | 0 |
| DCD_DONE / QUEUE / QUEUE_FAIL | completed bytes | result | in_isr | 0 |
| DEQUEUE | completed bytes | result | USBD EP flags | driver index |
| CLASS | BOT stage | result | completed bytes | data bytes processed before event |
| IO_BEGIN | LBA | offset | requested bytes | tag |
| IO_END | LBA | signed callback result, two's complement | prior processed bytes | tag |
| CSW_ARM / CSW_DONE | tag | residue | status | processed data bytes |
| BOT_RESET / CLEAR_HALT | prior BOT stage | tag | processed bytes | total bytes |
| BAD_CBW | signature | actual CBW bytes | 0 | 0 |
| CLASS_ERROR | result | completed bytes | tag | prior stage |
| BUS_RESET | IRQ0 status | IRQ1 status | last tag | active command |

BOT stages: CMD=0, DATA=1, STATUS=2, STATUS_SENT=3, NEED_RESET=4.
QUEUE is an enqueue attempt; QUEUE_FAIL explicitly reports rejection.
DCD_DONE is the DCD completion event, DEQUEUE shows receipt by the USB task;
CLASS proves delivery to MSC, and CSW_DONE proves class completion, not any
higher-level host filesystem flush. Compare the sequence numbers and tag.

Host-side regression script: `bash tests/usb/run_dcd_rx_test.sh`. This exercises
8 MiB FS RX in the register mock, 8 MiB each READ/WRITE through the actual
TinyUSB MSC class with fake storage, composite CDC enumeration, and EP1
recorder snapshots including pre-software-reset data. The actual physical
bus, Windows driver behavior and target ARM execution are not simulated.

The host syntax check of the changed files uses native GCC with the
FreeRTOS configuration. An ARM toolchain and clang-format executable were
not available in this environment; the target build and real transfer
remain to be verified. Shared thirdparty files retain upstream formatting.
