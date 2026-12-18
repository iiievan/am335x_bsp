# USB0 Mass Storage (`microSD` на `MMC0`, FreeRTOS + TinyUSB `0.21.0`) на BeagleBone Black Rev C

Пример **USB Mass Storage Class (Bulk-Only Transport)** на порту **USB0** (`mini-B`, `AINTC IRQ 18`) поверх **FreeRTOS**, вендорного стека **TinyUSB `0.21.0`** (`thirdparty/tinyusb/src`, с локальными хуками `usb_clk` и `MSC_TRACE`), собственного C++ адаптера **DCD** (`src/hal/USB/tusb_dcd_am335x.{hpp,cpp}`) и блочного драйвера microSD **`HAL::MMCSD::Card`** (`MMC0`) при включённых `MMU`, `I-Cache`, `D-Cache` и `Branch Prediction`.

При подключении кабеля `mini-B` (`USB0`) к ПК вставленная в слот `MMC0` карта microSD появляется как стандартное USB-хранилище (`AM335x BBB microSD MSC USB Device`) со всеми разделами (например, `BOOT` и `DATA`) — файлы (`MLO`, `APP.BIN` и др.) читаются и записываются без вынимания карты из платы.

---

## Архитектура задач FreeRTOS

| Задача | Приоритет | Стек (слов) | Ответственность |
|---|---:|---:|---|
| `UsbMsc` | `3` | `4096` | Инициализация `MMC0` и `HAL::MMCSD::Card` (`4-bit @ 25 МГц` с откатом на `1-bit @ 12 МГц`), запуск `tusb_rhport_init(0, &dev_init)` на `USB0` (`IRQ 18`) и цикл `tud_task()` с обработкой SCSI (`READ10`, `WRITE10`, `INQUIRY`, `TEST_UNIT_READY`, `READ_CAPACITY_10`, `START_STOP_UNIT`, `SYNCHRONIZE_CACHE(10)`) |
| `Monitor` | `1` | `1024` | Индикация жизни планировщика (`USR1` каждые `500` мс), контроль повторных сбросов/отключений USB. При `AM335X_USB0_MSC_TRACE=ON` дополнительно запускает `am335x_msc_trace_monitor()` и печатает статистику блоков каждые `2` с при изменениях. `USR0` переключается на каждом обмене с картой |

---

## Точки USB0 и аппаратный FIFO

Контроллер `USB0` работает в Peripheral-режиме (`MODE = 0x180`, `IDDIG_MUX = 1`, `IDDIG = 1`). `HAL::USB::FifoAllocator` выделяет память из 32 КиБ FIFO с естественным выравниванием по размеру буфера:

| Точка | Адрес | Направление | Тип | MaxPacketSize (FS / HS) | Смещение FIFO (FS / HS) | Назначение |
|---|---|---|---|---:|---:|---|
| `EP0` | `0x00` / `0x80` | Двунаправленная | Control | `64 B` / `64 B` | `+0x0000` | Энумерация, `GET_MAX_LUN`, `BULK_ONLY_RESET`, `CLEAR_FEATURE(ENDPOINT_HALT)` |
| `EP1 OUT` | `0x01` | Host → Device | Bulk | `64 B` / `512 B` | `+0x0040` / `+0x0200` | Команды SCSI (`CBW`) и данные `WRITE10` |
| `EP1 IN` | `0x81` | Device → Host | Bulk | `64 B` / `512 B` | `+0x0080` / `+0x0400` | Данные `READ10` и статусы SCSI (`CSW`) |

* Суммарно занято буферами (включая `EP0`, без учёта зазоров выравнивания): **`192 B`** в Full-Speed и **`1088 B`** в High-Speed.
* Размер SCSI-буфера по умолчанию: `CFG_TUD_MSC_EP_BUFSIZE = 4096` байт (`8` секторов по `512 B`, многоблочные `CMD18` / `CMD25`).

---

## Опции CMake

| Опция | Где объявлена | По умолчанию | Назначение |
|---|---|---:|---|
| `AM335X_USB0_HS_NEGOTIATION` | `examples/CMakeLists.txt` | `ON` | Единая опция для всех примеров `usb0_*`: `ON` — разрешает High-Speed `480 Мбит/с`, `OFF` — принудительный Full-Speed `12 Мбит/с` |
| `AM335X_USB0_MSC_READ_ONLY` | `examples/usb0_msc_sd/CMakeLists.txt` | `OFF` | `ON` переводит том в режим только для чтения |
| `AM335X_USB0_MSC_TRACE` | `examples/usb0_msc_sd/CMakeLists.txt` | `ON` / `OFF`* | Включает расширенный старт DCD, периодическую статистику и чёрный ящик `msc_trace` (48 событий MSC + 16 PIO; конечная точка задаётся `AM335X_MSC_TRACE_EP`, по умолчанию `1`) |
| `AM335X_USB0_MSC_BUFFER_SIZE` | `examples/usb0_msc_sd/CMakeLists.txt` | `4096` | Размер SCSI-чанка (`512`, `1024`, `2048`, `4096`, `8192` или `16384`) |
| `AM335X_SD_BOOT_TRACE` | `examples/bootloader/CMakeLists.txt` | `OFF` | Включает две тестовые строки UART и первые четыре чтения секторов в `MLO` |

*\*Для чистой боевой сборки `Release` передавайте `-DAM335X_USB0_MSC_TRACE=OFF -DAM335X_SD_BOOT_TRACE=OFF`.*

В VS Code (CMake Tools) переключение `AM335X_USB0_HS_NEGOTIATION` для активного пресета выполняется через `Ctrl+Shift+P` → **`CMake: Edit CMake Cache (UI)`** → **Save**.

---

## Сборка, конфигурации и запуск

```bash
# Debug (-O0 -g3, RTT + UART0, CFG_TUSB_DEBUG=1)
cmake --preset debug
cmake --build --preset usb0-msc-sd-debug

# RelWithDebInfo (-Os -g3, RTT + UART0, CFG_TUSB_DEBUG=0)
cmake --preset relwithdebinfo
cmake --build --preset usb0-msc-sd-relwithdebinfo

# Release (-Os -g0, только UART0 без SEGGER_RTT, MLO + APP.BIN для microSD)
cmake --preset release -DAM335X_USB0_HS_NEGOTIATION=ON -DAM335X_USB0_MSC_TRACE=OFF -DAM335X_SD_BOOT_TRACE=OFF
cmake --build --preset usb0-msc-sd-release
```

| Конфигурация | RTT | UART0 (`115200 8N1`) | `CFG_TUSB_DEBUG` | Артефакты / запуск |
|---|:---:|:---:|:---:|---|
| **Debug** | Вкл | Вкл | `1` | `examples/usb0_msc_sd/ozone/am335x_usb0_msc_sd.jdebug` |
| **RelWithDebInfo** | Вкл | Вкл | `0` | `examples/usb0_msc_sd/ozone/am335x_usb0_msc_sd_relwithdebinfo.jdebug` или `MLO` + `APP.BIN` |
| **Release** | Выкл | Вкл | `0` | `MLO` + `APP.BIN` для microSD |

> **Почему `APP.BIN` ~95 КБ, а линкер показывает ~1.2 МБ:** в `APP.BIN` попадают только загружаемые секции (`.text`, `.rodata`, `.data`, `.init_array`). Остальной объём в отчёте линкера (`examples/freertos/am335x_freertos.ld`) — это `NOLOAD`-области в DDR (`.bss` включая кучу FreeRTOS `heap_4` `512 КБ`, `.heap` `512 КБ` для newlib и стеки режимов ARM), которые `objcopy` не записывает в бинарник.

### Требования к питанию и порядок работы

1. Для стабильной работы AM335x на `1000 МГц` + DDR3 + microSD + USB0 используйте **внешнее питание `5 В`** (при работе от одного USB-порта ПК просаживался даже штатный Debian). В логе PMIC при внешнем питании ожидаются `STATUS=0C` / `8C` (`ACPWR + USBPWR`), `DCDC2=11(1325mV)` и `PPATH=3F(IUSB=1800mA)`.
2. Вставьте microSD в слот `MMC0`, запустите прошивку через Ozone (`Debug`/`RelWithDebInfo`) или с microSD (`Release`, удерживая `S2` при старте, если на eMMC остаётся Linux).
3. Подключите `USB0` (`mini-B`) к ПК. В логе появятся строка `usb_clk` и `USB0 MSC mounted (...)`.
4. Перед отключением кабеля или перезагрузкой выполните **«Безопасное извлечение устройства»** в ОС (`Host safely ejected microSD`), чтобы кэш файловой системы ПК сбросился на карту.

---

## Проверка тактирования (`usb_clk`)

При каждом `BUS_RESET` в контексте задачи TinyUSB проверяется конфигурация `DPLL_CORE` и `DPLL_PER` (включая `DPLL_SSC_EN = 0`) относительно профиля BBB OPP100 (подробнее в [`tests/usb/USB_CLOCK_CHECK.md`](../../tests/usb/USB_CLOCK_CHECK.md)):

```text
USB0 high-speed OK kHz: L3S=100000 M4/5/6=200000/250000/500000 PHY=960000 SD=4
```

Эта проверка активна независимо от `AM335X_USB0_MSC_TRACE`.

---

## Ключевые исправления (декабрь 2026)

| Узел | Было | Стало |
|---|---|---|
| `DPLL_CORE` (`DdrClocks.hpp`, `BootInit.cpp`) | `M/N = 500/23`, `M4 = 0x10` (16 dec) → `L3F = 62,5 МГц`, **`L3S = 31,25 МГц`** | `M/N = 1000/23`, `M4/5/6 = 10/8/4` dec → `L3F = 200 МГц`, **`L3S = 100 МГц`** (AM335x TRM Table 8-22) |
| `DPLL_PER` (`DdrClocks.hpp`, `BootInit.cpp`) | `DPLL_SD_DIV = 0` (`RESERVED`) | `DPLL_SD_DIV = 4` (`CLKSEL_DPLL_PERIPH = 0x0403C017`) |
| PMIC `TPS65217C` (`src/drivers/pmic/Tps65217.{hpp,cpp}`, `FreeRtosInit.cpp`) | Без настройки: `VDD_MPU = 1,10 В` при `1 ГГц`, `IUSB = 500 мА`, зарядник включён | До `InitMpuPll()`: `CHG_EN = 0`, `IUSB = 1800 мА`, `DCDC2 = 1325 мВ` (`Level-2` пароль) |
| `USB0_PHY` (`src/hal/USB/UsbSubsystem.cpp`) | Charger Detection активен (`chgdet_dis = 0`) | `chgdet_dis = 1`, `cdet_extctl = 1`, сняты принудительные биты `DP/DM` |
| `FifoAllocator` (`src/hal/USB/FifoAllocator.cpp`) | Упаковка без выравнивания | Выравнивание по размеру буфера (`EP01 +0x0200`, `EP81 +0x0400` на HS) |
| DCD и FreeRTOS (`tusb_dcd_am335x.cpp`, `port.c`, `exceptionhandlers.s`) | Смешение вложенного `INTC_THRESHOLD`, без сохранения полных `D0–D31` | Корректное сохранение `D0–D31`/`FPSCR`, восстановление `CPSR.I`, явный `W0C` для `RXPKTRDY` и обработка `CLEAR_HALT` |

---

## Полная матрица аппаратных прогонов (16–17 декабря 2026)

Стенд: BeagleBone Black Rev C, внешнее питание 5 В (PowerBank), microSD `SD16G` (`4-bit @ 25 МГц`, `3 903 488` блоков = `1906 MiB`), `CFG_TUD_MSC_EP_BUFSIZE = 4096`. Прогоны `Debug` и `RelWithDebInfo` (как HS, так и FS) выполнялись при **полной гальванической USB-развязке** обоих каналов (`J-Link` и `USB0`).

| Конфигурация | Журнал | Запись, блоков (~ГиБ) | Холодное чтение S2, блоков (~ГиБ) | Ориентировочная скорость (запись / чтение, PIO) | IRQ (запись / чтение) | `err` / сбросы / `SHA256` |
|---|---|---:|---:|---|---:|---|
| **Release `HS=1`** | `USB0_bulk_write_HS.txt` | `2 710 764` (`~1,29`) | `27 357` *(попутно)* | `~1,3–1,5 МБ/с` / — | `2,79M` *(общий)* | `err=0`, `0` сбросов при копировании, одиночный MP3 `7,69 МБ` = `True` |
| **Release `FS=0`** | `USB0_bulk_write_FS.txt` | `2 722 850` (`~1,30`) | `2 810` *(попутно)* | `~710 КБ/с` / — | `21,85M` *(общий)* | `err=0`, `1` `suspend` при `DEVCTL=91` (`VBUS` просел `11b→10b`) с восстановлением |
| **Debug `HS=1`** | `USB0_bulk_write_HS_Debug_SHA256.txt` | `2 770 188` (`~1,32`) | `639 324` (`~0,30`*) | `~1,34` / `~2,92 МБ/с` | `3,47M` *(общий)* | `err=0`, `0` сбросов, пустой вывод `MISMATCH` |
| **RelWithDebInfo `HS=1`** | `USB0_bulk_write_HS_RelWithDebInfo_SHA256.txt` | `2 770 102` (`~1,32`) | `3 283 688` (`~1,57`) | `~1,15` / `~3,02 МБ/с` | `2,91M` / `3,34M` | `err=0`, `0` сбросов, пустой вывод `MISMATCH` |
| **Debug `FS=0`** | `USB0_bulk_write_FS_Debug_SHA256.txt` | `2 755 764` (`~1,31`) | `3 283 697` (`~1,57`) | `~515,5` / `~666,7 КБ/с` | `22,22M` / `26,33M` | `err=0`, `0` сбросов после монтажа, пустой вывод `MISMATCH` |
| **RelWithDebInfo `FS=0`** | `USB0_bulk_write_FS_RelWithDebInfo_SHA256.txt` | `2 730 634` (`~1,30`) | `3 283 709` (`~1,57`) | `~508,0` / `~668,7 КБ/с` | `22,55M` / `26,33M` | `err=0`, `0` сбросов после монтажа, пустой вывод `MISMATCH` |

*\*В `Debug HS` сверка SHA256 запускалась без переподключения диска, поэтому часть данных Windows отдала из RAM-кэша; в `RelWithDebInfo HS`, `Debug FS` и `RelWithDebInfo FS` выполнялся отдельный холодный сеанс чтения (`wr=0`, ~`3,28M` секторов = ~`1,57 ГиБ`).*

---

## Проверка целостности (SHA256)

Обязательно выполните **безопасное извлечение** и переподключите диск (или перезагрузите плату), чтобы Windows не читала данные из собственного RAM-кэша:

```powershell
# Один файл
(Get-FileHash "$env:USERPROFILE\Music\file.mp3").Hash -eq (Get-FileHash "E:\file.mp3").Hash

# Вся папка рекурсивно (пустой вывод = все совпали)
$src = "$env:USERPROFILE\Music"
$dst = "E:\"
Get-ChildItem $dst -File -Recurse | ForEach-Object {
    $rel = $_.FullName.Substring($dst.Length)
    $s = Join-Path $src $rel
    if ((Test-Path $s) -and (Get-FileHash $s).Hash -ne (Get-FileHash $_.FullName).Hash) {
        "MISMATCH: $rel"
    }
}
```

---

## Хост-тесты (без платы)

```bash
bash tests/usb/run_dcd_rx_test.sh
bash tests/log/run_host_tests.sh
bash tests/log/check_boot_layout.sh
```

`run_dcd_rx_test.sh` покрывает `DCD RX` (`-O0`/`-Os`, FS/HS), `MSC BOT` (`512`/`4096`), `tusb_dcd_test`, проверку `UsbClockCheck` (включая `DPLL_SSC_EN`) и сценарии `MSC EP1 trace=0/1`.

---

## Диагностика

При повторении сбоя пересоберите с `-DAM335X_USB0_MSC_TRACE=ON` (при необходимости также `-DAM335X_SD_BOOT_TRACE=ON` с пересборкой `MLO`). В дампе `msc_trace` проверяйте `EP1 TXCSR/RXCSR`, `DEVCTL`, `PHY ... RXT2`, `active` и предшествующие события `CLEAR_HALT`/`BUS_RESET`. Для испытаний записи используйте карту с резервной копией.
