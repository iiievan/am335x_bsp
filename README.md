# AM335x BSP для BeagleBone Black Rev C

Проект содержит bare-metal BSP на C++ для AM335x, инструменты для работы с ним
и примеры, которые можно собрать и запустить на плате.

| Каталог | Что внутри |
|---|---|
| [`src/`](src/) | Типизированные [регистры SoC](src/regs/), [HAL и код платы](src/hal/), [драйверы внешних устройств](src/drivers/), [стартовый код](src/startup/) и [логирование](src/log/README.md) |
| [`examples/`](examples/) | Загрузчик, примеры периферии и FreeRTOS. README каждого примера описывает подключение, сборку, запуск и ожидаемый результат |
| [`tools/`](tools/) | Инициализация DDR для J-Link, упаковка образов, подготовка microSD, конфигурации OpenOCD и скрипты для регистров и пинов |

## Инициализация примеров

Общие профили находятся в [examples/common/board_init](examples/common/board_init/).

| Профиль | Примеры | Память и старт |
|---|---|---|
| Boot | Bootloader, DDR Lab | Старт из SRAM и инициализация DDR |
| FreeRTOS | FreeRTOS | Векторы и обработчики FreeRTOS, MMU и кэш |
| Baremetal | EDMA, UART CLI, UART DMA, SD Blocks, SD FatFs | MMU и кэш, выбранная примером периферия |
| PIO | I²C EEPROM, HDMI Bars, USB1 Device Info | Старт с готовой DDR. I²C EEPROM запускается без MMU, HDMI включает MMU с выключенным D-cache для LCDC DMA, USB включает MMU и D-cache для DDR |

## Инструменты

- **Сборка** — [Arm GNU Toolchain 14.3.Rel1](https://developer.arm.com/downloads/-/arm-gnu-toolchain-downloads)
  для `arm-none-eabi`, CMake 3.24+, Ninja и CMake Tools в VS Code. Для
  упаковки образов microSD нужен Python 3.8+.
- **Загрузка и отладка через JTAG** — пакет SEGGER **J-Link 8.32** и
  **Ozone 3.38g** по заметкам стенда. [Профили Ozone](examples/OZONE.md).
- **Подключение к уже запущенной прошивке** — [xPack OpenOCD 0.12.0-7](https://github.com/xpack-dev-tools/openocd-xpack/releases/tag/v0.12.0-7)
  и `arm-none-eabi-gdb`. [Инструкция по подключению](docs/OPENOCD_GDB.md).

## Сначала конфигурация, затем пример

1. В VS Code выполни **CMake: Select Configure Preset** и выбери
   **AM335x Debug**, **AM335x Release** или **AM335x RelWithDebInfo**.
2. Для ручного выбора примера оставь **Build Preset → [Default]**.
   После **CMake: Configure** выбери цель через **CMake: Set Build Target**,
   например `am335x_usb1_device_info`, и нажми **Build**.
3. Открой README выбранного примера по ссылке ниже. Там расписано, куда
   положить файлы, какой проект Ozone открыть и что увидеть в журнале.

Три configure-пресета включают примеры и RTT, который требуется
`am335x_usb1_device_info` и ряду других целей. Если после обновления цель
отсутствует в списке, выполни **CMake: Delete Cache and Reconfigure**,
затем заново открой список целей.

Для USB1 Device Info доступны и готовые пары пресетов.

| Конфигурация | Настройка | Сборка USB1 Device Info |
|---|---|---|
| Debug | `cmake --preset debug` | `cmake --build --preset usb1-device-info-debug` |
| Release | `cmake --preset release` | `cmake --build --preset usb1-device-info-release` |
| RelWithDebInfo | `cmake --preset relwithdebinfo` | `cmake --build --preset usb1-device-info-relwithdebinfo` |

## Три сборки и четыре способа работы

| Способ | Артефакты и запуск |
|---|---|
| **Debug через JTAG** | `-O0 -g3`, ELF в `cmake_build_debug/<пример>/`. В Ozone выбери **Download & Reset**. Проект вызывает [`AM335x_DDR_Init.jlinkscript`](tools/AM335x_DDR_Init.jlinkscript), который инициализирует DDR до загрузки туда ELF. |
| **Release с microSD** | `-Os -g0`. В `cmake_build_release/<пример>/` лежат `MLO` и `APP.BIN`. Boot ROM запускает MLO в SRAM, а MLO инициализирует DDR, проверяет CRC и запускает приложение с `0x80000000`. |
| **RelWithDebInfo** | Та же оптимизация `-Os` и символы `-g3`. В `cmake_build_relwithdebinfo/<пример>/` лежат `MLO`, `APP.BIN` и ELF с символами. Подходит, когда проблема проявляется только при оптимизации. Можно загружать ELF через Ozone или запускать пару файлов с microSD. |
| **OpenOCD + GDB после загрузки** | Используй `MLO`, `APP.BIN` и ELF **из одной сборки RelWithDebInfo**. `examples/<пример>/openocd/sd_attach.cfg` подключает OpenOCD к плате и останавливает уже работающее ядро. В GDB загружаются символы этого ELF, чтобы определить текущие PC, функцию и строку исходника и продолжить отладку с места останова. |

Подключение через OpenOCD — способ работы с готовым образом RelWithDebInfo.
Например, для USB1 запусти `openocd_attach.cmd usb1_device_info` в Windows
или `./openocd_attach.sh usb1_device_info` в Git Bash/Linux. Открой ELF
этого примера в GDB и подключись командой `target remote 127.0.0.1:3333`.
Для выхода введи `detach`, затем `quit`.
[Подробная инструкция](docs/OPENOCD_GDB.md).

Таблица описывает приложения в DDR. Цели `am335x_boot` и
`am335x_ddr_lab` выполняются из SRAM.
[Подробнее о загрузчике и DDR Lab](examples/bootloader/README.md).

## Примеры

| README | Цель CMake | Что проверяет |
|---|---|---|
| [Загрузчик и DDR Lab](examples/bootloader/README.md) | `am335x_boot`, `am335x_ddr_lab` | Загрузка с microSD, инициализация и калибровка DDR |
| [EDMA](examples/edma_test/README.md) | `am335x_edma_test` | EDMA и QDMA |
| [FreeRTOS](examples/freertos/README.md) | `am335x_freertos` | Запуск FreeRTOS и задачи |
| [HDMI Bars](examples/hdmi_bars/README.md) | `am335x_hdmi_bars` | Цветовые полосы и чтение EDID |
| [HDMI Touch](examples/hdmi_touch/README.md) | `am335x_hdmi_touch` | Перекрестие и кольцо давления на LCD по координатам USB-тача |
| [I²C EEPROM](examples/i2c_eeprom/README.md) | `am335x_i2c_eeprom` | EEPROM платы и обработка событий I²C |
| [microSD, блочный доступ](examples/sd_blocks/README.md) | `am335x_sd_blocks` | Чтение и запись секторов MMC0 |
| [microSD, FatFs](examples/sd_fatfs/README.md) | `am335x_sd_fatfs` | Работа с FAT и exFAT |
| [UART CLI](examples/uart_cli/README.md) | `am335x_uart_cli` | Терминал и тесты UART0 |
| [UART DMA](examples/uart_dma/README.md) | `am335x_uart_dma` | Эхо UART0 через EDMA |
| [USB1 Device Info](examples/usb1_device_info/README.md) | `am335x_usb1_device_info` | USB Host PIO, дескрипторы через EP0 и чтение координат MPI7002 через Interrupt IN |

## Документация и инструменты разработки

- [Сборка из VS Code и командной строки](START_HERE.md) ·
  [подготовка microSD под Windows и Linux](tools/START_HERE.md) ·
  [упаковка `MLO` и `APP.BIN`](tools/boot_image/pack.py).
- [Настройка проектов Ozone и RTT](examples/OZONE.md) ·
  [подключение через OpenOCD и GDB](docs/OPENOCD_GDB.md) ·
  [общая конфигурация OpenOCD для AM335x](tools/openocd/am335x_attach.cfg).
- [Логирование в BSP](src/log/README.md) ·
  [логирование загрузчика](examples/bootloader/LOGGING.md) ·
  [логирование FreeRTOS](examples/freertos/LOGGING.md).
- [Дорожная карта USB](docs/roadmaps/USB_ROADMAP.md) ·
  [сверка USB со StarterWare](src/hal/USB_STARTERWARE_REVIEW.md).
- [Парсер одного регистра из PDF TRM](tools/scripts/parse_register.py) ·
  [пакетный парсер регистров](tools/scripts/parse_registers_batch.py) ·
  [парсер пинов](tools/scripts/parse_pins.py) ·
  [зависимости Python для скриптов](tools/scripts/requirements.txt).
- [Генератор CMSIS-SVD из C++-заголовка](tools/scripts/hpp_to_svd.py) ·
  [AM335x.svd для Ozone](tools/AM335x.svd). Генератор принимает путь к
  `.hpp` и пишет одноимённый `.svd` в текущий каталог.
