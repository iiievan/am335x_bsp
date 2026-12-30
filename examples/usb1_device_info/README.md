# USB1 Device Info на BeagleBone Black Rev C

Первый пример USB1 Host для тача MPI7002 с VID:PID `0483:5750`.
Приложение читает Device Descriptor и Configuration Descriptor через `EP0`
в PIO через FIFO, активирует USB-конфигурацию и читает HID Report Descriptor.
Затем опрашивает `Interrupt IN` и выводит координаты MPI7002 в выбранный
канал журнала. Для лабораторного прогона используется Debug и RTT.

## Подключение и запуск

1. Запитай BBB через разъём DC 5 В. Соедини USB-порт тача MPI7002 с
   полноразмерным **USB1 Type-A** на BBB кабелем с линиями данных. Для этого
   теста достаточно USB-подключения панели.
2. Открой **RTT Terminal**, канал 0, в Ozone. Для `AM335X_USB1_LOG=UART0`
   или `BOTH` используй UART0 115200, 8N1, flow control None. Подключи GND
   адаптера USB–TTL 3,3 В к J1.1, а RX к J1.5 на BBB. Провод питания адаптера
   оставь свободным. [Распиновка J1 и разъёмы BBB](https://docs.beagleboard.org/boards/beaglebone/black/ch07.html).
3. Запусти приложение. После строки `VBUS valid` оно ждёт подключения до
   15 секунд. Можно подключить панель до включения платы. После строки
   `Waiting for MPI7002 touch reports` коснись четырёх углов, проведи пальцем
   и отпусти. Для повторного подключения запусти пример заново.

| Способ | Что использовать |
|---|---|
| Ozone и J-Link | [Проект Debug](ozone/am335x_usb1_device_info.jdebug) или [RelWithDebInfo](ozone/am335x_usb1_device_info_relwithdebinfo.jdebug), затем **Download & Reset** и **Go** |
| microSD | Пара `MLO` и `APP.BIN` из `cmake_build_release/usb1_device_info/` или `cmake_build_relwithdebinfo/usb1_device_info/`. [Подготовка карты](../../tools/START_HERE.md) |
| OpenOCD после загрузки с microSD | `openocd_attach.cmd usb1_device_info` или `./openocd_attach.sh usb1_device_info`. Загрузи символы из ELF той же сборки. Для выхода из GDB введи `detach`, затем `quit`. [Памятка](../../docs/OPENOCD_GDB.md) |

Для пересборки в VS Code выбери **AM335x Debug**, **AM335x Release**
или **AM335x RelWithDebInfo**, затем цель `am335x_usb1_device_info`.
В Debug получишь ELF. В Release и RelWithDebInfo CMake упакует пару файлов
для microSD. RelWithDebInfo также оставляет ELF с символами.
| Параметр CMake | По умолчанию | Назначение |
|---|---|---|
| `AM335X_USB1_LOG` | `RTT` при включённом RTT-бэкенде, иначе `UART0` | Канал `RTT`, `UART0` или `BOTH` |
| `AM335X_USB1_TOUCH_RAW` | `ON` | Добавлять сырые байты к строке с разобранными полями |
| `AM335X_USB1_DCACHE` | `ON` | D-cache для DDR. При `OFF` сохраняется плоская карта MMU с выключенным D-cache |

Для сборки из командной строки доступны готовые пары пресетов.

| Конфигурация | Настройка | Сборка USB1 Device Info |
|---|---|---|
| Debug | `cmake --preset debug` | `cmake --build --preset usb1-device-info-debug` |
| Release | `cmake --preset release` | `cmake --build --preset usb1-device-info-release` |
| RelWithDebInfo | `cmake --preset relwithdebinfo` | `cmake --build --preset usb1-device-info-relwithdebinfo` |

## Что происходит на шине

| Шаг | Что проверить в журнале |
|---|---|
| PER DPLL, PHY USB1, принудительная A-роль и включение VBUS | `USB1 Host session started`, затем `VBUS valid, DRVVBUS=1`. При сбое питания до начала обмена появится `USB1 VBUS fault before EP0 ... restarting session 1/3` |
| Подключение, устойчивое 250 мс, затем ожидание `DEVCTL.HOSTMODE=1` до 1 с | При первом тайм-ауте возможен `HOSTMODE timeout ... restarting session 1/1`. При подключении без события `CONNECT` появится `USB1 attach confirmed by stable DEVCTL=…` |
| Сброс шины 50 мс и восстановление 20 мс | `Device attached, reset complete` и определённая скорость |
| `GET_DESCRIPTOR(Device)`, адрес 0, длина 8 | `EP0 bMaxPacketSize0=…` |
| `SET_ADDRESS(1)` со статусом IN, затем `GET_DESCRIPTOR(Device)` по адресу 1, длина 18 | `Device descriptor: VID:PID=0483:5750` и строка с сырыми байтами |
| `GET_DESCRIPTOR(Configuration)`, индекс 0, сначала 9 байт, затем `wTotalLength` | `Configuration Descriptor` с полями `bNumInterfaces` и `bConfigurationValue` |
| Разбор конфигурации MPI7002 | `MPI7002 HID` с номером интерфейса, альтернативной настройкой и длиной Report Descriptor, затем `MPI7002 Interrupt IN` с `bEndpointAddress`, `wMaxPacketSize` и `bInterval` |
| `SET_CONFIGURATION` с `bConfigurationValue` в `wValue`, статус IN | `SET_CONFIGURATION(1) OK` |
| `GET_DESCRIPTOR(Report)` с получателем Interface, `wValue=0x2200` и номером интерфейса в `wIndex` | `GET_DESCRIPTOR(Report) interface=0 length=124`, затем строки `HID Report Descriptor [0000]` и далее по смещениям |
| Настройка FIFO и периодического приёма на локальном RX EP1 | `Interrupt IN 0x81 -> local RX EP1, max=16 interval=1 frame(s)`, затем `Waiting for MPI7002 touch reports` |
| Чтение входных пакетов и разбор Report ID 1 | `[touch] rid=1 tip=… id=… x=… y=… pressure=… scan_ticks=… contacts=…` |

Первый корректный пакет и изменения `tip`, `id`, `x`, `y`, `pressure`
или `contacts` попадают в лог. `scan_ticks` печатается в этих строках
как метка времени. Повтор пакета с новой меткой времени при неизменном
касании отдельной строки не создаёт.

`Usb1HostPort` выполняет обмен через EP0. `DeviceEnumerator` передаёт
считанную конфигурацию классу [`Mpi7002`](../../src/drivers/touch_sensors/Mpi7002.hpp),
который проверяет границы дескрипторов и связывает точки `Interrupt IN` с
интерфейсами. Номер интерфейса, длина Report Descriptor и параметры точки
берутся из дескрипторов панели с `bAlternateSetting=0`. Перед опросом
`Mpi7002` сверяет все 124 байта с дескриптором, считанным на BBB.
`TouchReport` разбирает 11-байтовые входные пакеты с Report ID 1.
X и Y выводятся в логических единицах панели (`0…1024` и `0…600`), один
тик `scan_ticks` равен 100 мкс. `tip=1` означает касание, `tip=0` — отсутствие
касания в записи данного контакта.

При запуске код опрашивает `IRQSTATRAW1` USB1 и подтверждает события
подключения и отключения записью единиц в `IRQSTAT1`. Линия USBINT1 в AINTC
замаскирована. На каждую стадию EP0 отведено до 500 мс. При ошибке в журнале
видны стадия, причина и снимки `IRQ0`, `IRQ1`, `DEVCTL`, `POWER`,
`DRVVBUS`, `CSR0`, `MODE` и `UTMI`. После перечисления порт опрашивает
`HOST_RXCSR` и читает FIFO до отключения устройства или ошибки. Пока панель
отвечает NAK, опрос продолжается без сообщений об ошибке.

## Диагностика VBUS и холодный запуск

При горячем подключении MPI7002 до сброса шины наблюдался
`IRQ1=0x180` (`VBUS_ERROR` и изменение `DRVVBUS`). При
`DEVCTL=0x90` сессия уже завершена, а компаратор показывает VBUS
между `AValid` и `VBUSValid`. На осциллограмме VBUS на `FB8.1`
начинал падать примерно за 3 мкс до спада `DRVVBUS` на `R53`.
В контрольных прогонах мышь Logitech B100 (`046D:C077`) стабильно
проходила EP0 с первой попытки. Это согласуется с гипотезой о
броске тока при подключении панели.

### Почему три повтора

С одним перезапуском тач иногда успешно проходил EP0, а иногда
проба завершалась на повторном `VBUS_ERROR`. По примеру ядра Linux
MUSB лимит для USB1 увеличили до **трёх перезапусков после исходного
запуска сессии**. Это даёт порту несколько попыток восстановить
питание при кратковременной просадке и ограничивает число повторных
включений при устойчивом сбое. [Лимит в Linux MUSB](https://codebrowser.dev/linux/linux/drivers/usb/musb/musb_core.h.html#350)
и [обработка VBUS_ERROR](https://codebrowser.dev/linux/linux/drivers/usb/musb/musb_core.c.html#786).

Для каждого перезапуска до начала обмена EP0 пример
сбрасывает `DEVCTL.SESSION`, ждёт до 500 мс, пока `DRVVBUS=0` и VBUS
ниже `AValid`, и выдерживает ещё 100 мс с выключенным портом. Если эти
условия сохраняются, пример сбрасывает обвязку USB1 и запускает сессию.
Если VBUS остаётся высоким, повтор прекращается. При тайм-ауте ожидания
`HOSTMODE` допускается один перезапуск, если восстановление ещё не проводилось.

После восстановления от `VBUS_ERROR` перед новым сбросом шины должны
пройти 600 мс с валидным VBUS и включённым `DRVVBUS`. Устойчивость
подключения в течение 250 мс проверяется параллельно. Журнал выводит
`USB1 VBUS stable for 600 ms after recovery`, когда выполнены оба условия.
При повторном сбое питания до EP0 расходуется следующая попытка из того
же бюджета. После трёх перезапусков очередной сбой завершает пробу
с `USB1 VBUS fault; recovery attempts exhausted`. Для подключения
с первой попытки действует штатная выдержка 250 мс.

В прогонах после восстановления VBUS и с заранее подключённой панелью
после 15 с читалось `DEVCTL=0x5D`: сессия активна, VBUS валиден, установлены
`HOSTMODE` и `FSDEV`. Если нового события `CONNECT` нет, с первого запуска
сессии пример принимает ровно один стабильный в течение 250 мс флаг
`DEVCTL.FSDEV` или `DEVCTL.LSDEV` при активном питании порта и роли Host A.
После `DISCONNECT` живые флаги снова учитываются, когда порт покажет
состояние без устройства. Далее идут штатный сброс шины и запросы EP0.

Для проверки запусти Debug через Ozone или запиши пару `MLO` и
`APP.BIN` на microSD. Запитай BBB через DC 5 В, дождись `VBUS valid`
и подключи тач в пределах 15 секунд. Сообщение `EP0 probe OK` подтверждает
чтение Device Descriptor. После него ищи `MPI7002 Configuration Descriptor OK`,
`SET_CONFIGURATION(1) OK`, дамп HID Report Descriptor и строки `[touch]`
в выбранном канале журнала.

Регистры описаны в [USB.hpp](../../src/regs/USB.hpp).
Последовательности SETUP, DATA IN и STATUS приведены в
[TI AM335x TRM, §16.2.8.2](https://www.ti.com/lit/ug/spruh73q/spruh73q.pdf#page=2587).

## Проверка на BBB Rev C

С панелью, подключённой до запуска, `GET_DESCRIPTOR(Configuration)` прошёл
в Debug, RelWithDebInfo и Release с microSD. Во всех трёх прогонах считано
34 байта, `bConfigurationValue=1`, HID-интерфейс 0 с `bAlternateSetting=0`.
Панель объявила `Interrupt IN 0x81`, `wMaxPacketSize=16`, `bInterval=1`
и длину Report Descriptor 124 байта. При `bMaxPacketSize0=64` ожидаемый
ответ на `GET_DESCRIPTOR(Report)` занимает два пакета данных, 64 и 60 байт.
Полные 124 байта Report Descriptor также считаны на BBB в Debug.
Опрос `0x81` с касанием и отпусканием проверен на модели MUSB.

Ниже приведены фрагменты трёх успешных прогонов с MPI7002 до добавления
чтения Configuration Descriptor. Во всех трёх случаях сработал первый
повтор (`1/3`), после возврата VBUS
прошло 600 мс, затем хост назначил адрес и прочитал все 18 байт
Device Descriptor по EP0. Успех на втором и третьем повторах и
остановку после исчерпания лимита проверили на модели регистров.

### Debug

```text
[    0.010]: [I][usb1]: USB1 Host session started (USBSS=4EA2080D WRAP=4EA20800 MODE=080)
[    0.063]: [I][usb1]: VBUS valid, DRVVBUS=1; waiting for attach (15 s)
[    6.386]: [W][usb1]: USB1 VBUS fault before EP0 (DEVCTL=90 IRQ1=00000180 DRVVBUS=0), restarting session 1/3
[    6.523]: [I][usb1]: USB1 Host session started (USBSS=4EA2080D WRAP=4EA20800 MODE=080)
[    6.576]: [I][usb1]: VBUS valid, DRVVBUS=1; waiting for attach (15 s)
[    7.176]: [I][usb1]: USB1 VBUS stable for 600 ms after recovery
[    7.252]: [I][usb1]: Device attached, reset complete, full-speed (DEVCTL=5D POWER=60)
[    7.261]: [I][usb1]: GET_DESCRIPTOR(Device, 8) at address 0
[    7.267]: [I][usb1]: EP0 bMaxPacketSize0=64; SET_ADDRESS(1)
[    7.277]: [I][usb1]: GET_DESCRIPTOR(Device, 18) at address 1
[    7.284]: [I][usb1]: Device descriptor: VID:PID=0483:5750 bcdUSB=0200 bNumConfigurations=1
[    7.293]: [I][usb1]: Device descriptor raw: 12 01 00 02 00 00 00 40 83 04 50 57 00 02 01 02 03 01
[    7.303]: [I][usb1]: MPI7002 touch 0483:5750: EP0 probe OK
```

### RelWithDebInfo

```text
[    0.009]: [I][usb1]: USB1 Host session started (USBSS=4EA2080D WRAP=4EA20800 MODE=080)
[    0.061]: [I][usb1]: VBUS valid, DRVVBUS=1; waiting for attach (15 s)
[    4.920]: [W][usb1]: USB1 VBUS fault before EP0 (DEVCTL=90 IRQ1=00000180 DRVVBUS=0), restarting session 1/3
[    5.056]: [I][usb1]: USB1 Host session started (USBSS=4EA2080D WRAP=4EA20800 MODE=080)
[    5.109]: [I][usb1]: VBUS valid, DRVVBUS=1; waiting for attach (15 s)
[    5.709]: [I][usb1]: USB1 VBUS stable for 600 ms after recovery
[    5.785]: [I][usb1]: Device attached, reset complete, full-speed (DEVCTL=5D POWER=60)
[    5.794]: [I][usb1]: GET_DESCRIPTOR(Device, 8) at address 0
[    5.800]: [I][usb1]: EP0 bMaxPacketSize0=64; SET_ADDRESS(1)
[    5.810]: [I][usb1]: GET_DESCRIPTOR(Device, 18) at address 1
[    5.816]: [I][usb1]: Device descriptor: VID:PID=0483:5750 bcdUSB=0200 bNumConfigurations=1
[    5.826]: [I][usb1]: Device descriptor raw: 12 01 00 02 00 00 00 40 83 04 50 57 00 02 01 02 03 01
[    5.836]: [I][usb1]: MPI7002 touch 0483:5750: EP0 probe OK
```

### Release с microSD, UART0

Загрузчик прочитал `APP.BIN`, проверил CRC и передал управление
приложению в DDR по адресу `0x80000000`. В журнале приложения
отсчёт времени начинается заново.

```text
bootloader started...
UART0 initialized...
[    0.048]:    [I][brd_ini]:   DDR initialization successful!
[    0.081]:    [I][sd_boot]:   Mounting microSD on MMC0
[    0.127]:    [I][sd_boot]:   FAT mounted; opening 0:/APP.BIN
[    0.156]:    [I][sd_boot]:   Loading APP.BIN: 83104 bytes to 0x80000000
[    0.525]:    [I][sd_boot]:   APP.BIN CRC OK; starting application at 0x80000000
...
[    0.010]:    [I][usb1]:      USB1 Host session started (USBSS=4EA2080D WRAP=4EA20800 MODE=080)
[    0.062]:    [I][usb1]:      VBUS valid, DRVVBUS=1; waiting for attach (15 s)
[    6.622]:    [W][usb1]:      USB1 VBUS fault before EP0 (DEVCTL=90 IRQ1=00000180 DRVVBUS=0), restarting session 1/3
[    6.759]:    [I][usb1]:      USB1 Host session started (USBSS=4EA2080D WRAP=4EA20800 MODE=080)
[    6.812]:    [I][usb1]:      VBUS valid, DRVVBUS=1; waiting for attach (15 s)
[    7.412]:    [I][usb1]:      USB1 VBUS stable for 600 ms after recovery
[    7.489]:    [I][usb1]:      Device attached, reset complete, full-speed (DEVCTL=5D POWER=60)
[    7.499]:    [I][usb1]:      GET_DESCRIPTOR(Device, 8) at address 0
[    7.507]:    [I][usb1]:      EP0 bMaxPacketSize0=64; SET_ADDRESS(1)
[    7.518]:    [I][usb1]:      GET_DESCRIPTOR(Device, 18) at address 1
[    7.525]:    [I][usb1]:      Device descriptor: VID:PID=0483:5750 bcdUSB=0200 bNumConfigurations=1
[    7.536]:    [I][usb1]:      Device descriptor raw: 12 01 00 02 00 00 00 40 83 04 50 57 00 02 01 02 03 01
[    7.548]:    [I][usb1]:      MPI7002 touch 0483:5750: EP0 probe OK
```
