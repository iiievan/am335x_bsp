# USB0 Composite `CDC + Dual-LUN MSC` (`microSD` + защищённая `eMMC`, FreeRTOS + TinyUSB `0.21.0`) на BeagleBone Black Rev C

> По умолчанию USB0 CDC+MSC подключается только при внешних 5 В на BBB. С USB-питанием без ACPWR интерфейс остаётся отключённым. [Проверка, готовые образы и отключение этой опции](../../USB0_POWER_RU.md).

Композитное USB-устройство на порту **USB0** (`mini-B`, `AINTC IRQ 18`), объединяющее на одном кабеле:
* **CDC ACM Virtual COM Port** — интерактивная консоль управления накопителями (`EP1 IN 0x81`, `EP2 OUT/IN 0x02/0x82`, кольцевые буферы `1024 B` = `2 × HS MPS`);
* **Mass Storage Class (Bulk-Only Transport, `2 LUN`)** на паре `EP3 OUT/IN 0x03/0x83` (`CFG_TUD_MSC_EP_BUFSIZE = 4096`):
  * **`LUN 0` — microSD (`MMC0`)**: инициализируется при старте (`4-bit @ 25 МГц` с откатом на `1-bit @ 12 МГц`) и сразу монтируется хосту;
  * **`LUN 1` — встроенная eMMC (`MMC1`)**: управляется **строго через CDC-консоль**; при старте не опрашивается, отключена (`EJECTED`) и защищена от записи (`READ-ONLY`).

* **VID:PID:** `CAFE:4003` (IAD Composite — Windows автоматически загружает `usbccgp.sys` + `usbser.sys` + `USBSTOR` с двумя логическими устройствами: `AM335x BBB microSD MSC USB Device` и `AM335x BBB eMMC MSC USB Device`).
* **Скорость по умолчанию:** `AM335X_USB0_HIGH_SPEED = OFF` (Full-Speed, 12 Мбит/с). Для разрешения High-Speed (480 Мбит/с) задайте `ON` в CMake Cache.
* **Арбитраж доступа:** каждый накопитель защищён собственным мьютексом FreeRTOS (`g_sd_mutex` и `g_emmc_mutex`), так что операции с `MMC1` и команды в CDC-консоли не блокируют обмен с `MMC0`.

---

## Защита встроенной eMMC (`LUN 1`)

Чтобы исключить случайную порчу распаянной eMMC (или системного Linux на ней) со стороны ОС или пользователя — в том числе при всплывающем окне Windows «Отформатировать диск», — для `LUN 1` действует многоступенчатая защита:

1. **После старта и при каждом переподключении USB0:** `MMC1` не инициализируется, `LUN 1` находится в состоянии **`EJECTED` + `READ-ONLY`** (`TEST_UNIT_READY` и `READ_CAPACITY_10` возвращают `NOT_READY 0x3A/0x00`). Windows видит пустой съёмный слот («Нет носителя») и не трогает разделы `ext4`.
2. **Блокировка загрузки со стороны хоста:** команда `START_STOP_UNIT(load_eject=1, start=1)` для `LUN 1` отклоняется прошивкой — подключить eMMC может только оператор через CDC-консоль.
3. **Подключение всегда в `READ-ONLY`:** команда **`emmc attach`** инициализирует `MMC1` (`8-bit → 4-bit → 1-bit` SDR, `24 МГц` от `96 МГц`) и экспортирует `LUN 1` строго с флагом защиты от записи (`MODE_SENSE_6 WP=1`, любые `WRITE10` возвращают `DATA_PROTECT 0x27/0x00`).
4. **Явная разблокировка записи:** голая команда `emmc rw` ничего не меняет и выводит предупреждение; запись открывается только когда `LUN 1` уже подключён и введена явная команда **`emmc rw confirm`** (с кратким переподключением `LUN 1` на `1200 мс` + `UNIT_ATTENTION`, чтобы Windows сбросила кэшированный флаг `WP=1`).
5. **Автоматический возврат защиты:** `emmc eject`, безопасное извлечение `LUN 1` в ОС, отключение кабеля USB (`tud_umount_cb`) и `reboot` немедленно отсоединяют `LUN 1` и сбрасывают режим обратно в **`READ-ONLY`**.

---

## Команды CDC-консоли

Подключайтесь к появившемуся виртуальному COM-порту (PuTTY, Tera Term, `tio`, `minicom`).

| Команда | Назначение |
|---|---|
| `help` | Список команд |
| `stats` | Счётчики `USB0 DCD` + статистика `LUN0 (microSD)` и `LUN1 (eMMC)` |
| `sd` / `sd status` | Информация о карте microSD на `MMC0` и состоянии `LUN0` |
| `eject` / `attach` | Отсоединить / подключить `LUN0 microSD` (алиасы: `sd eject`, `sd attach`) |
| `ro` / `rw` | Переключить защиту записи `LUN0 microSD` (алиасы: `sd ro`, `sd rw`) |
| `emmc` / `emmc status` | Состояние `LUN1 eMMC` (`EXT_CSD rev`, сектора, МиБ, ширина шины, режим, счётчики) |
| `emmc probe` | Инициализировать `MMC1` и показать параметры eMMC **без** подключения `LUN1` к хосту |
| `emmc attach` | Подключить `LUN1 eMMC` к хосту в режиме **`READ-ONLY`** |
| `emmc ro` | Вернуть `LUN1 eMMC` в режим **`READ-ONLY`** (с перемонтированием, если подключена) |
| `emmc rw confirm` | Разблокировать **`READ/WRITE`** на уже подключённой `LUN1 eMMC` *(требует предварительного `emmc attach`)* |
| `emmc eject` | Отсоединить `LUN1 eMMC` и сбросить режим обратно в **`READ-ONLY`** |
| `part list <sd\|emmc>` | Показать таблицу разделов MBR / признак GPT, типы, размеры, ФС и метки |
| `part bbb <sd\|emmc> confirm` | Фирменная разметка BBB (аналог `tools/prepare_sd_card.py`): очистка LBA `0..2047` + хвоста GPT, `p1 = 128 МиБ` Active FAT32 `BOOT` (`1024 B` кластер), `p2 = остаток` exFAT `DATA` |
| `part single <sd\|emmc> <fat16\|fat32\|exfat> [label] confirm` | Один MBR-раздел на весь диск + форматирование |
| `part custom <sd\|emmc> <mb1> [mb2] [mb3] [mb4\|*] confirm` | Произвольная нарезка 1..4 первичных MBR-разделов (`*` — остаток диска) |
| `part type <sd\|emmc> <1..4> <fat16\|fat32\|exfat\|linux\|hex> [boot\|noboot] confirm` | Сменить тип раздела в MBR и/или флаг активности `0x80` |
| `part wipe <sd\|emmc> confirm` | Обнулить LBA `0..2047` (MBR, первичный GPT, сырые ROM SPL-слоты `0x20000..0x60000`) и последние 33 сектора (резервный GPT) |
| `mkfs <sd\|emmc> <1..4> <fat16\|fat32\|exfat> [label] confirm` | Отформатировать один существующий MBR-раздел без изменения остальных |
| `trace` | Вывести в `RTT`/`UART0` кольцевой журнал последних 32 событий CDC/MSC и регистры `EP2`/`EP3` |
| `led` | Переключить `USR0` |
| `uptime` | Время работы платы в миллисекундах |
| `debug` / `jtag` / `reboot debug` | Записать одноразовый маркер в `RTC_SCRATCH0/1` и выполнить тёплый сброс в режим готовности `MLO` под J-Link / Ozone (`WDT1 OFF`, `DDR` не тронут, `'C'` в `UART0`, без нажатия `S2`) |
| `reboot` / `reboot cold` | Отсоединить `LUN0`/`LUN1` и USB0, затем выполнить тёплый / холодный сброс AM335x |

### Типовой сценарий работы с eMMC

```text
> emmc                # проверка: NOT PROBED | state=EJECTED | mode=READ-ONLY
> emmc attach         # инициализация MMC1 (8-bit SDR @ 24 MHz), монтаж LUN1 как READ-ONLY
> emmc rw confirm     # (только если действительно нужна запись) разблокировка READ/WRITE
> emmc ro             # возврат защиты от записи (например, перед снятием бэкапа)
> emmc eject          # (после завершения работы) отключение и автовозврат в READ-ONLY
```

---

## Полевая разметка и форматирование (`part` / `mkfs`)

Консоль CDC содержит встроенную утилиту разметки MBR и форматирования **FAT16 / FAT32 / exFAT** на базе `FatFs R0.16` (`src/DiskTools.{hpp,cpp}`, `src/cdc_msc_ffconf.h`) — можно подготовить чистую или Linux-карту (microSD или встроенную eMMC) прямо с платы без ПК-утилит.

### Совместимость с `tools/prepare_sd_card.py` (`part bbb`)

Команда **`part bbb <sd|emmc> confirm`** (алиас `part prepare`) в точности воспроизводит схему из `tools/prepare_sd_card.{py,sh,cmd}`:
1. Обнуляет первые `2048` секторов (`1 МиБ`, включая MBR, первичный GPT и старые сырые слоты ROM SPL/MLO по адресам `0x20000`/`0x40000`/`0x60000`) и последние `33` сектора (резервный заголовок GPT).
2. Создаёт таблицу MBR с ненулевым `DiskID` и двумя первичными разделами:
   * **`p1`**: активный (`0x80`), тип `0x0C` (`FAT32 LBA`), старт `LBA 2048` (`1 МиБ`), размер `262 144` секторов (`128 МиБ`), 2 таблицы FAT, размер кластера **`1024 B`** (`-s 2`), метка **`BOOT`** (в корневом каталоге, VBR и резервном VBR);
   * **`p2`**: неактивный (`0x00`), тип `0x07` (`exFAT/IFS`), старт `LBA 264 192` (`129 МиБ`), весь остаток диска, ФС **exFAT**, метка **`DATA`**.
3. Монтирует оба новых тома через `FatFs`, проверяет метки и выводит сводку.

### Блокировки безопасности

* **Только на отмонтированном LUN:** любая команда записи (`part bbb`, `part single`, `part custom`, `part type`, `part wipe`, `mkfs`) отклоняется, пока соответствующий накопитель подключён к ПК (`ATTACHED`). Сначала выполните безопасное извлечение в ОС и `sd eject` / `emmc eject`.
* **Dry-run по умолчанию:** запуск любой разрушительной команды без слова **`confirm`** в конце ничего не пишет на носитель, а выводит план действий.
* **Загрузка без зажатой кнопки `S2`:** после `part wipe emmc confirm` или `part bbb emmc confirm` на eMMC стираются старые Linux `MLO`/`u-boot.img` в области `0..1 МиБ`, поэтому при старте без `S2` ROM-загрузчик AM335x проверяет `MMC1`, не находит там `MLO` и автоматически грузит `MLO` + `APP.BIN` с `MMC0` (microSD).

```text
# Пример: подготовка eMMC (или чистой microSD) по схеме prepare_sd_card.py
> part list emmc            # осмотр текущей разметки (read-only)
> emmc eject                # убедиться, что LUN1 отсоединён от ПК
> part bbb emmc             # dry-run без записи
> part bbb emmc confirm     # разметка + форматирование BOOT (FAT32) и DATA (exFAT)
> emmc attach               # монтаж на ПК в RO (или + 'emmc rw confirm' для копирования файлов)
```

---

## Точки USB0 и аппаратный FIFO

| Точка | Адрес | Направление | Тип | MaxPacketSize (FS / HS) | Назначение |
|---|---|---|---|---:|---|
| `EP0` | `0x00` / `0x80` | Двунаправленная | Control | `64 B` / `64 B` | Энумерация, `GET_MAX_LUN` (`1` → 2 LUN), CDC/MSC control |
| `EP1 IN` | `0x81` | Device → Host | Interrupt | `8 B` / `8 B` | Уведомления CDC ACM |
| `EP2 OUT / IN` | `0x02` / `0x82` | Host ↔ Device | Bulk | `64 B` / `512 B` | Поток терминала CDC-консоли (`1024 B` RX/TX FIFO) |
| `EP3 OUT / IN` | `0x03` / `0x83` | Host ↔ Device | Bulk | `64 B` / `512 B` | SCSI `CBW` / `DATA` / `CSW` для `LUN 0` и `LUN 1` |

* Расход аппаратного FIFO: **`328 B`** в Full-Speed и **`2120 B`** в High-Speed (с выравниванием по размеру буфера из 32 КиБ FIFO).
* Проверка тактирования `usb_clk` выполняется автоматически при каждом `BUS_RESET` (см. [`tests/usb/USB_CLOCK_CHECK.md`](../../tests/usb/USB_CLOCK_CHECK.md)).
* В `src/hal/USB/tusb_dcd_am335x.cpp` добавлено состояние `Ep0DevState::kStatusOut` (исключающее обгон `STATUS OUT` ранним `SETUP` на High-Speed), а синхронный лог открытия точек убран за `AM335X_DCD_VERBOSE_OPEN`, чтобы `SET_CONFIGURATION` не задерживался на polling-`UART0`.

---

## Сборка и запуск

```bash
# Debug (-O0 -g3, RTT + UART0, CFG_TUSB_DEBUG=1 в RTT)
cmake --preset debug
cmake --build --preset usb0-cdc-msc-debug

# RelWithDebInfo (-Os -g3, RTT + UART0, CFG_TUSB_DEBUG=0)
cmake --preset relwithdebinfo
cmake --build --preset usb0-cdc-msc-relwithdebinfo

# Release (-Os -g0, только UART0 без SEGGER_RTT, MLO + APP.BIN = 118 344 байт для microSD)
cmake --preset release -DAM335X_USB0_HIGH_SPEED=ON
cmake --build --preset usb0-cdc-msc-release
```

Для стабильной работы на `1000 МГц` + USB0 + MMC0/MMC1 используйте внешнее питание `5 В`. Переключать `AM335X_USB0_HIGH_SPEED` (`ON` ↔ `OFF`) в VS Code можно через `Ctrl+Shift+P` → **`CMake: Edit CMake Cache (UI)`** → **Save**.

---

## Результаты аппаратных испытаний (18 декабря 2026)

Стенд: BeagleBone Black Rev C (`AM3358 @ 1000 МГц`, `VDD_MPU = 1325 мВ`, внешнее питание 5 В), `USB0 High-Speed` (`480 Мбит/с`, `FIFO = 2120 B`), `LUN0` — microSD `SD16G` (`4-bit @ 25 МГц`, `3 903 488` блоков), `LUN1` — встроенная eMMC (`EXT_CSD rev=8`, `8-bit @ 24 МГц`, `7 471 104` блоков = `3648 MiB`). В каждом прогоне проверялись:
1. Открытие `CDC`-консоли (`COM8`), переходы `emmc probe` → `emmc attach` (`RO`) → `emmc rw confirm` (`RW`) → `emmc ro` (`RO`) → `emmc eject`;
2. Полный дамп всей eMMC (`3,56 ГиБ`) в `.vhdx` через Rufus (`2 920 448 КБ` во всех трёх конфигурациях);
3. Запись `~1,3 ГиБ` музыки на `LUN0` (`DATA`, exFAT) с параллельными запросами `stats`/`uptime`/`led` по `COM8` (и фоновым доступом ОС к `LUN1` в `RO`);
4. Безопасное извлечение, холодное переподключение/перезагрузка и полная рекурсивная сверка `SHA256`.

| Конфигурация | Загрузка / лог | Дамп eMMC `8-bit` (`3,56 ГиБ`) | Запись microSD (`LUN0`) | Холодное чтение SD S2 (`SHA256`) | Итог (`err`, сбросы, целостность) |
|---|---|---|---|---|---|
| **Debug `HS=1`** | J-Link / RTT + UART0 | `~9,66 МБ/с` (`~6,6 мин`), `7 474 931` бл. | `2 738 698` бл., `~1,13 МБ/с`, `max_write=193 мс` | `3 283 721` бл., `~2,98 МБ/с` | `err=0`, `reset=1`, `0` MISMATCH, `10,43M` + `3,34M` IRQ |
| **RelWithDebInfo `HS=1`** | J-Link / RTT + UART0 | **`~10,76 МБ/с`** (`~5,9 мин`), `7 475 544` бл. | `~1,18 МБ/с` *(параллельно с `LUN1`)*, `max_write=194 мс` | `3 283 828` бл., `~3,04 МБ/с` | `err=0`, `reset=1`, `0` MISMATCH |
| **Release `HS=1`** | microSD `MLO` → `APP.BIN` (`118 344 B`, CRC OK) / UART0 | **`~10,75 МБ/с`** (`~5,9 мин`), `7 476 529` бл. | `2 695 512` бл., `~1,14 МБ/с`, `max_write=190 мс` | `3 283 704` бл., `~3,03 МБ/с` | `err=0`, `reset=1`, `0` MISMATCH, `10,36M` + `3,34M` IRQ |

* **Побайтовая идентичность образов eMMC:** при монтировании `.vhdx` в режиме `ReadOnly` хэш `SHA256` сырых `3 825 205 248` байт (`7 471 104` секторов) полностью совпал между `Debug` и `RelWithDebInfo`:
  `9C1D02C1A7F672946B53CF3D83E5EFE2A277CCDFD6309734433A32454A6804A4` (`IDENTICAL : True`).
* **Тепловой режим (теплограмма в `Release` на `uptime ~1694 с` ≈ 28 мин непрерывной работы):** при температуре окружающей среды `22,1 °C` максимальная температура платы (район `AM3358` / `TPS65217` / `DDR3`, без радиатора) составила **`51,4 °C`**.

### Проверка побайтового SHA256 виртуального диска внутри `.vhdx` (PowerShell от администратора)

Сами контейнеры `.vhdx` содержат случайные GUID в заголовке, поэтому сравнивать нужно сырое содержимое смонтированного диска:

```powershell
function Get-VhdxContentSha256([string]$Path) {
    $full = (Resolve-Path $Path).Path
    $img = Mount-DiskImage -ImagePath $full -Access ReadOnly -NoDriveLetter -PassThru
    try {
        $disk = $img | Get-Disk
        $size = [int64]$disk.Size
        $sha  = [System.Security.Cryptography.SHA256]::Create()
        $fs   = [System.IO.File]::OpenRead("\\.\PhysicalDrive$($disk.Number)")
        try {
            $buf = New-Object byte[] (1MB)
            $rem = $size
            while ($rem -gt 0) {
                $toRead = if ($rem -lt $buf.Length) { [int]$rem } else { $buf.Length }
                $n = $fs.Read($buf, 0, $toRead)
                if ($n -le 0) { throw "Unexpected EOF (remaining $rem bytes)" }
                [void]$sha.TransformBlock($buf, 0, $n, $null, 0)
                $rem -= $n
            }
            [void]$sha.TransformFinalBlock($buf, 0, 0)
            [BitConverter]::ToString($sha.Hash).Replace('-', '')
        } finally {
            $fs.Close()
            $sha.Dispose()
        }
    } finally {
        Dismount-DiskImage -ImagePath $full | Out-Null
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
