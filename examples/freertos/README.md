# freertos — задачи, системный тик и логирование

Пример запускает FreeRTOS на BeagleBone Black. Две задачи переключают
USR0 каждые 1250 мс и USR1 каждые 750 мс. Третья задача один раз выполняет
тест копирования в DDR через PMU, затем раз в секунду выводит замер
накладных расходов профилировщика. Метка `EDMA_EXEC` относится к пустому
профилируемому участку. Для проверки передач DMA служит [edma_test](../edma_test/README.md).

## Сборка и запуск

Собирай цель `am335x_freertos` в нужной конфигурации. В VS Code оставь
Build Preset **[Default]**. [Общая инструкция по сборке](../../START_HERE.md).

| Конфигурация | Каталог от корня BSP | Что использовать |
|---|---|---|
| **AM335x Debug** | `cmake_build_debug/freertos/` | `am335x_freertos.elf` для Ozone |
| **AM335x Release** | `cmake_build_release/freertos/` | `MLO` и `APP.BIN` для microSD |
| **AM335x RelWithDebInfo** | `cmake_build_relwithdebinfo/freertos/` | Пара файлов для microSD и ELF с символами |

- **Debug.** Подключи J-Link и открой [проект Ozone](ozone/am335x_freertos.jdebug).
  Выбери **Download & Reset**, открой **RTT Terminal** и продолжи выполнение.
  Скрипт J-Link подготовит DDR. Проект включает просмотр задач FreeRTOS.
- **Release.** [Подготовь карту и скопируй MLO и APP.BIN из одной сборки](../../tools/START_HERE.md).
  Для проверки без J-Link открой терминал UART0 до подачи питания.
- **RelWithDebInfo.** Эту пару файлов можно загрузить с карты тем же способом.
  Для загрузки оптимизированного ELF **через JTAG** есть
  [проект Ozone RelWithDebInfo](ozone/am335x_freertos_relwithdebinfo.jdebug)
  с **Download & Reset**. После загрузки с microSD подключайся к запущенному
  приложению через `openocd_attach.cmd freertos` или
  `./openocd_attach.sh freertos`. [Памятка по OpenOCD и GDB](../../docs/OPENOCD_GDB.md).

При другом J-Link обнови серийный номер в `Project.SetHostIF`. Для RTT
используется канал 0. Для чтения UART0 достаточно USB–TTL **3,3 В**,
GND на J1.1 и вход RX адаптера на J1.5 (TX платы). Оставь VCC адаптера
свободным и питай плату отдельно. Параметры терминала — **115200, 8N1,
без управления потоком**. [Распиновка J1](https://docs.beagleboard.org/boards/beaglebone/black/ch07.html#serial-header).

## Что видно на плате

1. При настройках по умолчанию появятся `Logging ready: RTT=1 UART=1`
   и `Board initialization done!`.
2. После старта задач в логе идут записи `PERF`, `LED0` и `LED1`.
   USR0 и USR1 переключаются с разными интервалами.
3. Дай примеру поработать 30 секунд. Обе задачи продолжают переключать
   LED, а время в логе растёт. При включённых RTT и UART0 можно сверить
   текст и метки времени одних и тех же записей.

`init_board()` устанавливает векторы, настраивает плоское отображение
DDR и периферии, включает кэши и готовит логирование. Планировщик запускает
таймер тика через `vSetupTickInterrupt()`. Частота тика — 1000 Гц.
Ранние метки `0.000` появляются до запуска таймера.

## Логирование

| Опция CMake | По умолчанию | Действие |
|---|---|---|
| `AM335X_FREERTOS_LOG_RTT` | `ON` | Выводит лог в RTT. Требует `AM335X_BSP_ENABLE_RTT_BACKEND=ON` |
| `AM335X_FREERTOS_LOG_UART` | `ON` | Инициализирует UART0 и выводит лог в последовательный терминал |

Опции относятся к этой цели. При включённом RTT самые ранние записи
доступны там. UART0 начинает вывод после своей инициализации. При отключении
обоих каналов задачи и LED продолжают работать. Фильтрация вызовов на этапе
компиляции настраивается отдельно через `BSP_LOG_COMPILED_LEVEL`.

До старта планировщика вывод синхронный и прямой. После старта один
мьютекс FreeRTOS с наследованием приоритета защищает форматирование,
метку времени и вывод во все каналы. UART работает опросом, поэтому
длинное сообщение задерживает другие задачи, которые в этот момент
пишут в лог. Логирование также влияет на результаты замеров.

В обработчиках IRQ/FIQ и исключений, при приостановленном планировщике
или замаскированных IRQ записи отбрасываются. В этом порте диспетчер IRQ
может выполняться в режиме SVC, поэтому проверяется также
`ulPortInterruptNesting`. Для диагностики Abort поставь точку останова
в обработчике исключения.

Настраивай каналы, фильтры и блокировку до запуска задач или после их
остановки. Логгер владеет каналами на всё время работы приложения.
Не вызывай логгер из его обработчика вывода. Прямой вывод через UART0
или `printf` из других задач не сериализуется этим мьютексом.

## Результаты
### Release с microSD через UART0

В режиме 115200 бод, 8N1 на J1 видны сообщения загрузчика `MLO` и приложения
`APP.BIN` в одном сеансе терминала. Пробелы и переносы, появившиеся при
копировании из терминала, приведены к обычному виду.

```text
bootloader started...
UART0 initialized...
[    0.048]:    [I][brd_ini]:   DDR initialization successful!
[    0.054]:    [I][main]:      Board initialization succeeded
[    0.059]:    [I][LOG_TEST]:  Outputs RTT=0 UART=1; record 1/2
[    0.075]:    [I][LOG_TEST]:  Outputs RTT=0 UART=1; record 2/2
[    0.081]:    [I][sd_boot]:   Mounting microSD on MMC0
[    0.093]:    [I][sd_disk]:   card: SD 2.0 standard capacity 'SD16G', 3903488 blocks (1906 MiB), 1-bit bus, clock limit 12000000 Hz
[    0.105]:    [I][sd_disk]:   read begin: LBA 0, blocks 1
[    0.112]:    [I][sd_disk]:   read OK: LBA 0
[    0.116]:    [I][sd_disk]:   read begin: LBA 2048, blocks 1
[    0.123]:    [I][sd_disk]:   read OK: LBA 2048
[    0.127]:    [I][sd_boot]:   FAT mounted; opening 0:/APP.BIN
[    0.133]:    [I][sd_disk]:   read begin: LBA 10240, blocks 1
[    0.139]:    [I][sd_disk]:   read OK: LBA 10240
[    0.144]:    [I][sd_disk]:   read begin: LBA 10252, blocks 1
[    0.150]:    [I][sd_disk]:   read OK: LBA 10252
[    0.155]:    [I][sd_boot]:   Loading APP.BIN: 48136 bytes to 0x80000000
[    0.371]:    [I][sd_boot]:   APP.BIN CRC OK; starting application at 0x80000000
[    0.000]:    [I][brd_ini]:   Logging ready: RTT=1 UART=1
[    0.000]:    [I][main]:      Board initialization done!
[    0.000]:    [I][PERF]:      === Running Memory Performance Benchmark ===
[    0.002]:    [I][PERF]:      Memcpy 1MB Result:
[    0.003]:    [I][PERF]:        Elapsed CPU Cycles/ms : 6401695/19
[    0.004]:    [I][PERF]:        Calculated Speed   : 52 MB/s (at 333 MHz)
[    0.005]:    [I][PERF]:        L1 D-Cache Refills : 16386
[    0.006]:    [I][PERF]:        L2 Cache Refills   : 81924
[    0.007]:    [I][PERF]:      ===========================================
[    0.008]:    [I][EDMA_EXEC]: Prof: 287 cycles | 0 us | 0 ms | Evt0: 0 | Evt1: 1
[    0.009]:    [I][LED0]:      USR0.LED toggle!
[    0.010]:    [I][LED1]:      USR1.LED toggle!
[    0.761]:    [I][LED1]:      USR1.LED toggle!
[    1.009]:    [I][EDMA_EXEC]: Prof: 44 cycles | 0 us | 0 ms | Evt0: 0 | Evt1: 0
[    1.260]:    [I][LED0]:      USR0.LED toggle!
[    1.512]:    [I][LED1]:      USR1.LED toggle!
[    2.010]:    [I][EDMA_EXEC]: Prof: 44 cycles | 0 us | 0 ms | Evt0: 0 | Evt1: 0
[    2.263]:    [I][LED1]:      USR1.LED toggle!
[    2.511]:    [I][LED0]:      USR0.LED toggle!
[    3.011]:    [I][EDMA_EXEC]: Prof: 44 cycles | 0 us | 0 ms | Evt0: 0 | Evt1: 0
[    3.014]:    [I][LED1]:      USR1.LED toggle!
```

### Debug через Ozone (RTT)

В RTT видны ранние сообщения инициализации MMU, кэшей и PMU до готовности UART0.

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
[    0.000]: [I][main]: Board initialization done!
[    0.000]: [I][PERF]: === Running Memory Performance Benchmark ===
[    0.002]: [I][PERF]: Memcpy 1MB Result:
[    0.003]: [I][PERF]:   Elapsed CPU Cycles/ms : 12159759/12
[    0.004]: [I][PERF]:   Calculated Speed   : 82 MB/s (at 1000 MHz)
[    0.005]: [I][PERF]:   L1 D-Cache Refills : 16385
[    0.006]: [I][PERF]:   L2 Cache Refills   : 81928
[    0.007]: [I][PERF]: ===========================================
[    0.008]: [I][EDMA_EXEC]: Prof: 1767 cycles | 1 us | 0 ms | Evt0: 0 | Evt1: 5
[    0.009]: [I][LED0]: USR0.LED toggle!
[    0.010]: [I][LED1]: USR1.LED toggle!
[    0.761]: [I][LED1]: USR1.LED toggle!
[    1.009]: [I][EDMA_EXEC]: Prof: 169 cycles | 0 us | 0 ms | Evt0: 0 | Evt1: 0
[    1.260]: [I][LED0]: USR0.LED toggle!
[    1.512]: [I][LED1]: USR1.LED toggle!
[    2.010]: [I][EDMA_EXEC]: Prof: 169 cycles | 0 us | 0 ms | Evt0: 0 | Evt1: 0
[    2.263]: [I][LED1]: USR1.LED toggle!
[    2.511]: [I][LED0]: USR0.LED toggle!
[    3.011]: [I][EDMA_EXEC]: Prof: 169 cycles | 0 us | 0 ms | Evt0: 0 | Evt1: 0
[    3.014]: [I][LED1]: USR1.LED toggle!
```

### RelWithDebInfo через Ozone (RTT)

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
[    0.000]: [I][main]: Board initialization done!
[    0.000]: [I][PERF]: === Running Memory Performance Benchmark ===
[    0.002]: [I][PERF]: Memcpy 1MB Result:
[    0.003]: [I][PERF]:   Elapsed CPU Cycles/ms : 12570262/12
[    0.004]: [I][PERF]:   Calculated Speed   : 79 MB/s (at 1000 MHz)
[    0.005]: [I][PERF]:   L1 D-Cache Refills : 16386
[    0.006]: [I][PERF]:   L2 Cache Refills   : 81924
[    0.007]: [I][PERF]: ===========================================
[    0.008]: [I][EDMA_EXEC]: Prof: 651 cycles | 0 us | 0 ms | Evt0: 0 | Evt1: 1
[    0.009]: [I][LED0]: USR0.LED toggle!
[    0.010]: [I][LED1]: USR1.LED toggle!
[    0.761]: [I][LED1]: USR1.LED toggle!
[    1.009]: [I][EDMA_EXEC]: Prof: 44 cycles | 0 us | 0 ms | Evt0: 0 | Evt1: 0
[    1.260]: [I][LED0]: USR0.LED toggle!
[    1.512]: [I][LED1]: USR1.LED toggle!
[    2.010]: [I][EDMA_EXEC]: Prof: 44 cycles | 0 us | 0 ms | Evt0: 0 | Evt1: 0
[    2.263]: [I][LED1]: USR1.LED toggle!
[    2.511]: [I][LED0]: USR0.LED toggle!
[    3.011]: [I][EDMA_EXEC]: Prof: 44 cycles | 0 us | 0 ms | Evt0: 0 | Evt1: 0
[    3.014]: [I][LED1]: USR1.LED toggle!
```

## 16.12.2026 — независимый эксперимент с контекстом Cortex-A8

Основа: am335x_bsp_current.zip. Этот overlay не меняет USB DCD, MSC, MMCSD,
eMMC или PLL. Может быть установлен поверх USB overlay независимо.
Сначала проверить его без USB в примере am335x_freertos, затем повторить
идентичный тест usb0_cdc_msc в режиме read-only.

Правки пользователя между before и current правильны по направлению:
не делать CPSIE i, если ISR уже вошёл с IRQ masked; восстановить порог
INTC и удалить дублирующий NEWIRQAGR из C++ (он выполняется в assembler
после обработки источника). Эти принципы сохранены.

Обнаруженные старые дефекты:

1. Сборка -mfloat-abi=hard -mfpu=neon, но по умолчанию
   configUSE_TASK_FPU_SUPPORT=1, ни одна задача явно не регистрировала FPU;
   сохранялись только D0-D7 и FPSCR. Даже memcpy/код без float может
   использовать NEON. Включён режим 2 для всех задач. Начальный контекст
   и save/restore теперь симметричны: 65 слов (D0-D31 + FPSCR) и флаг.
2. Сильный vApplicationIRQHandler обходил weak FPU wrapper. Сохранение
   D0-D31 и FPSCR перенесено в сам IRQ assembler до вызова C/C++;
   восстанавливается до возможного переключения задачи. Дополнительный
   размер кадра IRQ 264 B (256 B VFP + 8 B для FPSCR/выравнивания).
   Существующие стеки SVC/задач достаточно велики по размеру, но их
   запас следует проверить на аппаратуре.
3. Перед BLX vTaskSwitchContext в SWI/IRQ SP выровнен до 8 B; точный
   SP сохранён в TCB и восстанавливается из TCB. Перед RFE — DSB/ISB.
4. ulPortSetInterruptMask возвращает действительный старый THRESHOLD
   вместо boolean. Clear восстанавливает его и сохраняет текущий CPSR.I,
   а не безусловно включает IRQ. portENABLE_INTERRUPTS передаёт 0xFF.
   StartScheduler оставляет CPSR.I=1 до RFE первого таска. Добавлены
   compiler memory clobber для IRQ/барьеров.
5. C++ IRQ dispatcher игнорирует spurious SIR_IRQ; NEWIRQAGR по-прежнему
   в assembler один раз после возврата. Исправлены комментарии
   AINTC: 64 аппаратных уровней, 0 — наивысший, threshold 0 маскирует все.

Эталон: FreeRTOS-Kernel portable/GCC/ARM_CA9/port.c и portASM.S (полный
VFP task context), с поправкой на AINTC вместо GIC и ARM Cortex-A8.
https://github.com/FreeRTOS/FreeRTOS-Kernel/tree/main/portable/GCC/ARM_CA9

Проверено: синтаксис port.c и FreeRtosInit.cpp (native GCC, ожидаемые
предупреждения при приведении 64-битных host pointers к 32-битным
адресам ARM; для C++ -fpermissive только в native syntax check).
ARM assembler и прошивка на BBB не проверены: нужного toolchain в
окружении нет. Не применять оба overlay одновременно в первом
эксперименте. При непредвиденной регрессии откатить этот overlay,
сохранить USB fix. Причинная связь старых проблем FPU с MSC/Windows
не доказана. Необходим тест переключения задач с VFP/NEON и
длительной IRQ-нагрузкой перед объявлением порта стабильным.
