# USB1 Device Info на BeagleBone Black Rev C

Первый пример USB1 Host для тача MPI7002 с VID:PID `0483:5750`.
Приложение делает один пробный обмен через `EP0` в PIO и выводит
18 байтов USB Device Descriptor. Успешный обмен заканчивается строкой
`MPI7002 touch 0483:5750: EP0 probe OK`. Конфигурация устройства и HID-репорты
остаются следующим этапом.

## Подключение и запуск

1. Запитай BBB через разъём DC 5 В. Соедини USB-порт тача MPI7002 с
   полноразмерным **USB1 Type-A** на BBB кабелем с линиями данных. Для этого
   теста достаточно USB-подключения панели.
2. Открой **RTT Terminal**, канал 0, в Ozone и терминал **UART0 115200, 8N1,
   flow control None**. Для одного лога достаточно любого канала. Приложение
   отправляет сообщения одновременно в оба. Для UART0 нужен адаптер USB–TTL
   3,3 В. Подключи его GND к J1.1, а RX к J1.5 на BBB. Провод питания адаптера
   оставь свободным. [Распиновка J1 и разъёмы BBB](https://docs.beagleboard.org/boards/beaglebone/black/ch07.html).
3. Запусти приложение. После строки `VBUS valid` оно ждёт подключения до
   15 секунд. Можно подключить панель до включения платы. Для повторного
   измерения запусти приложение заново.

| Способ | Что использовать |
|---|---|
| Ozone и J-Link | [Проект Debug](ozone/am335x_usb1_device_info.jdebug) или [RelWithDebInfo](ozone/am335x_usb1_device_info_relwithdebinfo.jdebug), затем **Download & Reset** и **Go** |
| microSD | Готовые `MLO` и `APP.BIN` в `cmake_build_relwithdebinfo/usb1_device_info/`. [Подготовка карты](../../tools/START_HERE.md) |
| OpenOCD после загрузки с microSD | `openocd_attach.cmd usb1_device_info` или `./openocd_attach.sh usb1_device_info`. Загрузи символы из ELF той же сборки. Для выхода из GDB введи `detach`, затем `quit`. [Памятка](../../OPENOCD_GDB.md) |

Для пересборки в VS Code выбери **AM335x Debug**, **AM335x Release**
или **AM335x RelWithDebInfo**, затем цель `am335x_usb1_device_info`.
В Debug получишь ELF. В Release и RelWithDebInfo CMake упакует пару файлов
для microSD. RelWithDebInfo также оставляет ELF с символами.
Нужен включённый `AM335X_BSP_ENABLE_RTT_BACKEND`.
[Общие инструкции по сборке](../../START_HERE.md).

Для сборки из командной строки доступны готовые пары пресетов.

| Конфигурация | Настройка | Сборка USB1 Device Info |
|---|---|---|
| Debug | `cmake --preset debug` | `cmake --build --preset usb1-device-info-debug` |
| Release | `cmake --preset release` | `cmake --build --preset usb1-device-info-release` |
| RelWithDebInfo | `cmake --preset relwithdebinfo` | `cmake --build --preset usb1-device-info-relwithdebinfo` |

## Что происходит на шине

| Шаг | Что проверить в журнале |
|---|---|
| PER DPLL, PHY USB1, принудительная A-роль и включение VBUS | `USB1 Host session started`, затем `VBUS valid, DRVVBUS=1` |
| Подключение, устойчивое 100 мс, сброс шины 50 мс и восстановление 20 мс | `Device attached, reset complete` и определённая скорость |
| `GET_DESCRIPTOR(Device)`, адрес 0, длина 8 | `EP0 bMaxPacketSize0=…` |
| `SET_ADDRESS(1)` со статусом IN, затем `GET_DESCRIPTOR(Device)` по адресу 1, длина 18 | `Device descriptor: VID:PID=0483:5750` и строка с сырыми байтами |

Код опрашивает регистры прерываний обвязки USB1. Линия USBINT1 в AINTC
замаскирована. На каждую стадию EP0 отведено до 500 мс. При ошибке в журнале
видны стадия, причина и снимки `IRQ0`, `IRQ1`, `DEVCTL`, `POWER`,
`DRVVBUS` и `CSR0`. После успешного прогона сессия Host остаётся активной.

Регистры описаны в [USB.hpp](../../src/regs/USB.hpp).
Последовательности SETUP, DATA IN и STATUS приведены в
[TI AM335x TRM, §16.2.8.2](https://www.ti.com/lit/ug/spruh73q/spruh73q.pdf#page=2587).
