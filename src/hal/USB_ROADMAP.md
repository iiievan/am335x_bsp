# Дорожная карта разработки: AM335x USB & Touch BSP (BeagleBone Black Rev. C)

**Платформа:** Texas Instruments AM335x (Cortex-A8) — BeagleBone Black Rev. C  
**Стек:** C++17 HAL/BSP, FreeRTOS, **TinyUSB** (через собственные C++ адаптеры **HCD** и **DCD**)  
**Цель:** Локальный ввод (USB Touch LCD `MPI7002`), стек **USB0 Device** (CDC VCP, HID, MSC для microSD, Composite) и стек **USB1 Host** (HID/Touch, хабы, MSC-флешки, Bluetooth, Wi-Fi).

---

## Архитектурные заметки и правила работы со StarterWare

* **Разделение ролей портов AM335x (`MUSB` + TI Wrapper + опционально `CPPI 4.1 DMA`):**
  * `USB0` (mini-B / OTG, `CTRL: 0x47401000`, `CORE: 0x47401400`, `IRQ 18`) — **USB Device** (VCP, HID, MSC, Composite).
  * `USB1` (Type-A, `CTRL: 0x47401800`, `CORE: 0x47401C00`, `IRQ 19`) — **USB Host** (тач `MPI7002`, хабы, накопители, Wi-Fi/BT донглы).
* **Граница ответственности с TinyUSB:**
  * **Наш код (`src/hal/USB/` + адаптеры):** тактирование (`PER DPLL`, `USB0_CLKCTRL`), PHY (`usb_ctrl0/1` с ключом `0x3C000000`), сброс TI Wrapper, защита и восстановление VBUS, аллокатор 32 КиБ FIFO, обработка IRQ `AINTC` и реализация C-интерфейсов TinyUSB **HCD** (`hcd_*`) и **DCD** (`dcd_*`).
  * **TinyUSB (`thirdparty/tinyusb`):** конечные автоматы энумерации Host/Device, парсинг дескрипторов, хабы и стандартные классы (CDC ACM, HID, MSC, Vendor/HCI).
  * **Прикладные драйверы (`src/drivers/`):** остаются полностью отвязанными от транспорта (как уже сделано в `DRIVERS::TOUCH_SENSORS::Mpi7002`).
* **Как используем TI StarterWare (см. `USB_STARTERWARE_REVIEW.md`):**
  * Берём **только как аппаратный справочник** (последовательности настройки регистров, флаги `CSR0`/`TXCSR`/`RXCSR`, работа с CPPI 4.1), без копирования исходников из `usblib/` (отдельная лицензия в `usblib/readme.txt`).
  * **Чего НЕ повторяем из StarterWare:** маску `FIFOADD` `0x01FF` (режет FIFO до 4 КиБ вместо доступных на AM335x 32 КиБ) и запись в легаси-регистры `IRQ_EOI` (`wrapper + 0x24`, `USBSS + 0x20`) — подтверждаем события через write-1-to-clear в `IRQSTAT0/1`, как в TRM Rev. Q и Linux `musb_dsps.c`.
* **Когерентность памяти (MMU + Cache + DMA):**
  * В режиме **PIO (FIFO)** D-cache для DDR полностью безопасен (уже проверено с `AM335X_USB1_DCACHE=ON`).
  * На этапе подключения **CPPI 4.1 DMA** буферы должны выравниваться по кэш-линии (`64` байта) и явно синхронизироваться (`clean`/`invalidate`) либо лежать в `Non-cacheable` регионе MMU.
* **Интеграция с FreeRTOS:**
  * ISR (`IRQ 18`, `IRQ 19`) максимально короткие: снятие флагов в `wrapper.IRQSTAT0/1` и вызов `tusb_int_handler(rhport, true)` (никаких аллокаций и блокировок в ISR).
  * В `FreeRTOSConfig.h` необходимо включить `configSUPPORT_STATIC_ALLOCATION 1` под штатный `osal_freertos.h` из TinyUSB.

---

## Этап 0. Базовый bring-up `USB1` Host и тач-панель `MPI7002` (PIO)

> Снять аппаратные риски USB1 на BBB Rev. C и получить живые координаты тач-панели.

* [x] **Идентификация тач-панели и разбор протокола:**
  * Подтверждён USB Full-Speed HID Digitizer `MPI7002` (`VID:PID = 0483:5750`), интерфейс 0, `Interrupt IN 0x81` (`wMaxPacketSize=16`, `bInterval=1`), 124-байтный HID Report Descriptor и 11-байтный `TouchReport` (`rid=1`, `tip`, `contact_id`, `pressure`, `x`, `y`, `scan_ticks`, `contact_count`).
* [x] **Карта регистров и сверка с TRM / StarterWare:**
  * Описан и проверен `static_assert`-ами `src/regs/USB.hpp` (`USBSS`, `USB0/1 Wrapper`, `MUSB Host`), подготовлен разбор `src/hal/USB_STARTERWARE_REVIEW.md`.
* [x] **Физический подъём `USB1` Host в PIO (`examples/usb1_device_info`):**
  * Настроены `PER DPLL CLKDCOLDO`, `USB0_CLKCTRL`, `USBSS`, `usb_ctrl1`, принудительная A-роль (`IDDIG=0`), 3-попыточный VBUS-recovery с выдержкой 600 мс и `AttachTracker`.
  * Проверены на железе во всех конфигурациях (Debug, RelWithDebInfo, Release с microSD, с `DCACHE=ON`) чтение Device/Configuration/HID Report дескрипторов и опрос `Interrupt IN`.
* [x] **Независимый от транспорта драйвер тача:**
  * Реализован `src/drivers/touch_sensors/Mpi7002.{hpp,cpp}` — готов к переиспользованию поверх TinyUSB.

---

## Этап 1. Единый аппаратный фундамент `src/hal/USB/` (MUSB HAL + IRQ)

> Вынести общий низкоуровневый код из примера в BSP и перевести контроллер с polling на прерывания `AINTC` до подключения TinyUSB.

* [x] **Расширение карты регистров (`src/regs/USB.hpp` + `src/regs/USB_CPPI.hpp`):**
  * В `src/regs/USB.hpp` добавлены `AM335x_USB0_CORE` / `AM335x_USB0_DEV` / `AM335x_USB1_DEV`, `FADDR`, `TESTMODE`, `EPINFO`/`RAMINFO`, `RQPKTCOUNT`, `RXDPKTBUFDIS`/`TXDPKTBUFDIS`, Device-представления `CSR0`/`TXCSR`/`RXCSR`, полная карта `USB0/1_CTRL` и `USB2PHY` (`0x47401300` / `0x47401B00`).
  * В `src/regs/USB_CPPI.hpp` (тот же `namespace REGS::USB`) вынесены `USBSS_DMA`, `CPPI_DMA` (30 каналов), `CPPI_DMA_SCHEDULER` и `QUEUE_MGR` (8 регионов, 156 очередей), всё проверено `static_assert`.
* [x] **Модуль подсистемы и портов в `src/hal/USB/` (`UsbSubsystem`, `UsbHostPort`):**
  * Общая инициализация `USBSS` + `PER DPLL` (идемпотентная, чтобы `USB0` и `USB1` не мешали друг другу).
  * Настройка PHY и `CONTROL_MODULE` для обоих портов (`usb_ctrl0` и `usb_ctrl1` с ключом `0x3C000000`, пины `DRVVBUS`).
  * Перенос проверенного `VBUS`-recovery (3 рестарта + 600 мс) и сброса wrapper в переиспользуемый класс порта `USB1`.
* [x] **Универсальный класс `Endpoint` и управление FIFO (`FifoAllocator`, `EP0..15`):**
  * Единый класс `Endpoint` для `EP0` и `EP1..15` (с явными барьерами памяти `DMB`/`DSB` на `EP0` и точках синхронизации кэша, готовый к последующей привязке опционального `CppiChannel`).
  * Единый аллокатор 32 КиБ внутренней памяти FIFO (первые 64 байта закреплены за `EP0`, остальные точки с шагом 8 байт и контролем перекрытий/переполнений).
  * Универсальные операции чтения/записи FIFO с корректной шириной доступа (32/16/8 бит).
* [x] **Переход на прерывания `AINTC` (`UsbIrq`, IRQ 18/19):**
  * Регистрация обработчиков `REGS::INTC::USB0` (IRQ 18) и `REGS::INTC::USB1` (IRQ 19) в `HAL::INTC`.
  * Чёткое разделение снятия флагов в `wrapper.IRQSTAT0/1` (W1C) и маршрутизации событий (`USB`, `TX EP`, `RX EP`).
* **Что взять из StarterWare:**
  * `platform/beaglebone/usb.c`, `drivers/usbphyGS70.c` — сверка последовательности включения PHY0 и VBUS-компараторов для `USB0`.
  * `drivers/usb.c` (`USBEndpointDataPut/Get`, `USBFIFOConfigSet`) — паттерны доступа к FIFO разной разрядности и кодирования размера/адреса в `FIFOSZ`/`FIFOADD`.

---

## Этап 2. Интеграция TinyUSB: собственный C++ слой **HCD** (`USB1` Host) + тач в FreeRTOS

> Вклинить TinyUSB в BSP, написать собственный HCD-адаптер для `USB1` и полностью закрыть задачу тач-панели под FreeRTOS.

* [x] **Подключение `thirdparty/tinyusb` (v0.21.0) и подготовка FreeRTOS (`configSUPPORT_STATIC_ALLOCATION 1`, фикс `INTC_THRESHOLD`):**
  * Добавить TinyUSB как CMake-цель с пользовательским `tusb_config.h` (`CFG_TUH_ENABLED=1`, `CFG_TUSB_OS=OPT_OS_FREERTOS` / `OPT_OS_NONE` для bare-metal тестов).
  * Включить `configSUPPORT_STATIC_ALLOCATION 1` в `FreeRTOSConfig.h` и добавить статические хуки Idle/Timer задач.
* [x] **Собственный C++ адаптер `HCD` (`src/hal/USB/tusb_hcd_am335x.{hpp,cpp}`):**
  * Реализовать минимальный контракт TinyUSB Host (`hcd_init`, `hcd_int_enable/disable`, `hcd_int_handler`, `hcd_port_connect_status`, `hcd_port_reset/reset_end`, `hcd_port_speed_get`, `hcd_setup_send`, `hcd_edpt_open`, `hcd_edpt_xfer`, `hcd_edpt_abort_xfer`, `hcd_device_close`).
  * Поддержать все базовые типы передач в PIO: `Control` (IN, **OUT с данными**, NoData), `Interrupt IN/OUT`, `Bulk IN/OUT`.
  * Заложить заполнение `TXHUBADDR`/`TXHUBPORT` и `RXHUBADDR`/`RXHUBPORT` для будущей работы через USB-хабы.
  * Обеспечить чистое горячее отключение и повторное подключение устройства без перезапуска прошивки (с использованием нашего VBUS-recovery).
* [ ] **Завершение тач-панели `MPI7002` поверх TinyUSB + FreeRTOS:**
  * Перевести `MPI7002` на штатный HID Host TinyUSB (`tuh_hid_mount_cb` / `tuh_hid_report_received_cb` -> `Mpi7002::TouchReport::Parse()`).
  * Поднять задачу `tuh_task()` в FreeRTOS и передачу событий касания в очередь (`xQueueSend`) для UI/приложения.
  * Добавить фильтрацию дребезга и калибровку логических координат панели (`0..1024` × `0..600`) под разрешение вывода HDMI/LCD (`Lcdc`).
* **Что взять из StarterWare:**
  * `drivers/usb.c` (`USBHostEndpointConfig`, `USBHostPwrConfig`, обработка `NAK`/`STALL`/сброса `Data Toggle`) и `usblib/host/usbhostenum.c` (`USB1HostIntHandler`, `USBHCDControlTransfer`) — как ориентир по состояниям `HOST_CSR0`, `HOST_TXCSR` и `HOST_RXCSR` на всех фазах передачи.

---

## Этап 3. Собственный C++ слой **DCD** (`USB0` Device) + CDC ACM (Virtual COM Port)

> Поднять `USB0` в режиме периферийного устройства через свой DCD-адаптер и получить удобную консоль/логи по USB.

* [x] **Собственный C++ адаптер `DCD` (`src/hal/USB/tusb_dcd_am335x.{hpp,cpp}`):**
  * Инициализация `USB0` в Peripheral-режиме (`usb_ctrl0`, `IDDIG=1`, детект VBUS от ПК, `IRQ 18`).
  * Реализация контракта TinyUSB Device (`dcd_init`, `dcd_int_enable/disable`, `dcd_int_handler`, `dcd_set_address`, `dcd_connect/disconnect`, `dcd_edpt0_status_complete`, `dcd_edpt_open/close_all`, `dcd_edpt_xfer`, `dcd_edpt_stall/clear_stall`).
  * Обработка системных событий шины (`Bus Reset`, `Suspend`, `Resume`, `SOF`) и корректная работа `EP0` (`SETUP` -> `DATA` -> `STATUS`, отложенная запись `FADDR` после завершения статуса `SET_ADDRESS`).
* [x] **Класс CDC ACM поверх TinyUSB (`tud_cdc_*`, `examples/usb0_cdc_console`):**
  * Настройка FS/HS дескрипторов, `CFG_TUD_CDC=1` и задача `tud_task()` в FreeRTOS.
  * Интерактивная CLI-консоль (`help`, `stats`, `uptime`, `led`, эхо) проверена на железе во всех трёх конфигурациях (`Debug`, `RelWithDebInfo`, `Release` с microSD) — ранние загрузочные логи осознанно оставлены на `UART0`/`RTT`.
* **Что взять из StarterWare:**
  * `drivers/usb.c` (функции `USBDev*`) и `usblib/device/usbdenum.c` — сверка тонкостей Peripheral-режима MUSB: флаги `PERI_CSR0` (`RXPKTRDY`, `SERVICED_RXPKTRDY`, `DATAEND`, `SENTSTALL`), поведение `TXCSR`/`RXCSR` и момент обновления `FADDR`.

---

## Этап 4. USB0 Device: HID, Mass Storage (microSD) и Composite

> Нарастить функционал на `USB0` готовыми классами TinyUSB без переписывания нижнего уровня.

* [ ] **USB HID Device (`CFG_TUD_HID=1`):**
  * Дескрипторы HID и Report Descriptor, реализация `tud_hid_get_report_cb` / `tud_hid_set_report_cb`.
  * Связка с FreeRTOS: отправка репортов хосту по событиям из очередей (например, проброс касаний с `MPI7002` на ПК или диагностический канал).
* [x] **USB MSC Device для записи `MLO` и `APP.BIN` на microSD (`CFG_TUD_MSC=1`, `examples/usb0_msc_sd`):**
  * Привязка SCSI-коллбэков TinyUSB (`INQUIRY`, `TEST_UNIT_READY`, `READ_CAPACITY_10`, `READ10`, `WRITE10`, `START_STOP_UNIT`, `SYNCHRONIZE_CACHE`) к `HAL::MMCSD::Card` (`MMC0`, `4-bit @ 25 МГц`, 4 КиБ буфер `CMD18`/`CMD25`).
  * Проверено на железе в `Debug`, `RelWithDebInfo` и `Release` (самозагрузка `MLO` + `APP.BIN`, записанных по USB MSC, `err=0`).
* [ ] **Арбитраж microSD + опционально eMMC (`MMC1`) / обновление прошивки:**
  * Исключение одновременной записи с ПК и из локального `FatFs` (владение томом через мьютекс/команды CDC, `unmount` на время MSC-сессии).
  * Поддержка `MMC1` (`eMMC` 4 ГБ) как второго `LUN` или загрузка/прошивка образа через `CDC + MSC`.
* [ ] **Композитное USB-устройство (`CDC + MSC`, `examples/usb0_cdc_msc`) на `USB0`:**
  * Объединение интерфейсов через IAD-дескрипторы TinyUSB, проверка бюджета аппаратных точек и 32 КиБ FIFO.
* **Что взять из StarterWare:**
  * `usblib/device/usbdcomp.c` — ориентир по распределению аппаратных конечных точек и FIFO для составных устройств; сами классы CDC/HID/MSC целиком берёт на себя TinyUSB.

---

## Этап 5. Расширение `USB1` Host: хабы, флешки (MSC), Bluetooth и Wi-Fi

> Полная работа с внешней USB-периферией на `USB1` поверх отлаженного HCD и TinyUSB Host.

* [ ] **Поддержка USB-хабов (`CFG_TUH_HUB=1`):**
  * Проверка `TXHUBADDR`/`TXHUBPORT` и `RXHUBADDR`/`RXHUBPORT` в нашем HCD (включая Full/Low-Speed устройства вроде `MPI7002` за High-Speed хабом — Split Transactions).
  * Одновременная работа тач-панели и внешней периферии через один порт `USB1`.
* [ ] **USB Mass Storage Host (`CFG_TUH_MSC=1`):**
  * Подключение USB-флешек как второго диска в `FatFs` (`diskio.cpp`).
  * Сценарий автономного обновления `MLO` и `APP.BIN` с флешки на microSD прямо на плате (с подтверждением через тач-панель).
* [ ] **USB Bluetooth-донгл:**
  * Транспортный слой **HCI over USB** поверх Custom/Vendor Host API TinyUSB (`Control` команды, `Interrupt IN` события, `Bulk IN/OUT` ACL-данные).
  * Интеграция легковесного BT-стека под FreeRTOS (например, `BTstack`).
* [ ] **USB Wi-Fi-донгл:**
  * Выбор поддерживаемого USB Wi-Fi чипсета с открытым протоколом/прошивкой, транспорт Bulk-пакетов поверх нашего HCD.
  * Стыковка с `lwIP` (сетевой интерфейс `netif`, `DHCP`, `WPA/WPA2`).
* **Что взять из StarterWare:**
  * `usblib/host/usbhostenum.c` — проверка настройки регистров `HUBADDR`/`HUBPORT` и скорости `TYPE0`/`TXTYPE`/`RXTYPE` при работе за хабом.
  * `usblib/host/usbhmsc.c` / `usbhscsi.c` — справка по восстановлению Bulk-Only Transport (`Reset Recovery`) для капризных флешек.

---

## Этап 6 (Опционально). Ускорение через `CPPI 4.1 DMA`

> Подключать после стабилизации всех нужных классов на PIO, когда потребуется высокая пропускная способность (MSC, Wi-Fi).

* [ ] **Подсистема `CPPI 4.1 DMA` и универсальный RAII-класс `CppiChannel` в `src/hal/USB/`:**
  * Универсальный класс `CppiChannel` по образцу `HAL::EDMA::DmaChannel`/`QdmaChannel`, связываемый с универсальным `Endpoint` (`EP1..15` — через DMA, `EP0` — через PIO с явными `DMB`/`DSB`).
  * Инициализация Queue Manager, дескрипторов (Host Packet / Buffer Descriptors) и каналов TX/RX, обработка `REGS::INTC::USBSSINT` (`IRQ 17`).
* [ ] **Кэш-когерентность:**
  * Выделение пула DMA-дескрипторов в `Non-cacheable` секции MMU и явный `HAL::CACHE::clean/invalidate` (выравнивание 64 байта) для буферов данных.
* **Что взять из StarterWare:**
  * `drivers/cppi41dma.c` и `include/cppi41dma.h` — главный практический источник по раскладке дескрипторов, очередям Queue Manager, teardown каналов и переключению `AUTOREQ`/`AUTOCLEAR`/`DMAMODE` в `TXCSR`/`RXCSR`.

---

## Сводная матрица этапов

| Этап | Модуль | Порт / Слой | Ключевой результат | Статус |
| :--- | :--- | :--- | :--- | :--- |
| **0** | Bring-up `USB1` + `MPI7002` | `USB1` (PIO polling) | Живые координаты тача, VBUS-recovery, `USB.hpp` | **Готово** |
| **1** | MUSB Core HAL + IRQ | `src/hal/USB/` (`IRQ 18/19`) | Общие PHY/Wrapper/FIFO (32 КиБ) и прерывания | **Готово** |
| **2** | TinyUSB + свой **HCD** + Mouse/Touch | `USB1` (Host + FreeRTOS) | Свой HCD-адаптер, `examples/hdmi_mouse_tinyusb` (HID/Hub + HDMI UI) | **Готово** |
| **3** | TinyUSB + свой **DCD** + CDC | `USB0` (Device + FreeRTOS) | Свой DCD-адаптер, `examples/usb0_cdc_console` (CDC ACM VCP) | **Готово** |
| **4** | MSC (microSD), CDC+MSC Composite | `USB0` (TinyUSB Device) | `usb0_msc_sd` **готово**, `usb0_cdc_msc` **на проверке**, далее опционально `eMMC` | **На проверке** |
| **5** | Хабы, MSC, Bluetooth, Wi-Fi | `USB1` (TinyUSB Host) | Полная хост-периферия, обновление с флешки, сеть | План |
| **6** | `CPPI 4.1 DMA` (опционально) | `USBSS` (`IRQ 17`) | Разгрузка CPU и скорость Bulk для MSC / Wi-Fi | Опция |