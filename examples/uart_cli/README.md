# uart_cli — терминал и тесты UART0

Пример запускает интерактивную командную строку на UART0 BeagleBone Black.
Из неё можно проверить опрос для TX/RX, приём по прерыванию с передачей
опросом и обмен через EDMA. Для автоматических тестов в комплекте есть
Python-скрипты. Диагностика прошивки выводится в RTT.

## Подключение

Подключи USB–TTL-адаптер с уровнями сигналов **3,3 В** к J1 на
обесточенной плате.

| Контакт J1 | Сигнал платы | Контакт адаптера |
|---|---|---|
| 1 (у белой метки) | GND | GND |
| 4 | UART0 RX | TX |
| 5 | UART0 TX | RX |

Оставь VCC адаптера свободным. Питание подай на плату отдельно.
[Распиновка J1 в руководстве BeagleBone Black](https://docs.beagleboard.org/boards/beaglebone/black/ch07.html#serial-header).

Открой свой порт в PuTTY или другом терминале. Настройки — **115200, 8N1,
без управления потоком**. В PuTTY поставь **Local echo** и **Local line editing**
в **Force off**. В Linux можно открыть порт через `tio`.

```sh
tio -b 115200 -m OCRNL,ODELBS /dev/ttyUSB0
```

Флаги `tio` настраивают Enter и Delete. При необходимости подставь свой порт.

## Сборка и запуск

Во всех конфигурациях цель одна — `am335x_uart_cli`.
[Общая инструкция по сборке](../../START_HERE.md).

| Конфигурация | Каталог от корня BSP | Что использовать |
|---|---|---|
| **AM335x Debug** | `cmake_build_debug/uart_cli/` | `am335x_uart_cli.elf` для Ozone |
| **AM335x Release** | `cmake_build_release/uart_cli/` | `MLO` и `APP.BIN` для microSD |
| **AM335x RelWithDebInfo** | `cmake_build_relwithdebinfo/uart_cli/` | Пара файлов для microSD и ELF с символами |

- **Debug.** Открой [проект Ozone](ozone/am335x_uart_cli.jdebug) и выбери
  **Download & Reset**. При необходимости подставь серийный номер J-Link
  в `Project.SetHostIF`. Открой **RTT Terminal** для лога и продолжи выполнение.
  Команды вводятся в терминале UART0.
- **Release / RelWithDebInfo.** [Подготовь карту и скопируй MLO и APP.BIN из одной сборки](../../tools/START_HERE.md).
  Для отладки уже работающего приложения с карты укажи ELF из
  `cmake_build_relwithdebinfo/uart_cli/` в отдельном проекте Ozone.
  За основу можно взять
  [профиль I²C для microSD](../i2c_eeprom/ozone/am335x_i2c_eeprom_sd_attach.jdebug),
  заменить путь в `File.Open` и выбрать **Attach & Halt Program**.
  При таком подключении DDR уже подготовлена загрузчиком.

После запуска появится `AM335x UART CLI` и приглашение `uart>`.
Если подключил терминал позже, нажми Enter, чтобы увидеть приглашение.

## Ручная проверка

| Команда | Что отправить по приглашению | Режим |
|---|---|---|
| `help` | — | Список команд |
| `test polling` | `POLL1234` | TX/RX опросом |
| `test interrupt` | `IRQ12345` | TX опросом, RX по прерыванию |
| `test dma` | `DMA12345` | EDMA, TX — канал 26, RX — 27 |
| `test all` | Все три строки по очереди | Три режима в одном запуске |

Команду заверши клавишей Enter. После приглашения `Send …` отправь
ровно восемь ASCII-символов без Enter. Прошивка возвращает их эхом, сверяет
с эталоном и выводит `PASS` или `FAIL`. Перед возвращением в CLI UART0
переключается обратно на опрос.

В редакторе строки доступны история из восьми записей (↑/↓), перемещение
курсора, Home/End, Backspace/Delete, дополнение по Tab, отмена по Ctrl+C
и очистка экрана по Ctrl+L.

## Автоматическая проверка

Запусти актуальную прошивку и закрой последовательный терминал,
чтобы освободить порт. Выполни команды ниже из каталога `examples/uart_cli`.

```sh
python3 -m pip install -r tools/requirements.txt
python3 tools/uart_autotest.py --port /dev/ttyUSB0 --log uart_quick.log
```

В Windows используй `py -3` вместо `python3` и укажи свой порт, например
`--port COM5`. При одном CP210x с VID:PID `10c4:ea60` порт можно опустить.

Короткий прогон выполняет 540 проверок. По 60 приходится на каждую комбинацию
polling/ISR/DMA и скоростей 14400, 115200, 921600 бод. В набор входят
эхо кадров 256 и 6144 байта, десять повторных кадров по 6144 байта,
23 длины для TX и 23 для RX с разными остатками от деления на 8,
проверка восстановления после тайм-аута и кадр со смещением буфера `+1`
с проверкой защитных областей. На стенде прогон занимал около 12–13 минут.
Скрипт останавливается при первой аппаратной ошибке и после каждой
скорости возвращает UART к 115200 бод.

Команда `python3 tools/uart_autotest.py --self-test` проверяет сборку
кадров, CRC и параметры на компьютере.

### Расширенные проверки

В примерах ниже подставь свой порт.

```sh
python3 tools/uart_extended_autotest.py --mode suite \
    --transports polling,isr,dma --port /dev/ttyUSB0 --log uart_all_modes_115200.log

python3 tools/uart_extended_autotest.py --mode loopback \
    --transports dma --profile stress --port /dev/ttyUSB0

python3 tools/uart_extended_autotest.py --mode tx-tail \
    --transports polling --port /dev/ttyUSB0

python3 tools/uart_extended_autotest.py --mode rx-tail \
    --transports isr --port /dev/ttyUSB0

python3 tools/uart_extended_autotest.py --mode baud-matrix \
    --transports polling,isr,dma --bauds 14400,115200,921600 --port /dev/ttyUSB0
```

При необходимости для `--bauds` можно задать `300,600,1200,2400,4800,9600`.
Без `--bauds` матрица проверяет все скорости из драйвера, от 300 до
3686400 бод. Статус `UNSUPPORTED` означает, что адаптер не принял скорость.
Историческое имя `KBPS_480_8` в API соответствует номинальным 460800 бод.
`uart_dma_autotest.py` сохранён для совместимости со старыми командами.

## Устройство примера

`src/main.cpp` запускает плату и регистрирует команды. В `src/shell/`
находятся интерфейс консоли, редактор строки и диспетчер. Ручные проверки
и протокол для Python-скриптов находятся в `src/tests/`. Служебные команды
обрабатываются диспетчером и скрыты из `help` и дополнения по Tab.

Каналами управляет один `uart0_t`. Смена режима освобождает ресурсы
прежнего режима. При сбое инициализации DMA объект возвращается к опросу.
[Реализация DMA](../../src/hal/EDMA/periph/UartBackend.hpp) использует
порог FIFO в восемь байт, а остаток RX из 1–7 байт принимает опросом
с ограниченным ожиданием.

У всех трёх режимов один формат кадра. После заголовка в 16 байт
(little-endian) идут данные xorshift32 до 6144 байт, нулевое дополнение до
границы 8 байт и CRC-16/CCITT-FALSE в последних двух байтах (little-endian).
