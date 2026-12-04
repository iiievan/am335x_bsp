# edma_test — проверка DMA и QDMA на AM335x

`edma_test` — набор аппаратных тестов EDMA3 на AM335x (BeagleBone Black).
На всех 64 каналах DMA и 8 каналах QDMA он прогоняет передачи между
буферами в DDR с A- и AB-синхронизацией и связанными наборами PaRAM.
Для DMA связанная передача запускается через chaining по завершении
первой, для QDMA — через загрузку следующего набора PaRAM (linking).
Отдельные тесты проверяют аппаратный ping-pong и самоссылку PaRAM
на каналах DMA 0 и 1, а на QDMA 3 — запуск записью в каждое из восьми
слов PaRAM.

Успешный прогон подтверждает, что в этих сценариях приходят прерывания
завершения и принятые данные совпадают с исходными. Код примера служит
эталоном для своего приложения. В нём можно посмотреть, как настроить PaRAM,
подготовить буферы, обслужить D-cache и обработать прерывания завершения и
ошибок через AINTC.

Для разбора ошибок EDMA3, тайм-аутов и несовпадений данных пример использует
`EDMA_Diagnostics`. Модуль снимает состояние канала, контроллера каналов
(EDMA3CC) и контроллеров передачи (EDMA3TC) и выводит диагностический дамп
в тот же канал, что и обычный лог тестов.

## Сборка и запуск

Во всех конфигурациях собирай цель `am335x_edma_test`.
[Общая инструкция по сборке](../../START_HERE.md).

| Конфигурация | Каталог от корня BSP | Файлы | Лог приложения |
|---|---|---|---|
| **AM335x Debug** | `cmake_build_debug/edma_test/` | `am335x_edma_test.elf` для Ozone | RTT, канал 0 |
| **AM335x Release** | `cmake_build_release/edma_test/` | `MLO` и `APP.BIN` для microSD | UART0, 115200 бод, 8N1 |
| **AM335x RelWithDebInfo** | `cmake_build_relwithdebinfo/edma_test/` | Пара файлов для microSD и ELF с символами | RTT, канал 0 |

CMake выбирает канал вывода автоматически. На UART0 в Release идут
инициализация приложения, результаты всех тестов и дампы `EDMA_Diagnostics`.
Вывод работает в polling. При Data Abort или Prefetch Abort после
инициализации UART приложение выводит отдельный отчёт с PC, адресом,
регистром и кодом ошибки, SPSR.

- **Debug.** Открой [проект Ozone](ozone/am335x_edma_test.jdebug).
  При необходимости подставь серийный номер J-Link в `Project.SetHostIF`.
  Выбери **Download & Reset**, открой **RTT Terminal** и продолжи выполнение.
  Скрипт J-Link подготовит DDR, Ozone загрузит туда ELF.
- **Release.** Подключи USB–TTL адаптер с логическими уровнями 3,3 В к
  разъёму J1. Для просмотра лога достаточно **J1.1 (GND) → GND** и
  **J1.5 (TX BBB) → RX адаптера**. До подачи питания открой PuTTY или
  другой терминал с настройками **115200 бод, 8 бит, без чётности,
  1 стоп-бит, без управления потоком**. Подготовь карту, скопируй на неё
  `MLO` и `APP.BIN` из `cmake_build_release/edma_test/` и запусти BBB с microSD.
  С настройками BSP по умолчанию в этом же терминале виден и лог MLO.
  [Распиновка J1](https://docs.beagleboard.org/boards/beaglebone/black/ch07.html#serial-header) ·
  [Подготовка microSD](../../tools/START_HERE.md).
- **RelWithDebInfo через JTAG.** Можно использовать тот же проект Ozone,
  что и для Debug. В копии проекта укажи в `File.Open`
  `../../../cmake_build_relwithdebinfo/edma_test/am335x_edma_test.elf`.
  Если проект задаёт путь к ELF также внутри `TargetDownload`, обнови оба
  пути. Запускай через **Download & Reset**. Так можно поставить точку
  останова на `main` до начала тестов и прочитать весь лог в RTT.
- **RelWithDebInfo с microSD.** Скопируй `MLO` и `APP.BIN` из
  `cmake_build_relwithdebinfo/edma_test/` в корень раздела BOOT. MLO пишет в
  UART0 до строки `APP.BIN CRC OK; starting application at 0x80000000`.
  Дальше приложение пишет в RTT. Для просмотра текущего состояния через
  тот же J-Link смотри [подключение после загрузки с microSD](#подключение-после-загрузки-с-microsd).

При 115200 бод в режиме 8N1 UART передаёт около 11,5 кБ/с. Приведённый ниже
прогон занимает по линии около 0,3 с. Время вывода диагностических дампов
зависит от их объёма.

## Подключение после загрузки с microSD

На проверенной связке Ozone 3.38g и J-Link при прямом **Attach & Halt**
для AM3359 сброс произошёл внутри `InitTarget()`. Адрес
`PC=0x000233C0` находится во встроенном Boot ROM AM335x. Сброс из меню
Ozone повторно запускает процедуру сброса контроллера.
[Карта ROM и SRAM AM335x](https://e2echina.ti.com/cfs-file/__key/telligent-evolution-components-attachments/13-121-00-00-00-01-20-77/Sitara-AM335x-Bootload_8476416D0B7A06529067_-.pdf).

Для проверки подключения без сброса подготовлена
[конфигурация OpenOCD](openocd/sd_attach.cfg). Загрузка конфигурации
проверена в OpenOCD 0.10.0 и 0.12.0. На плате подключение ещё предстоит
проверить. Если в Windows установлено несколько сборок, команда
`type -a openocd` в Git Bash покажет, какая запускается. При необходимости
можно распаковать xPack OpenOCD 0.12 и вызывать его `bin/openocd.exe`
по полному пути. [Установка xPack OpenOCD](https://xpack.github.io/dev-tools/openocd/install/).

1. Заверши сеанс прямого подключения Ozone, чтобы освободить J-Link.
   Загрузись с microSD и дождись сообщения `APP.BIN CRC OK`.
2. Из корня BSP запусти OpenOCD с конфигурацией. Он должен остановить
   Cortex-A8 в текущей точке. Возьми номер GDB-порта из строки для
   `am335x.cpu` в выводе OpenOCD. С 0.12.0 это 3333. В 0.10.0 со
   штатным `am335x.cfg` это 3334, а 3333 принадлежит Cortex-M3.

   ```text
   openocd -f examples/edma_test/openocd/sd_attach.cfg
   ```

3. Во втором терминале открой ELF из **той же сборки**, что и `APP.BIN` на карте.

   ```text
   arm-none-eabi-gdb cmake_build_relwithdebinfo/edma_test/am335x_edma_test.elf
   ```

   ```gdb
   target remote 127.0.0.1:3333
   info registers pc
   info line *$pc
   ```

   В примере указан порт 3333. Для 0.10.0 со штатной конфигурацией
   используй `target remote 127.0.0.1:3334`.

   Ожидается PC внутри кода приложения в DDR, начиная с `0x80000000`.
   При подключении после завершения тестов обычное место останова — цикл
   ожидания `wfi` в конце `main`. Для этого сеанса достаточно команд
   подключения и чтения состояния. `load` перепишет образ, а `monitor reset`
   запустит сброс.

В Ozone начиная с 3.40 появился режим **Host Interface → GDB Server**.
Он позволяет попробовать подключиться к GDB-порту Cortex-A8 на
`127.0.0.1` с ELF из RelWithDebInfo и режимом **Attach & Halt**.
Для первичной проверки адреса PC достаточно GDB из инструкции выше.
[Руководство Ozone UM08025](https://www.segger.com/downloads/jlink/UM08025).

## Что проверяется

| Раздел журнала | Проверка | Ожидаемый результат |
|---|---|---|
| `A-transfer test` | A-синхронизация на всех каналах DMA и QDMA | `DMA: 64/64 PASSED`, `QDMA: 8/8 PASSED` |
| `AB-transfer test` | AB-синхронизация на всех каналах DMA и QDMA | Те же два счётчика |
| `Chain-transfer test` | Связанные параметры PaRAM на всех каналах DMA и QDMA | Те же два счётчика |
| `Ping-Pong test` | Чередование двух буферов на DMA 0 и 1 | `Hardware Ping-Pong test` с `PASSED` для обоих каналов |
| `Selflink test` | Повторная загрузка собственного PaRAM на DMA 0 и 1 | `PASSED` после 5 и 10 передач |
| `all triggerfields test` | Восемь вариантов запуска QDMA 3 записью слова PaRAM | `PASSED` для полей 0–7 |

Тесты выполняются последовательно. Для одиночных передач проверяется
64-байтный буфер. При сбое лог показывает режим, канал и причину
(`ERROR`, `TIMEOUT` или первое несовпадение данных).

`EDMA test finished` отмечает конец прогона. Для оценки результата
проверь счётчики всех трёх серий и строки `PASSED` в дополнительных
тестах. После прогона CPU переходит в ожидание.

## Аппаратные прогоны на BeagleBone Black

Все три конфигурации завершили полный набор тестов. В каждой из трёх серий
(A, AB и цепочки) прошли 64 из 64 каналов DMA и 8 из 8 каналов QDMA. Также
прошли ping-pong и self-link на DMA 0 и 1 и все восемь триггерных слов на
QDMA 3.

### Debug и RelWithDebInfo через RTT

Логи приложения в обеих конфигурациях совпали. Ниже приведён полный
журнал от старта приложения до завершения тестов.

```text
[    0.000]: [I][brd_ini]: === AM335x EDMA test starting ===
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
[    0.000]: [I][main]: Board initialization done
[    0.000]: [I][main]: Starting standalone EDMA test
[    0.000]: [I][EDMA_TEST]: === DMA channels A-transfer test (0..63) ===
[    0.000]: [I][EDMA_TEST]: DMA: 64/64 PASSED
[    0.000]: [I][EDMA_TEST]: === QDMA channels A-transfer test (0..7) ===
[    0.000]: [I][EDMA_TEST]: QDMA: 8/8 PASSED
[    0.000]: [I][EDMA_TEST]: === DMA channels AB-transfer test (0..63) ===
[    0.000]: [I][EDMA_TEST]: DMA: 64/64 PASSED
[    0.000]: [I][EDMA_TEST]: === QDMA channels AB-transfer test (0..7) ===
[    0.000]: [I][EDMA_TEST]: QDMA: 8/8 PASSED
[    0.000]: [I][EDMA_TEST]: === DMA channels Chain-transfer test (0..63) ===
[    0.000]: [I][EDMA_TEST]: DMA: 64/64 PASSED
[    0.000]: [I][EDMA_TEST]: === QDMA channels Chain-transfer test (0..7) ===
[    0.000]: [I][EDMA_TEST]: QDMA: 8/8 PASSED
[    0.000]: [I][EDMA_TEST]: === DMA channels Ping-Pong test ===
[    0.000]: [I][EDMA_TEST]: Hardware Ping-Pong test (8 transfers) for ch0 PASSED.
[    0.000]: [I][EDMA_TEST]: Hardware Ping-Pong test (9 transfers) for ch1 PASSED.
[    0.000]: [I][EDMA_TEST]: === DMA channels Selflink test ===
[    0.000]: [I][EDMA_TEST]: DMA-SELFLINK ch0: PASSED (5 transfers)
[    0.000]: [I][EDMA_TEST]: DMA-SELFLINK ch1: PASSED (10 transfers)
[    0.000]: [I][EDMA_TEST]: === QDMA channel all triggerfields test ===
[    0.000]: [I][EDMA_TEST]: testing trigger field 0
[    0.000]: [I][EDMA_TEST]: QDMA-TriggerfieldAll ch3 field0: PASSED
[    0.000]: [I][EDMA_TEST]: testing trigger field 1
[    0.000]: [I][EDMA_TEST]: QDMA-TriggerfieldAll ch3 field1: PASSED
[    0.000]: [I][EDMA_TEST]: testing trigger field 2
[    0.000]: [I][EDMA_TEST]: QDMA-TriggerfieldAll ch3 field2: PASSED
[    0.000]: [I][EDMA_TEST]: testing trigger field 3
[    0.000]: [I][EDMA_TEST]: QDMA-TriggerfieldAll ch3 field3: PASSED
[    0.000]: [I][EDMA_TEST]: testing trigger field 4
[    0.000]: [I][EDMA_TEST]: QDMA-TriggerfieldAll ch3 field4: PASSED
[    0.000]: [I][EDMA_TEST]: testing trigger field 5
[    0.000]: [I][EDMA_TEST]: QDMA-TriggerfieldAll ch3 field5: PASSED
[    0.000]: [I][EDMA_TEST]: testing trigger field 6
[    0.000]: [I][EDMA_TEST]: QDMA-TriggerfieldAll ch3 field6: PASSED
[    0.000]: [I][EDMA_TEST]: testing trigger field 7
[    0.000]: [I][EDMA_TEST]: QDMA-TriggerfieldAll ch3 field7: PASSED
[    0.000]: [I][EDMA_TEST]: === EDMA test finished ===
[    0.000]: [I][main]: EDMA test finished
```

### Release с microSD через UART0

В режиме 115200 бод, 8N1 на J1 видны сообщения загрузчика MLO и приложения
`APP.BIN` в одном сеансе терминала. Ниже приведена выдержка из первого
из двух успешных запусков. Пробелы и переносы, появившиеся при копировании
из терминала, приведены к обычному виду.

```text
bootloader started...
UART0 initialized...
[    0.048]: [I][brd_ini]: DDR initialization successful!
[    0.054]: [I][main]: Board initialization succeeded
[    0.059]: [I][LOG_TEST]: Outputs RTT=0 UART=1; record 1/2
[    0.075]: [I][LOG_TEST]: Outputs RTT=0 UART=1; record 2/2
[    0.081]: [I][sd_boot]: Mounting microSD on MMC0
[    0.125]: [I][sd_boot]: FAT mounted; opening 0:/APP.BIN
[    0.154]: [I][sd_boot]: Loading APP.BIN: 99552 bytes to 0x80000000
[    0.593]: [I][sd_boot]: APP.BIN CRC OK; starting application at 0x80000000
[    0.000]: [I][brd_ini]: === AM335x EDMA test starting ===
[    0.000]: [I][MMU]: MMU: ON, I-Cache: ON, D-Cache: ON, Branch Pred: ON
[    0.000]: [I][main]: Starting standalone EDMA test
[    0.000]: [I][EDMA_TEST]: === DMA channels A-transfer test (0..63) ===
[    0.000]: [I][EDMA_TEST]: DMA: 64/64 PASSED
[    0.000]: [I][EDMA_TEST]: === QDMA channels A-transfer test (0..7) ===
[    0.000]: [I][EDMA_TEST]: QDMA: 8/8 PASSED
[    0.000]: [I][EDMA_TEST]: === DMA channels AB-transfer test (0..63) ===
[    0.000]: [I][EDMA_TEST]: DMA: 64/64 PASSED
[    0.000]: [I][EDMA_TEST]: === QDMA channels AB-transfer test (0..7) ===
[    0.000]: [I][EDMA_TEST]: QDMA: 8/8 PASSED
[    0.000]: [I][EDMA_TEST]: === DMA channels Chain-transfer test (0..63) ===
[    0.000]: [I][EDMA_TEST]: DMA: 64/64 PASSED
[    0.000]: [I][EDMA_TEST]: === QDMA channels Chain-transfer test (0..7) ===
[    0.000]: [I][EDMA_TEST]: QDMA: 8/8 PASSED
[    0.000]: [I][EDMA_TEST]: Hardware Ping-Pong test (8 transfers) for ch0 PASSED.
[    0.000]: [I][EDMA_TEST]: Hardware Ping-Pong test (9 transfers) for ch1 PASSED.
[    0.000]: [I][EDMA_TEST]: DMA-SELFLINK ch0: PASSED (5 transfers)
[    0.000]: [I][EDMA_TEST]: DMA-SELFLINK ch1: PASSED (10 transfers)
[    0.000]: [I][EDMA_TEST]: QDMA-TriggerfieldAll ch3 field0: PASSED
[    0.000]: [I][EDMA_TEST]: QDMA-TriggerfieldAll ch3 field1: PASSED
[    0.000]: [I][EDMA_TEST]: QDMA-TriggerfieldAll ch3 field2: PASSED
[    0.000]: [I][EDMA_TEST]: QDMA-TriggerfieldAll ch3 field3: PASSED
[    0.000]: [I][EDMA_TEST]: QDMA-TriggerfieldAll ch3 field4: PASSED
[    0.000]: [I][EDMA_TEST]: QDMA-TriggerfieldAll ch3 field5: PASSED
[    0.000]: [I][EDMA_TEST]: QDMA-TriggerfieldAll ch3 field6: PASSED
[    0.000]: [I][EDMA_TEST]: QDMA-TriggerfieldAll ch3 field7: PASSED
[    0.000]: [I][EDMA_TEST]: === EDMA test finished ===
[    0.000]: [I][main]: EDMA test finished
```
