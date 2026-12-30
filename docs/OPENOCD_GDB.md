# BeagleBone Black — подключение через OpenOCD и GDB

На BeagleBone Black Rev C с EDMA проверены подключение к приложению после
загрузки с microSD, повторный вход в `main` и пошаговый проход в `edma_test()`.
Тот же интерфейс JTAG используется в остальных примерах.

## Что понадобится

- J-Link по USB к ПК и JTAG к BBB. На проверенном стенде использовались
  J-Link V11, служба **WinUSB** в Windows и установленный пакет
  **SEGGER J-Link 7.88n**.
- Портативный **xPack OpenOCD 0.12.0-7**. Проверенная сборка представилась как
  `0.12.0+dev-02228-ge5888bda3-dirty`. [Скачать xPack для Windows или Linux](https://github.com/xpack-dev-tools/openocd-xpack/releases/tag/v0.12.0-7).
- `arm-none-eabi-gdb` из Arm GNU Toolchain и ELF **из той же сборки**, из которой
  взят `APP.BIN` на карте. Собери цель примера в **RelWithDebInfo**.
  Подготовь microSD и скопируй на BOOT `MLO` и `APP.BIN` из одной папки.
  [Сборка](START_HERE.md) · [Подготовка microSD](tools/START_HERE.md).

Скрипты берут исполняемый файл по следующим путям. Если xPack распакован
в другое место, укажи полный путь в переменной `AM335X_OPENOCD`.

| Среда | Путь по умолчанию |
|---|---|
| Windows `cmd` | `C:\Tools\xpack-openocd-0.12.0-7\bin\openocd.exe` |
| Windows Git Bash | `/c/Tools/xpack-openocd-0.12.0-7/bin/openocd.exe` |
| Linux | `/opt/xpack-openocd-0.12.0-7/bin/openocd` |

## Подключение к запущенной прошивке

1. Заверши сеансы Ozone и RTT Viewer, чтобы освободить J-Link. Загрузи BBB
   с microSD. В UART0 дождись строки `APP.BIN CRC OK`.
2. Из корня BSP запусти сервер. Вместо `edma_test` можно указать имя папки
   другого примера. Без аргумента используется `edma_test`.

   ```bat
   openocd_attach.cmd edma_test
   ```

   ```bash
   ./openocd_attach.sh edma_test
   ```

   Конфигурация лежит в `examples/<пример>/openocd/sd_attach.cfg`.
   Оставь окно открытым после остановки `am335x.cpu` и появления строки
   `Listening on port 3333 for gdb connections`.
3. Во втором терминале открой ELF и подключись к серверу.

   ```bash
   arm-none-eabi-gdb cmake_build_relwithdebinfo/edma_test/am335x_edma_test.elf
   ```

   Для другого DDR-примера путь имеет вид
   `cmake_build_relwithdebinfo/<пример>/am335x_<пример>.elf`.

   ```gdb
   target remote 127.0.0.1:3333
   ```

   При позднем подключении к EDMA нормальная остановка находится в финальном
   цикле `while (true)` в `main`. В проверенном прогоне GDB показал
   `main.cpp:29` и `PC=0x80000f14`. При другой сборке адрес может отличаться.

Для `bootloader` этот же скрипт подключается к ядру. Символы
`am335x_boot.elf` соответствуют MLO, пока оно выполняется в SRAM.
После перехода в DDR открывай ELF приложения. Для уже запущенной DDR Lab
передай скрипту аргумент `ddr_lab` и открой `am335x_ddr_lab.elf`.

## Где остановилось ядро

| Команда GDB | Результат |
|---|---|
| `info registers pc` | Текущий адрес PC |
| `info symbol $pc` | Функция и смещение |
| `info line *$pc` | Строка исходника |
| `x/i $pc` | Текущая машинная инструкция |
| `bt` | Стек вызовов |
| `list 15,33` | Строки с 15-й по 33-ю |
| `list -`, `list +` | Предыдущий и следующий блок строк |
| `list main` | Начало `main` |
| `disassemble /s main` | Исходник и машинные инструкции |

Если неудобно набрать знак доллара, сначала вызови `info registers pc`.
Затем подставь увиденный адрес, например `info line *0x80000f14` и
`x/i 0x80000f14`. Команды вводятся в GDB после приглашения `(gdb)`.
В том же прогоне `x/2i 0x80000f10` показывает обе инструкции финального цикла.

## Повторный вход в main

В проверенном примере EDMA из финального цикла можно снова запустить
образ, который остался в DDR. `info files` покажет точку входа в ELF.
Для этой сборки она равна `0x80000000`.

```gdb
thbreak main
jump *0x80000000
```

Если GDB запросит подтверждение, ответь `y`. Стартовый код `Entry`
подготовит стеки и очистит `.bss`. Одноразовый аппаратный breakpoint
остановит выполнение в начале `main`. `jump main` пропускает `Entry`
и может привести к зависанию при повторной инициализации.

- `next` выполняет строку целиком, `step` входит в вызов, `finish`
  продолжает до возврата из текущей функции, `stepi` выполняет одну инструкцию.
- `thbreak edma_test` и затем `continue` остановят ядро на входе в тест.
- `Ctrl+C` в окне GDB прерывает `continue` и возвращает приглашение.

Этот приём повторно запускает приложение в DDR. Для полного прогона
Boot ROM → MLO → приложение выключи и снова включи BBB, затем повтори attach.
Для FreeRTOS и целей в SRAM используй отдельный перезапуск платы или
загрузку ELF в Ozone. Их стартовое состояние отличается от EDMA.

## Как выйти

Если сейчас выполняется `continue`, сначала нажми **Ctrl+C** в окне GDB.
Затем введи:

```gdb
detach
quit
```

`detach` разрывает соединение с платой, `quit` закрывает GDB.
Затем нажми **Ctrl+C** в окне OpenOCD, чтобы закрыть сервер и освободить J-Link
для Ozone. Если хочешь продолжить выполнение прошивки, перед `detach`
удали активные точки останова командой `delete breakpoints` и выполни
`monitor resume`.

## Если подключение не получилось

| Сообщение | Что проверить |
|---|---|
| `invalid command name "adapter"` или `No J-Link device found` | Запусти портативный xPack по полному пути. Проверь WinUSB и закрой приложения, которые заняли пробник. Старая сборка OpenOCD из `PATH` не увидела проверенный J-Link |
| `JTAG scan chain interrogation failed: all zeroes` | Проверь стабильность питания BBB и соединение JTAG. На стенде это сообщение исчезло после замены разряженного пауэрбанка |
| `PC` в ROM или исходник не найден | Проверь загрузку с microSD. Укажи ELF приложения из той же локальной сборки, из которой записан `APP.BIN` |

Профили Ozone для **Debug** и **RelWithDebInfo** загружают свой ELF по JTAG
через **Download & Reset**. Для подключения к уже запущенному с карты
приложению используй описанный выше OpenOCD. На проверенном стенде прямой
Attach в Ozone 3.38g приводил к сбросу AM335x при инициализации J-Link.

[Руководство GDB](https://sourceware.org/gdb/current/onlinedocs/gdb.html/)
· [Руководство OpenOCD](https://openocd.org/doc/html/index.html)
