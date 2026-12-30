# HDMI Mouse («Beagle Paint») на BeagleBone Black Rev C

Интерактивный bare-metal пример, объединяющий вывод **HDMI** (`TDA19988` + `LCDC` в `RGB565`),
хост **USB1** для HID-мыши (проверено на Logitech B100 `046D:C077`) и **дублирующий лог на экране**
во всех трёх конфигурациях сборки (`Debug`, `RelWithDebInfo`, `Release`).

![Beagle Paint в конфигурации Release (microSD, UART0 + LCD log)](pictures/hdmi_mouse_release_uart0.jpg)

---

## Проверенная связка на стенде

| Компонент | Что использовалось при проверке |
|---|---|
| Плата | BeagleBone Black Rev C (`AM335x`, Cortex-A8), HDMI-передатчик NXP `TDA19988` (ID `0x0331`) |
| Питание | Внешнее питание 5 В (на стенде через Repliclay cape / отдельный БП для панели) |
| Дисплей | 7-дюймовая HDMI-панель `MPI7002` (`1024×600`, `60.04 Гц`, PCLK `49 МГц`, `H/V total 1312/622`) |
| USB-мышь | Logitech B100 (`VID:PID = 046D:C077`, Low-Speed `1.5 Мбит/с`, `bMaxPacketSize0 = 8`, `HID Boot Mouse 03/01/02`, `Interrupt IN 0x81`, `maxPacket = 4`, `bInterval = 10` мс, 46-байтный Report Descriptor) |
| microSD (Release) | Карта `SD16G` (SD 2.0, 1-bit bus, 12 МГц), загрузка `MLO` → `0:/APP.BIN` (`115 880` байт, CRC OK) |

---

## Логирование: RTT, UART0 и дублирующий лог на дисплее

Система логирования `src/log/log.c` поддерживает до четырёх параллельных приёмников (`log_sink_t`).
В примере `hdmi_mouse` основной транспорт (`RTT` или `UART0`) выбирается по конфигурации сборки,
а экранный приёмник `ScreenLogSink` активен всегда и дублирует свежие события прямо в шапку `DRAW PAD`.

### Распределение каналов по конфигурациям

| Конфигурация | Основной канал (по умолчанию) | Управление через `AM335X_HDMI_LOG` | Дублирующий канал на дисплее | Бейдж в шапке экрана | Артефакты сборки |
|---|---|---|---|---|---|
| **Debug** (`-O0 -g3`) | `SEGGER RTT` (канал 0, OCMC `0x40300000`) | `RTT` / `UART0` / `BOTH` | Всегда включён (2 строки `I`/`W`/`E`) | `DBG RTT+LCD` *(или `DBG UART0+LCD`, `DBG RTT+UART0+LCD`)* | `am335x_hdmi_mouse.elf` |
| **RelWithDebInfo** (`-Os -g3`) | `SEGGER RTT` (канал 0, OCMC `0x40300000`) | `RTT` / `UART0` / `BOTH` | Всегда включён (2 строки `I`/`W`/`E`) | `RWDI RTT+LCD` *(или `RWDI UART0+LCD`, `RWDI RTT+UART0+LCD`)* | `am335x_hdmi_mouse.elf` + `MLO` / `APP.BIN` |
| **Release** (`-Os -g0`) | **Только `UART0`** (`115200 8N1`, без `SEGGER_RTT`) | Принудительно `RTT=0`, `UART=1` | Всегда включён (2 строки `I`/`W`/`E`) | `REL UART0+LCD` | `MLO` + `APP.BIN` (для microSD) |

* **Почему в `Release` отключён RTT:** автономная прошивка для microSD не должна зависеть от
  подключённого JTAG-отладчика и буфера `SEGGER_RTT` в OCMC. В `examples/hdmi_mouse/CMakeLists.txt`
  при `CMAKE_BUILD_TYPE=Release` принудительно выставляются `AM335X_BAREMETAL_LOG_RTT=0` и
  `AM335X_BAREMETAL_LOG_UART=1` (без линковки `am335x::log_rtt`).
* **Подключение `UART0`:** USB–TTL 3,3 В к разъёму `J1` на BBB — `GND` → `J1.1`, `RX` адаптера → `J1.5` (`TX` BBB),
  питание адаптера не подключать; параметры терминала `115200, 8N1, flow control None`.
* **Защита от мерцаний и тормозов в экранном логе (`ScreenLog.{hpp,cpp}` + `MouseUi.{hpp,cpp}`):**
  1. Внутри коллбэка `LOG_*` приёмник `ScreenLogSink` **не обращается к framebuffer** — он лишь
     сжимает табы/переводы строк и копирует строку в маленький 2-строчный буфер в RAM (вызовы из
     режимов исключений ARM игнорируются, как в `UartSink`).
  2. На экран попадают уровни `INFO`, `WARN` и `ERROR` (цвета: бирюзовый `I`, янтарный `W`, красный `E`).
     Подробная отладочная трассировка `LOG_D` (`USB1 attach #1 ...`) остаётся только в `RTT`/`UART0`
     и не вытесняет полезные строки с дисплея.
  3. Сброс буфера на экран выполняется **только в паузах простоя мыши** (`InterruptInResult::kPending`),
     через `25 мс` после последнего движения/рисования (с потолком задержки `120 мс` при непрерывном
     рисовании), а также по `IdleCallback` во время ожидания подключения устройства в `Usb1HostPort::Connect()`.
  4. Отрисовка текста идёт через посимвольный diff (`DrawTextDiff`) без предварительной заливки фона,
     а при пересечении полосы лога с курсором фон под стрелкой сохраняется попиксельно.

---

## Что на экране и как управлять

* **Верхняя панель статуса:**
  * статус USB1: оранжевый `WAITING USB MOUSE` при отсутствии мыши и зелёный `USB OK #N VID:PID` после энумерации;
  * индикаторы удержания кнопок `[L] [M] [R]` (обновляется только изменившийся бейдж);
  * текущие координаты курсора `X:.... Y:....` (посимвольный diff-вывод).
* **4 интерактивные кнопки (`BTN 1`, `BTN 2`, `BTN 3`, `RESET`):**
  * подсветка рамки при наведении (hover);
  * **ЛКМ** по `BTN 1..3` — переключение `ON`/`OFF` и счётчик кликов `#N`;
  * **ПКМ** по `BTN 1..3` — циклическая смена цвета (`BLUE` → `GREEN` → `AMBER` → `VIOLET` → `CYAN`);
  * **ЛКМ** по `RESET` — сброс всех кнопок, счётчиков, колеса и очистка поля рисования.
* **Шапка `DRAW PAD` + полоса лога:**
  * верхняя строка — подсказка `DRAW PAD  L:CYAN  R:YELLOW  M:CENTER  WHEEL:BRUSH=N` и бейдж сборки/каналов справа;
  * две строки ниже — живой дублирующий лог (`~156` символов в строке при `1024×600`).
* **Поле рисования (`DRAW PAD`) и нижняя шкала `WHEEL`:**
  * **ЛКМ** рисует бирюзовым, **ПКМ** — жёлтым, **СКМ** (нажатие колеса) в любом месте центрирует курсор в `(512, 300)`;
  * **колесо прокрутки** меняет радиус кисти (`1..5`) и двигает инкрементальную шкалу `WHEEL` (обновляется
    только полоса между старым и новым положением бегунка в один проход, без мерцаний);
  * курсор `12×16` перемещается через бесшовный `UpdateCursor()` (сначала рисуется новая позиция, затем
    восстанавливаются неперекрытые пиксели старой — стрелка не пропадает с экрана ни на кадр).

---

## Параметры CMake, сборка и запуск

| Параметр CMake | По умолчанию | Назначение |
|---|---|---|
| `AM335X_HDMI_LOG` | `RTT` (`Debug`/`RelWithDebInfo`), принудительно `UART0` в `Release` | Основной канал лога для не-Release сборок: `RTT`, `UART0` или `BOTH` |
| `AM335X_HDMI_MOUSE_RAW` | `ON` | Добавлять сырые байты пакета `raw=...` в логи мыши |
| `AM335X_HDMI_MOUSE_LOG_MOVES` | `OFF` | При `OFF` логируются клики, колесо, действия UI и hot-plug; при `ON` — каждое перемещение |
| `AM335X_HDMI_MOUSE_BOOT_PROTOCOL` | `OFF` | При `ON` отправляет `SET_PROTOCOL(Boot)` (3 байта без колеса); при `OFF` работает родной Report Protocol (4 байта с колесом) |

### Команды сборки

```bash
# Debug (ELF + Ozone + RTT + LCD)
cmake --preset debug
cmake --build --preset hdmi-mouse-debug

# RelWithDebInfo (ELF + MLO/APP.BIN + Ozone + RTT + LCD)
cmake --preset relwithdebinfo
cmake --build --preset hdmi-mouse-relwithdebinfo

# Release (MLO + APP.BIN для microSD, только UART0 + LCD)
cmake --preset release
cmake --build --preset hdmi-mouse-release
```

### Способы запуска

| Конфигурация | Как запустить |
|---|---|
| **Debug** | Открыть [`ozone/am335x_hdmi_mouse.jdebug`](ozone/am335x_hdmi_mouse.jdebug) → **Download & Reset** → **RTT Terminal** (канал 0) → **Go** |
| **RelWithDebInfo** | Открыть [`ozone/am335x_hdmi_mouse_relwithdebinfo.jdebug`](ozone/am335x_hdmi_mouse_relwithdebinfo.jdebug) → **Download & Reset** → **RTT Terminal** → **Go** *(или записать `MLO` + `APP.BIN` на microSD и подключиться через `openocd_attach.cmd hdmi_mouse`, см. [`OPENOCD_GDB.md`](../../docs/OPENOCD_GDB.md))* |
| **Release** | Скопировать `MLO` и `APP.BIN` из `cmake_build_release/hdmi_mouse/` на microSD, открыть UART0 (`115200 8N1`) и подать питание на BBB и HDMI-панель |

---

## Проверка на железе (фото и живые логи)

### Ожидание подключения мыши (холодный старт без USB)

Если запустить плату без подключённой мыши, интерфейс отрисовывается сразу с оранжевым статусом
`WAITING USB MOUSE`, питание `VBUS` на `USB1` остаётся включённым, а после подключения мыши сессия
автоматически стартует без перезагрузки платы (проверено до 6 горячих переподключений подряд без
сброса `VBUS` и с точным интервалом опроса `10 мс`).

![Ожидание подключения USB-мыши](pictures/hdmi_mouse_waiting_usb.jpg)

---

### 1. Debug (`DBG RTT+LCD`, Ozone + RTT)

![Debug: DBG RTT+LCD с живым 2-строчным логом в шапке DRAW PAD](pictures/hdmi_mouse_debug_rtt.jpg)

```text
[    0.000]: [I][MMU]: Flat mapping active, D-cache off, I-cache on
[    0.001]: [I][hdmi_mouse]: BBB HDMI + USB1 Mouse Interactive Demo (DBG RTT+LCD)
[    0.121]: [I][hdmi_mouse]: TDA19988 ID=0x0331, initial CEC ENAMODS=0x06
[    0.233]: [I][hdmi_mouse]: HPD=1 RX_SENSE=1
[    0.267]: [I][hdmi_mouse]: EDID base OK; extensions=1
[    0.268]: [I][edid]: Display MPI7002, manufacturer=MPI, product=0x7002, EDID 1.3
...
[    0.292]: [I][edid]:   DTD 1024x600p 60.04 Hz, 49000 kHz preferred/native, BSP=yes
[    0.358]: [I][hdmi_mouse]: EDID: extensions accepted 1/1
[    0.359]: [I][hdmi_mouse]: Mode 1024x600, pixel clock requested 49000 kHz, H/V total 1312/622, HDMI
[    1.666]: [I][hdmi_mouse]: LCDC EOF0, pixel clock 49000000 Hz
[    1.889]: [I][hdmi_mouse]: HDMI UI active at 1024x600
[    1.929]: [I][usb1]: USB1 Host session started (USBSS=4EA2080D WRAP=4EA20800 MODE=080 HSENABLE=0)
[    1.981]: [I][usb1]: VBUS valid, DRVVBUS=1; waiting for USB device
[    2.421]: [I][usb1]: Device attached, reset complete, low-speed (DEVCTL=3D POWER=40)
[    2.422]: [D][usb1]: USB1 attach #1 WAIT_HOST_MODE begin t=2351 ms IRQ1=00000100 DEVCTL=3D POWER=40 DRVVBUS=1
[    2.423]: [D][usb1]: USB1 attach #1 RESET_ASSERTED begin t=2351 ms IRQ1=00000100 DEVCTL=3D POWER=48 DRVVBUS=1
[    2.423]: [D][usb1]: USB1 attach #1 RESET_ASSERTED end t=2401 ms IRQ1=00000100 DEVCTL=3D POWER=48 DRVVBUS=1
[    2.424]: [D][usb1]: USB1 attach #1 RESET_RECOVERY end t=2421 ms IRQ1=00000100 DEVCTL=3D POWER=40 DRVVBUS=1
[    2.425]: [I][usb1]: GET_DESCRIPTOR(Device, 8) at address 0
[    2.426]: [I][usb1]: EP0 bMaxPacketSize0=8; SET_ADDRESS(1)
[    2.430]: [I][usb1]: GET_DESCRIPTOR(Device, 18) at address 1
[    2.431]: [I][usb1]: Device descriptor: VID:PID=046D:C077 bcdUSB=0200 bNumConfigurations=1
[    2.432]: [I][usb1]: Device descriptor raw: 12 01 00 02 00 00 00 08 6D 04 77 C0 00 72 01 02 00 01
[    2.433]: [I][hdmi_mouse]: Session #1 attached: low-speed VID:PID=046D:C077 bcdUSB=0200 EP0=8 cfg=1
[    2.436]: [I][hdmi_mouse]: Configuration: wTotalLength=34 bNumInterfaces=1 bConfigurationValue=1 bmAttributes=0xA0 bMaxPower=100 mA
[    2.437]: [I][hdmi_mouse]:   Interface 0 alt=0 class=03/01/02 eps=1 [HID Boot Mouse]
[    2.438]: [I][hdmi_mouse]:   HID bcdHID=0111 numDesc=1 reportDescLen=46
[    2.439]: [I][hdmi_mouse]:   Endpoint 0x81 (Interrupt IN) maxPacket=4 bInterval=10
[    2.440]: [I][hdmi_mouse]: SET_CONFIGURATION(1)
[    2.441]: [I][hdmi_mouse]: GET_DESCRIPTOR(Report) interface=0 length=46
[    2.443]: [I][hdmi_mouse]: HID Report Descriptor [0000]: 05 01 09 02 A1 01 09 01 A1 00 05 09 19 01 29 03
[    2.444]: [I][hdmi_mouse]: HID Report Descriptor [0010]: 15 00 25 01 95 08 75 01 81 02 05 01 09 30 09 31
[    2.445]: [I][hdmi_mouse]: HID Report Descriptor [0020]: 09 38 15 81 25 7F 75 08 95 03 81 06 C0 C0
[    2.447]: [I][hdmi_mouse]: SET_IDLE(interface=0, 0) OK
[    2.447]: [I][usb1]: Interrupt IN 0x81 -> local RX EP1, max=4 interval=10 frame(s)
[    2.513]: [I][hdmi_mouse]: Session #1 GUI cursor ready (VID:PID=046D:C077)
...
[   41.395]: [I][hdmi_mouse]: UI BTN 3 -> ON (color=AMBER clicks=1)
[   41.396]: [I][mouse]: btn=L-- [L:DOWN] dx=+0 dy=+0 wh=+0 pos=(720,122) wh_tot=0 raw=01 00 00 00
[   41.454]: [I][mouse]: btn=--- [L:UP] dx=+0 dy=+0 wh=+0 pos=(720,122) wh_tot=0 raw=00 00 00 00
[   42.105]: [I][hdmi_mouse]: UI BTN 2 -> ON (color=GREEN clicks=1)
[   42.106]: [I][mouse]: btn=L-- [L:DOWN] dx=+0 dy=+0 wh=+0 pos=(446,93) wh_tot=0 raw=01 00 00 00
[   42.225]: [I][mouse]: btn=--- [L:UP] dx=+0 dy=+0 wh=+0 pos=(446,93) wh_tot=0 raw=00 00 00 00
...
[   48.163]: [I][mouse]: btn=--- dx=+0 dy=+0 wh=+1 pos=(738,322) wh_tot=1 raw=00 00 00 01
[   48.184]: [I][mouse]: btn=--- dx=+0 dy=+0 wh=+1 pos=(738,322) wh_tot=2 raw=00 00 00 01
[   48.218]: [I][mouse]: btn=--- dx=+0 dy=+0 wh=+1 pos=(738,322) wh_tot=3 raw=00 00 00 01
[   48.254]: [I][mouse]: btn=--- dx=+0 dy=+0 wh=+1 pos=(738,322) wh_tot=4 raw=00 00 00 01
[   48.583]: [I][mouse]: btn=L-- [L:DOWN] dx=+0 dy=+0 wh=+0 pos=(738,322) wh_tot=4 raw=01 00 00 00
[   49.504]: [I][mouse]: btn=--- [L:UP] dx=+0 dy=+0 wh=+0 pos=(823,344) wh_tot=4 raw=00 00 00 00
```

---

### 2. RelWithDebInfo (`RWDI RTT+LCD`, Ozone + RTT)

![RelWithDebInfo: RWDI RTT+LCD, все три кнопки ON, колесо -14, кисть 1](pictures/hdmi_mouse_rwdi_rtt.jpg)

```text
[    0.000]: [I][MMU]: Flat mapping active, D-cache off, I-cache on
[    0.120]: [I][hdmi_mouse]: TDA19988 ID=0x0331, initial CEC ENAMODS=0x06
[    0.231]: [I][hdmi_mouse]: HPD=1 RX_SENSE=1
[    0.263]: [I][hdmi_mouse]: EDID base OK; extensions=1
[    0.264]: [I][edid]: Display MPI7002, manufacturer=MPI, product=0x7002, EDID 1.3
...
[    0.328]: [I][hdmi_mouse]: EDID: extensions accepted 1/1
[    0.329]: [I][hdmi_mouse]: Mode 1024x600, pixel clock requested 49000 kHz, H/V total 1312/622, HDMI
[    0.380]: [I][hdmi_mouse]: LCDC EOF0, pixel clock 49000000 Hz
[    0.600]: [I][hdmi_mouse]: HDMI UI active at 1024x600
[    0.602]: [I][usb1]: USB1 Host session started (USBSS=4EA2080D WRAP=4EA20800 MODE=080 HSENABLE=0)
[    0.654]: [I][usb1]: VBUS valid, DRVVBUS=1; waiting for USB device
[    1.094]: [I][usb1]: Device attached, reset complete, low-speed (DEVCTL=3D POWER=40)
[    1.094]: [I][usb1]: GET_DESCRIPTOR(Device, 8) at address 0
[    1.095]: [I][usb1]: EP0 bMaxPacketSize0=8; SET_ADDRESS(1)
[    1.098]: [I][usb1]: Device descriptor: VID:PID=046D:C077 bcdUSB=0200 bNumConfigurations=1
[    1.103]: [I][hdmi_mouse]: SET_CONFIGURATION(1)
[    1.104]: [I][hdmi_mouse]: GET_DESCRIPTOR(Report) interface=0 length=46
[    1.107]: [I][hdmi_mouse]: SET_IDLE(interface=0, 0) OK
[    1.107]: [I][usb1]: Interrupt IN 0x81 -> local RX EP1, max=4 interval=10 frame(s)
[    1.111]: [I][hdmi_mouse]: Session #1 GUI cursor ready (VID:PID=046D:C077)
[    7.127]: [I][hdmi_mouse]: UI RESET: cleared buttons, wheel, and draw pad
[    7.127]: [I][mouse]: btn=L-- [L:DOWN] dx=+0 dy=+0 wh=+0 pos=(946,159) wh_tot=0 raw=01 00 00 00
[    7.168]: [I][mouse]: btn=--- [L:UP] dx=-1 dy=-1 wh=+0 pos=(945,158) wh_tot=0 raw=00 FF FF 00
...
[   52.949]: [I][hdmi_mouse]: UI cursor centered at (512,300)
[   52.949]: [I][mouse]: btn=--M [M:DOWN] dx=+0 dy=+0 wh=+0 pos=(512,300) wh_tot=-4 raw=04 00 00 00
[   53.169]: [I][mouse]: btn=--- [M:UP] dx=+0 dy=+0 wh=+0 pos=(512,300) wh_tot=-4 raw=00 00 00 00
```

---

### 3. Release с microSD (`REL UART0+LCD`, загрузка `MLO` + `APP.BIN`, UART0 115200)

Загрузчик `MLO` инициализирует DDR и `UART0` (`Outputs RTT=0 UART=1`), считывает `0:/APP.BIN`
(`115 880` байт) с microSD, проверяет CRC и передаёт управление в `0x80000000`. На экране в правом
углу шапки `DRAW PAD` отображается бейдж `REL UART0+LCD`, а две нижние строки дублируют поток `UART0`
в реальном времени.

```text
bootloader started...
UART0 initialized...
[    0.045]:    [I][brd_ini]:   DDR initialization successful!
[    0.051]:    [I][main]:      Board initialization succeeded
[    0.057]:    [I][LOG_TEST]:  Outputs RTT=0 UART=1; record 1/2
[    0.073]:    [I][LOG_TEST]:  Outputs RTT=0 UART=1; record 2/2
[    0.079]:    [I][sd_boot]:   Mounting microSD on MMC0
[    0.092]:    [I][sd_disk]:   card: SD 2.0 standard capacity 'SD16G', 3903488 blocks (1906 MiB), 1-bit bus, clock limit 12000000 Hz
[    0.125]:    [I][sd_boot]:   FAT mounted; opening 0:/APP.BIN
[    0.154]:    [I][sd_boot]:   Loading APP.BIN: 115880 bytes to 0x80000000
[    0.645]:    [I][sd_boot]:   APP.BIN CRC OK; starting application at 0x80000000
[    0.000]:    [I][MMU]:       Flat mapping active, D-cache off, I-cache on
[    0.001]:    [I][hdmi_mouse]:        BBB HDMI + USB1 Mouse Interactive Demo (REL UART0+LCD)
[    0.129]:    [I][hdmi_mouse]:        TDA19988 ID=0x0331, initial CEC ENAMODS=0x40
[    0.247]:    [I][hdmi_mouse]:        HPD=1 RX_SENSE=1
[    0.285]:    [I][hdmi_mouse]:        EDID base OK; extensions=1
[    0.291]:    [I][edid]:      Display MPI7002, manufacturer=MPI, product=0x7002, EDID 1.3
...
[    0.769]:    [I][hdmi_mouse]:        EDID: extensions accepted 1/1
[    0.775]:    [I][hdmi_mouse]:        Mode 1024x600, pixel clock requested 49000 kHz, H/V total 1312/622, HDMI
[    0.877]:    [I][hdmi_mouse]:        LCDC EOF0, pixel clock 49000000 Hz
[    1.105]:    [I][hdmi_mouse]:        HDMI UI active at 1024x600
[    1.122]:    [I][usb1]:      USB1 Host session started (USBSS=4EA2080D WRAP=4EA20800 MODE=080 HSENABLE=0)
[    1.174]:    [I][usb1]:      VBUS valid, DRVVBUS=1; waiting for USB device
[    1.544]:    [I][usb1]:      USB1 attach confirmed by stable DEVCTL=3D
[    1.620]:    [I][usb1]:      Device attached, reset complete, low-speed (DEVCTL=3D POWER=40)
[    1.628]:    [I][usb1]:      GET_DESCRIPTOR(Device, 8) at address 0
[    1.637]:    [I][usb1]:      EP0 bMaxPacketSize0=8; SET_ADDRESS(1)
[    1.646]:    [I][usb1]:      GET_DESCRIPTOR(Device, 18) at address 1
[    1.653]:    [I][usb1]:      Device descriptor: VID:PID=046D:C077 bcdUSB=0200 bNumConfigurations=1
[    1.662]:    [I][usb1]:      Device descriptor raw: 12 01 00 02 00 00 00 08 6D 04 77 C0 00 72 01 02 00 01
[    1.672]:    [I][hdmi_mouse]:        Session #1 attached: low-speed VID:PID=046D:C077 bcdUSB=0200 EP0=8 cfg=1
[    1.685]:    [I][hdmi_mouse]:        Configuration: wTotalLength=34 bNumInterfaces=1 bConfigurationValue=1 bmAttributes=0xA0 bMaxPower=100 mA
[    1.698]:    [I][hdmi_mouse]:          Interface 0 alt=0 class=03/01/02 eps=1 [HID Boot Mouse]
[    1.707]:    [I][hdmi_mouse]:          HID bcdHID=0111 numDesc=1 reportDescLen=46
[    1.715]:    [I][hdmi_mouse]:          Endpoint 0x81 (Interrupt IN) maxPacket=4 bInterval=10
[    1.723]:    [I][hdmi_mouse]:        SET_CONFIGURATION(1)
[    1.729]:    [I][hdmi_mouse]:        GET_DESCRIPTOR(Report) interface=0 length=46
[    1.738]:    [I][hdmi_mouse]:        HID Report Descriptor [0000]: 05 01 09 02 A1 01 09 01 A1 00 05 09 19 01 29 03
[    1.748]:    [I][hdmi_mouse]:        HID Report Descriptor [0010]: 15 00 25 01 95 08 75 01 81 02 05 01 09 30 09 31
[    1.758]:    [I][hdmi_mouse]:        HID Report Descriptor [0020]: 09 38 15 81 25 7F 75 08 95 03 81 06 C0 C0
[    1.769]:    [I][hdmi_mouse]:        SET_IDLE(interface=0, 0) OK
[    1.775]:    [I][usb1]:      Interrupt IN 0x81 -> local RX EP1, max=4 interval=10 frame(s)
[    1.790]:    [I][hdmi_mouse]:        Session #1 GUI cursor ready (VID:PID=046D:C077)
...
[   53.295]:    [I][hdmi_mouse]:        UI BTN 2 -> ON (color=GREEN clicks=1)
[   53.302]:    [I][mouse]:     btn=L-- [L:DOWN] dx=+0 dy=+0 wh=+0 pos=(418,123) wh_tot=0 raw=01 00 00 00
[   54.058]:    [I][hdmi_mouse]:        UI BTN 1 -> ON (color=BLUE clicks=1)
[   54.065]:    [I][mouse]:     btn=L-- [L:DOWN] dx=+0 dy=+0 wh=+0 pos=(129,133) wh_tot=0 raw=01 00 00 00
[   55.254]:    [I][hdmi_mouse]:        UI BTN 3 -> ON (color=AMBER clicks=1)
[   55.261]:    [I][mouse]:     btn=L-- [L:DOWN] dx=+0 dy=+0 wh=+0 pos=(625,138) wh_tot=0 raw=01 00 00 00
...
[  121.816]:    [I][mouse]:     btn=--- dx=+0 dy=+0 wh=+1 pos=(289,419) wh_tot=1 raw=00 00 00 01
[  121.892]:    [I][mouse]:     btn=--- dx=+0 dy=+0 wh=+1 pos=(289,419) wh_tot=5 raw=00 00 00 01
[  122.676]:    [I][mouse]:     btn=L-- [L:DOWN] dx=+0 dy=+0 wh=+0 pos=(270,418) wh_tot=5 raw=01 00 00 00
[  125.565]:    [I][mouse]:     btn=--- [L:UP] dx=+0 dy=+0 wh=+0 pos=(681,450) wh_tot=5 raw=00 00 00 00
```
