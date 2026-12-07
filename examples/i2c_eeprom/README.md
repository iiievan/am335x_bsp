# i2c_eeprom — диагностика I²C на BeagleBone Black

Пример проверяет обмен по I²C с прерываниями на частотах 100 и 400 кГц. Он читает
заголовок встроенной EEPROM, выводит модель, ревизию и серийный номер BBB,
читает несколько регистров PMIC и HDMI-передатчика и проверяет четыре
адреса EEPROM плат расширения. Приложение работает в DDR и пишет лог в RTT, канал 0.

## Поддерживаемые скорости

| Режим AM335x | Частота SCL в примере | Аппаратная проверка |
|---|---:|---|
| Standard-mode | 100 кГц | Подтверждено на BBB Rev C с Repliclay и без него |
| Fast-mode | 400 кГц | Подтверждено на BBB Rev C с Repliclay и без него |

TI указывает для AM335x Standard-mode до 100 кГц и Fast-mode до 400 кГц.
Меняя делители, можно получить промежуточные частоты, например 50 и
200 кГц. HAL сейчас задаёт две номинальные частоты через `Speed::Standard`
и `Speed::Fast`. [TI AM335x, §1.1 и §7.8](https://www.ti.com/lit/ds/symlink/am3358.pdf).

Fast-mode Plus (1 МГц) и High-speed mode (3,4 МГц) выходят за паспортный
диапазон AM335x. CAT24C256 поддерживает 1 МГц, а предел SCL для TPS65217
составляет 400 кГц.
[Спецификация I²C](https://www.nxp.com/docs/en/user-guide/UM10204.pdf) ·
[Документация BeagleBone Black](https://docs.beagleboard.org/boards/beaglebone/black/ch08.html) ·
[TI TPS65217, §7.6](https://www.ti.com/lit/ds/symlink/tps65217.pdf).

## Сборка и запуск

В VS Code выбери одну из конфигураций ниже и собери цель
`am335x_i2c_eeprom`. Build Preset оставь **[Default]**.
[Общая инструкция по сборке](../../START_HERE.md).

| Конфигурация | Каталог от корня BSP | Что использовать |
|---|---|---|
| **AM335x Debug** | `cmake_build_debug/i2c_eeprom/` | `am335x_i2c_eeprom.elf` для Ozone |
| **AM335x Release** | `cmake_build_release/i2c_eeprom/` | `MLO` и `APP.BIN` для microSD |
| **AM335x RelWithDebInfo** | `cmake_build_relwithdebinfo/i2c_eeprom/` | Та же пара файлов для microSD и ELF с символами для Ozone |

- **Debug.** Подключи J-Link, открой [проект Ozone](ozone/am335x_i2c_eeprom.jdebug)
  и выбери **Download & Reset**. Открой **RTT Terminal** и продолжи выполнение.
  Скрипт J-Link подготовит DDR, Ozone загрузит туда ELF.
- **Release.** [Подготовь карту и скопируй MLO и APP.BIN из одной сборки](../../tools/START_HERE.md).
  После запуска плата непрерывно чередует две скорости. Лог доступен по RTT.
- **RelWithDebInfo.** Для прямой загрузки ELF по JTAG открой
  [проект Ozone](ozone/am335x_i2c_eeprom_relwithdebinfo.jdebug) и выбери
  **Download & Reset**. Для подключения после загрузки с microSD запусти
  `openocd_attach.cmd i2c_eeprom` или `./openocd_attach.sh i2c_eeprom`.
  [Памятка по OpenOCD и GDB](../../OPENOCD_GDB.md).

Если используешь другой J-Link, укажи его серийный номер в `Project.SetHostIF`
нужного проекта Ozone. Для отладки с исходниками собери ELF из своей копии BSP.

## Как читать результат

На каждом проходе пример настраивает I²C0 и I²C2 на одну частоту,
выполняет чтение, печатает итог и ждёт одну секунду по системному таймеру.
После 400 кГц цикл возвращается к 100 кГц. Ошибка одного прохода
сохраняется в логе, и цикл продолжает проверку на следующей частоте.

Строка `Board EEPROM: PASS` означает, что пример прочитал заголовок EEPROM
на I²C0 и проверил его сигнатуру. Для EEPROM на I²C2 ориентируйся на её адрес
и следующий за ним дамп. [Фрагменты RTT с платой расширения и без неё](#cape-rtt).

## Самопроверка ошибок на плате

В VS Code выбери пресет **AM335x Debug**. Нажми `Ctrl+Shift+P`, открой
**CMake: Edit CMake Cache (UI)** и выставь `AM335X_I2C_EEPROM_FAULT_DEMO` в `ON`.
Сохрани, собери `am335x_i2c_eeprom` и загрузи новый ELF через **Download & Reset**
в Ozone. Если переменная ещё не появилась, сначала выполни **CMake: Configure**.
[Редактор кэша CMake Tools](https://github.com/microsoft/vscode-cmake-tools/releases).

Значение по умолчанию — `ON` в новой сборке. Если кэш выбранного пресета
уже содержит `OFF`, измени значение в редакторе. После каждого запуска
или сброса пример однократно проверяет AERR, принудительный IRQ AL и NACK на 100 кГц.
Проверку FIFO он повторяет на обеих скоростях.
Состояние каждого теста выводится отдельной строкой.

- **I²C0, `0x50`.** Пример запускает однобайтовое чтение EEPROM и
  временно маскирует только IRQ I²C0. Проверяет завершение STOP по
  `I2C_CON` и `BB`, а готовность байта по `RRDY` или `BUFSTAT.RXSTAT`.
  Затем читает полученный байт и обращается к пустому RX FIFO. AM335x
  выставляет `AERR`, а штатный ISR HAL возвращает `ACCESS_ERROR`.
  Сразу после этого обычное чтение заголовка EEPROM проверяет
  восстановление. [AM335x TRM, §21.3.11 и таблица 21-12](https://www.ti.com/lit/ug/spruh73q/spruh73q.pdf).
- **I²C2, `0x57`.** Однобайтовое чтение со свободного адреса вызывает
  настоящий `NACK`. Если по этому адресу есть устройство и оно ответило,
  результат проверки — `SKIP`.

После `ACCESS_ERROR` следующее чтение вернуло все 64 байта EEPROM BBB.
На I²C2 после принудительного AL и переинициализации контроллера первый
запрос по `0x57` дал ожидаемый NACK. При сбое RX-теста строка `FAIL`
содержит снимок регистров подготовительной фазы (`setup RAW`, `CON` и
`BUFSTAT`). [Аппаратные логи обеих проверок](#cape-rtt).

Содержимое EEPROM при проверках сохраняется. Для прогона без самопроверки выставь
`AM335X_I2C_EEPROM_FAULT_DEMO=OFF` в настройках CMake и пересобери пример.

### Проверка FIFO и счётчиков ISR

Обычный проход читает эталонные 64 байта из EEPROM BBB с порогом 1. ISR
считает обращения к DATA раздельно по направлениям и запоминает события,
по которым действительно передавал байты. Все сообщения RTT печатаются в основном цикле.
После проверки сигнатуры пример выводит такую строку.

```text
EEPROM IRQ bytes: TX=2 RX=64 signature=OK events=0018 PASS
```

С включённым `AM335X_I2C_EEPROM_FAULT_DEMO` пример переключает I²C0 на порог
4 байта и повторяет чтение с того же смещения. Два байта смещения передаются
по XDR в короткой TX-фазе. Передача этих двух байтов задаёт адрес чтения EEPROM.
Следующая фаза принимает данные через repeated START. Первое чтение проверяет
целое число групп, второе — группу из четырёх и остаток из трёх байтов.

| Длина чтения | Байты TX / RX | Обслуженные флаги | Критерий |
|---|---|---|---|
| 64 | 2 / 64 | XDR, RRDY | Все 64 байта совпадают с эталоном |
| 7 | 2 / 7 | XDR, RRDY, RDR | Первые 7 байт совпадают с эталоном |

У каждой строки `FIFO4` свой результат. Значения `XDR=1`, `RRDY=1`
и `RDR=1` обозначают факт обслуживания, а `TX` и `RX` — количество байтов.
Общий итог `Board EEPROM` относится к обычному чтению встроенной EEPROM.
После исправления оба чтения прошли на 100 и 400 кГц с Repliclay и без него.

На BBB в первом прогоне 64 байта проходили на обеих частотах. При 400 кГц
проходил и тест на 7 байт. При 100 кГц HAL возвращал `RECEIVE_OVERRUN`
с `TX=2 RX=7` и `RAW=2104` (RDR, BF, ARDY). На модели эту последовательность
воспроизвёл повторный RDR после чтения последнего байта, когда `RXSTAT=0`.
HAL подтверждает такой RDR без чтения DATA и учитывает ARDY для завершения
запроса. Если количество байтов в FIFO превышает оставшееся место в буфере,
HAL возвращает `RECEIVE_OVERRUN`.

В HAL порог задаётся как `master.init(speed, 4)`. Допустимы 1–4 байта,
по умолчанию 1. EDMA для этого режима не используется. Описание FIFO
и его обслуживания приведено в [AM335x TRM, §21.3.14](https://www.ti.com/lit/ug/spruh73q/spruh73q.pdf).

### Проверка потери арбитража

**Принудительный IRQ через SSB.** При включённом FAULT_DEMO перед опросом cape пример использует
`I2C_SYSTEST.SSB` на свободной I²C2. Он разрешает только AL и проверяет
приход IRQ в тестовый обработчик AINTC. Признак успеха —
`I2C2 AL forced IRQ: PASS` с `masked=0001`. На BBB при этом наблюдалось
`raised=7FFF`. Среди установленных SSB флагов был ROVR, и первый запрос
на `0x57` возвращал `RECEIVE_OVERRUN` с `IRQ_RAW=1800`.
Теперь после SSB пример восстанавливает обычный обработчик и
переинициализирует I²C2 перед проверкой NACK. Сброс контроллера очищает ROVR.
При ошибке сброса пример пишет `I2C2 reset after SSB` со статусом.
[AM335x TRM, таблица 21-12](https://www.ti.com/lit/ug/spruh73q/spruh73q.pdf).

Реакция HAL на AL во время активной транзакции отдельно проверяется в
`tests/i2c/master_irq_test.cpp` и в стендовом режиме ниже.

**С внешним участником.** Опция `AM335X_I2C_EEPROM_EXTERNAL_AL` по умолчанию
выключена. Для стенда со свободной I²C2 подключи второй контроллер с open-drain
SDA/SCL и совместимыми уровнями 3,3 В к P9.20 (SDA), P9.19 (SCL) и общей GND.
Для проверки данных после коллизии на этой шине можно оставить EEPROM на
`0x54`. Адрес `0x3F` должен быть свободен. Включи опцию в кэше CMake,
пересобери и загрузи ELF. В каждом проходе на 100 кГц пример проверяет исходный
NACK по `0x3F`, затем 10 секунд посылает запросы чтения. После строки
`arm injector now` запусти `lose_arbitration` на **внешнем** Linux GPIO-инжекторе.
[Подготовка Linux-инжектора и параметр длительности](https://www.kernel.org/doc/html/latest/i2c/gpio-fault-injection.html).

`external AL: PASS` требует, чтобы штатный HAL вернул `ARBITRATION_LOST`
с битом AL в RAW и после освобождения шины получил исходный NACK по `0x3F`.
Если перед тестом прочиталась EEPROM на `0x54`, отдельная строка показывает
результат повторного чтения и сравнения 16 байтов. При отсутствии эталона
выводится SKIP. `NOT OBSERVED` означает, что за окно проверки AL не возник.

**TODO — физический AL на одной BBB.** Если понадобится стендовая проверка
без второго контроллера, добавить отдельный тестовый режим. Снять cape и
подключить свободный GPIO перемычкой к SDA на P9.20. Сохранить режим I²C2
на P9.20 и P9.19. На 100 кГц при чтении со свободного адреса `0x3F`
синхронизировать импульс с адресным тактом, на котором I²C2 передаёт единицу.
Вспомогательный GPIO должен уметь только притягивать SDA к нулю и отпускать
линию через вход Hi-Z. Тест считается пройденным, когда HAL возвращает
`ARBITRATION_LOST` с битом AL в RAW, а после освобождения шины повторный
запрос к `0x3F` возвращает `NACK`.
[Распиновка BBB](https://docs.beagleboard.org/boards/beaglebone/black/ch07.html).

## Что читает пример

Все адреса семибитные.

| Шина | Адрес | Устройство | Данные |
|---|---|---|---|
| I²C0 | `0x50` | EEPROM BeagleBone Black | Первые 64 байта. Начало исправного заголовка — `AA 55 33 EE` |
| I²C0 | `0x24` | TPS65217 | `CHIPID` (`0x00`) и `STATUS` (`0x0A`) |
| I²C0 | `0x34` | TDA19988, CEC | Состояние HPD/RXSENS, регистр `0xFE` |
| I²C0 | `0x70` | TDA19988, HDMI | Версия из регистров `0x00` и `0x02` страницы 0. Выбор страницы идёт через `0xFF` |
| I²C2 | `0x54`–`0x57` | EEPROM плат расширения | Первые 16 байт с каждого адреса, который ответил |

При чтении EEPROM HAL посылает 16-битное смещение старшим байтом вперёд,
затем выполняет repeated START, читает данные и посылает STOP. Содержимое
EEPROM не меняется. Спящая HDMI-часть TDA19988 может ответить `NACK` на `0x70`.

## С платой расширения и без неё

В обоих случаях собирается одна и та же прошивка. **Без cape** при свободной
I²C2 ожидается `no ACK` для `0x54`–`0x57`. Драйвер завершает обмен и переходит
к следующему адресу. При занятой шине или тайм-ауте пример напечатает статус
ошибки с `IRQ_RAW`. Итог `Board EEPROM: PASS` подтверждает чтение и сигнатуру
встроенной EEPROM на I²C0.

**С Repliclay v1.0** EEPROM DD26 (CAT24C256) ожидается по `0x54`.
Сети `I2C2_SDA` и `I2C2_SCL` в `struct.NET` идут к XP19-20 и XP19-19
соответственно.

![BeagleBone Black с установленным Repliclay cape и подключённым JTAG](pictures/repliclay_cape.webp)

[Открытый проект Repliclay v1.0 для Altium Designer](https://github.com/iiievan/repliclay_hw).

По нетлисту платы адресные входы PCA9685 (DD27) соединены с +5 В,
что соответствует зарезервированному адресу `0x7F`. Пример проверяет
только диапазон адресов EEPROM. Для SDA/SCL DD27 при VDD = 5 В паспортный
минимум VIH составляет 3,5 В. При доработке этой ревизии надо проверить
уровни на шине и назначить допустимый адрес. [Документация PCA9685](https://www.nxp.com/docs/en/data-sheet/PCA9685.pdf).

<a id="cape-rtt"></a>

### Аппаратные логи с Repliclay и без него

Выдержки из первых проходов на 100 и 400 кГц после исправлений RDR и SSB.
Оба прогона выполнены с включёнными `AM335X_I2C_EEPROM_FAULT_DEMO` и
`AM335X_I2C_EEPROM_EXTERNAL_AL`. Внешний инжектор не подключался, поэтому
`external AL: NOT OBSERVED` здесь ожидаем. `AL forced IRQ: PASS` подтверждает
доставку принудительного IRQ через AINTC.

**С Repliclay**

```text
[    0.001]: [I][i2c_eeprom]: BeagleBone Black I2C IRQ example in DDR, 100 kHz
[    0.002]: [I][i2c_eeprom]: Forced I2C0 RX FIFO underflow on addr 0x50
[    0.004]: [I][i2c_eeprom]: I2C0 RX underflow: PASS (ACCESS_ERROR, IRQ_RAW=018C)
[    0.016]: [I][i2c_eeprom]: EEPROM IRQ bytes: TX=2 RX=64 signature=OK events=0018 PASS
[    0.018]: [I][i2c_eeprom]: I2C0 EEPROM read after fault demo: PASS
[    0.032]: [I][i2c_eeprom]: FIFO4 len=64 TX=2 RX=64 XDR=1 RRDY=1 RDR=0 match=1 PASS (OK RAW=0000)
[    0.035]: [I][i2c_eeprom]: FIFO4 len=7 TX=2 RX=7 XDR=1 RRDY=1 RDR=1 match=1 PASS (OK RAW=0000)
[    0.036]: [I][i2c_eeprom]: I2C2 AL forced IRQ: PASS (raised=7FFF RAW=63FF masked=0001)
[    0.038]: [I][i2c_eeprom]: I2C2 NACK self-test on addr 0x57
[    0.039]: [I][i2c_eeprom]: I2C2 NACK: PASS (IRQ_RAW=0106)
[    0.042]: [I][i2c_eeprom]: I2C2 external AL: arm injector now (10 s)
[   10.043]: [W][i2c_eeprom]: I2C2 external AL: NOT OBSERVED
[   10.045]: [I][i2c_eeprom]: I2C2 cape EEPROM @0x54, first 16 bytes
[   10.046]: [I][i2c_eeprom]: 0000  41 61 EE 62 43 63 44 64 45 65 46 66 47 67 48 68
[   10.048]: [I][i2c_eeprom]: I2C2 cape EEPROM @0x55: no ACK
[   10.049]: [I][i2c_eeprom]: I2C2 cape EEPROM @0x56: no ACK
[   10.050]: [I][i2c_eeprom]: I2C2 cape EEPROM @0x57: no ACK
[   10.051]: [I][i2c_eeprom]: Board EEPROM: PASS on 100 kHz
[   11.052]: [I][i2c_eeprom]: BeagleBone Black I2C IRQ example in DDR, 400 kHz
[   11.059]: [I][i2c_eeprom]: EEPROM IRQ bytes: TX=2 RX=64 signature=OK events=0018 PASS
[   11.068]: [I][i2c_eeprom]: FIFO4 len=64 TX=2 RX=64 XDR=1 RRDY=1 RDR=0 match=1 PASS (OK RAW=0000)
[   11.070]: [I][i2c_eeprom]: FIFO4 len=7 TX=2 RX=7 XDR=1 RRDY=1 RDR=1 match=1 PASS (OK RAW=0000)
[   11.073]: [I][i2c_eeprom]: I2C2 cape EEPROM @0x54, first 16 bytes
[   11.074]: [I][i2c_eeprom]: 0000  41 61 EE 62 43 63 44 64 45 65 46 66 47 67 48 68
[   11.075]: [I][i2c_eeprom]: I2C2 cape EEPROM @0x55: no ACK
[   11.076]: [I][i2c_eeprom]: I2C2 cape EEPROM @0x56: no ACK
[   11.077]: [I][i2c_eeprom]: I2C2 cape EEPROM @0x57: no ACK
[   11.078]: [I][i2c_eeprom]: Board EEPROM: PASS on 400 kHz
```

**Без cape**

```text
[    0.001]: [I][i2c_eeprom]: BeagleBone Black I2C IRQ example in DDR, 100 kHz
[    0.002]: [I][i2c_eeprom]: Forced I2C0 RX FIFO underflow on addr 0x50
[    0.004]: [I][i2c_eeprom]: I2C0 RX underflow: PASS (ACCESS_ERROR, IRQ_RAW=018C)
[    0.016]: [I][i2c_eeprom]: EEPROM IRQ bytes: TX=2 RX=64 signature=OK events=0018 PASS
[    0.018]: [I][i2c_eeprom]: I2C0 EEPROM read after fault demo: PASS
[    0.032]: [I][i2c_eeprom]: FIFO4 len=64 TX=2 RX=64 XDR=1 RRDY=1 RDR=0 match=1 PASS (OK RAW=0000)
[    0.035]: [I][i2c_eeprom]: FIFO4 len=7 TX=2 RX=7 XDR=1 RRDY=1 RDR=1 match=1 PASS (OK RAW=0000)
[    0.036]: [I][i2c_eeprom]: I2C2 AL forced IRQ: PASS (raised=7FFF RAW=63FF masked=0001)
[    0.038]: [I][i2c_eeprom]: I2C2 NACK self-test on addr 0x57
[    0.039]: [I][i2c_eeprom]: I2C2 NACK: PASS (IRQ_RAW=0106)
[    0.040]: [I][i2c_eeprom]: I2C2 external AL: arm injector now (10 s)
[   10.041]: [W][i2c_eeprom]: I2C2 external AL: NOT OBSERVED
[   10.042]: [I][i2c_eeprom]: I2C2 cape EEPROM @0x54: no ACK
[   10.043]: [I][i2c_eeprom]: I2C2 cape EEPROM @0x55: no ACK
[   10.044]: [I][i2c_eeprom]: I2C2 cape EEPROM @0x56: no ACK
[   10.045]: [I][i2c_eeprom]: I2C2 cape EEPROM @0x57: no ACK
[   10.046]: [I][i2c_eeprom]: Board EEPROM: PASS on 100 kHz
[   11.047]: [I][i2c_eeprom]: BeagleBone Black I2C IRQ example in DDR, 400 kHz
[   11.056]: [I][i2c_eeprom]: EEPROM IRQ bytes: TX=2 RX=64 signature=OK events=0018 PASS
[   11.064]: [I][i2c_eeprom]: FIFO4 len=64 TX=2 RX=64 XDR=1 RRDY=1 RDR=0 match=1 PASS (OK RAW=0000)
[   11.066]: [I][i2c_eeprom]: FIFO4 len=7 TX=2 RX=7 XDR=1 RRDY=1 RDR=1 match=1 PASS (OK RAW=0000)
[   11.068]: [I][i2c_eeprom]: I2C2 cape EEPROM @0x54: no ACK
[   11.069]: [I][i2c_eeprom]: I2C2 cape EEPROM @0x55: no ACK
[   11.070]: [I][i2c_eeprom]: I2C2 cape EEPROM @0x56: no ACK
[   11.071]: [I][i2c_eeprom]: I2C2 cape EEPROM @0x57: no ACK
[   11.072]: [I][i2c_eeprom]: Board EEPROM: PASS on 400 kHz
```

### Ошибка TX FIFO на 400 кГц

В первом прогоне с переключением скоростей на BBB Rev C получился
повторяемый сбой при отправке двух байтов смещения для EEPROM.

```text
[    1.026]: [I][i2c_eeprom]: BeagleBone Black I2C IRQ example in DDR, 400 kHz
[    1.027]: [W][i2c_eeprom]: I2C0 board EEPROM @0x50: TRANSMIT_UNDERFLOW (IRQ_RAW=1410)
[    1.038]: [E][i2c_eeprom]: Board EEPROM: FAIL on 400 kHz
```

При повторном прогоне без самопроверки `XUDF` появился вместе с `ARDY`.

```text
[    1.026]: [W][i2c_eeprom]: I2C0 board EEPROM @0x50: TRANSMIT_UNDERFLOW (IRQ_RAW=1404)
[    1.027]: [W][i2c_eeprom]: TPS65217 CHIPID @0x24: TRANSMIT_UNDERFLOW (IRQ_RAW=1404)
[    1.037]: [E][i2c_eeprom]: Board EEPROM: FAIL on 400 kHz
```

В `0x1410` выставлены `BB`, `XUDF` и `XRDY`. HAL по `XRDY` подаёт следующий
байт в `I2C_DATA`, и запись снимает `XUDF`. В `0x1404` вместо `XRDY` выставлен
`ARDY`. Если все байты TX уже переданы контроллеру, HAL завершает фазу по
`ARDY` и для запроса TX+RX запускает repeated START. Прерывание `XUDF`
отключено. Этот флаг используется для диагностики преждевременного
завершения или тайм-аута фазы TX.
[AM335x TRM, таблица 21-12](https://www.ti.com/lit/ug/spruh73q/spruh73q.pdf#page=4608).

### Как воспроизвести статусы в тесте

Тест из `tests/i2c` подаёт флаги в модель регистров и вызывает настоящий
обработчик HAL. Он проверяет пополнение FIFO при `0x1410`, завершение
фазы TX при `0x1404`, приоритет `NACK`, восстановление после ошибок
`XUDF` и `AERR` и успешный следующий запрос.
Запуск из корня BSP под Linux или WSL.

```sh
g++ -std=c++17 -Isrc tests/i2c/master_irq_test.cpp \
    src/hal/I2C/I2C.cpp src/hal/I2C/i2c_interrupt_handlers.cpp \
    -o /tmp/am335x_i2c_irq_test
/tmp/am335x_i2c_irq_test
```

## Как используется HAL

После настройки тактирования, AINTC и pinmux создай
`HAL::I2C::Master{REGS::I2C::AM335x_I2C_0_BASE}` и вызови `init()`.
Базовый адрес определяет тактирование и линию AINTC.

| Контроллер | Базовый адрес | IRQ | Выводы BBB |
|---|---|---:|---|
| I²C0 | `0x44E0B000` | 70 | Внутренняя шина |
| I²C1 | `0x4802A000` | 71 | SDA P9.18, SCL P9.17, mux mode 2 |
| I²C2 | `0x4819C000` | 30 | SDA P9.20, SCL P9.19, mux mode 3 |

Драйвер поддерживает 100 и 400 кГц при входных 48 МГц и адреса
`0x08…0x77`. Байты передаёт ISR. Синхронный `transfer()` принимает
функцию времени в миллисекундах. Она должна обновляться при ожидании.
Для неблокирующего обмена вызывай `start()` и `poll()` из одного контекста.
Один контроллер обрабатывает один запрос за раз. В FreeRTOS общую шину
можно сериализовать мьютексом или обслуживать из задачи-владельца.

Статус ошибки содержит снимок `IRQSTATUS_RAW`. При тайм-ауте обмена
или невосстановимой ошибке FIFO драйвер переинициализирует контроллер. При
потере арбитража STOP не выдаётся. Если шина занята при старте обмена,
драйвер возвращает `BUS_BUSY`.

В [описании регистров I²C](../../src/regs/I2C.hpp) доступны поля `.b`
и доступ целым словом через `.reg`. Размеры и смещения проверяются
при компиляции. HAL подтверждает прерывания через `IRQSTATUS.reg`.
[TI AM335x TRM, глава 21](https://www.ti.com/lit/ug/spruh73q/spruh73q.pdf).
