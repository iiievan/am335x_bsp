# Дорожная карта разработки: AM335x USB & Touch BSP (BeagleBone Black Rev. C)

**Платформа:** Texas Instruments AM335x (Cortex-A8) — BeagleBone Black Rev. C  
**Стек:** C++17 HAL/BSP, FreeRTOS, **TinyUSB 0.21.0** (через собственные C++ адаптеры **HCD** и **DCD**)  
**Цель:** Локальный ввод (USB Touch LCD `MPI7002`), стек **USB0 Device** (CDC VCP, Dual-LUN MSC для microSD/eMMC, HID, Composite) и стек **USB1 Host** (HID/Touch, хабы, MSC-флешки, Bluetooth, Wi-Fi).

---

## Архитектурные заметки и правила работы со StarterWare

* **Разделение ролей портов AM335x (`MUSB` + TI Wrapper + опционально `CPPI 4.1 DMA`):**
  * `USB0` (mini-B / OTG, `CTRL: 0x47401000`, `CORE: 0x47401400`, `IRQ 18`) — **USB Device** (VCP, HID, MSC, Composite).
  * `USB1` (Type-A, `CTRL: 0x47401800`, `CORE: 0x47401C00`, `IRQ 19`) — **USB Host** (тач `MPI7002`, хабы, накопители, Wi-Fi/BT донглы).
* **Граница ответственности с TinyUSB:**
  * **Наш код (`src/hal/USB/` + адаптеры):** тактирование (`PER DPLL`, `USB0_CLKCTRL`), PHY (`usb_ctrl0/1` с ключом `0x3C000000`), сброс TI Wrapper, защита и восстановление VBUS, аллокатор 32 КиБ FIFO, обработка IRQ `AINTC` и реализация C-интерфейсов TinyUSB **HCD** (`hcd_*`) и **DCD** (`dcd_*`).
  * **TinyUSB (`thirdparty/tinyusb`):** конечные автоматы энумерации Host/Device, парсинг дескрипторов, хабы и стандартные классы (CDC ACM, HID, MSC, Vendor/HCI).
  * **Прикладные драйверы (`src/drivers/`):** полностью отвязаны от транспорта (`DRIVERS::TOUCH_SENSORS::Mpi7002`, `HidMouse`).
* **Как используем TI StarterWare (см. `USB_STARTERWARE_REVIEW.md`):**
  * Только как аппаратный справочник без копирования исходников `usblib/`.
  * Не повторяем маску `FIFOADD` `0x01FF` (используем полные 32 КиБ FIFO) и легаси-запись `IRQ_EOI` (подтверждаем через W1C в `IRQSTAT0/1`).

---

## Этап 0. Базовый bring-up `USB1` Host и тач-панель `MPI7002` (PIO) — **Готово**

* [x] Идентификация `MPI7002` (`VID:PID = 0483:5750`, 124 B Report Descriptor, 11 B `TouchReport`).
* [x] Карта регистров `src/regs/USB.hpp` с `static_assert`.
* [x] Физический подъём `USB1` Host в PIO (`examples/usb1_device_info`, 3-попыточный VBUS-recovery + 600 мс).
* [x] Независимый от транспорта драйвер `src/drivers/touch_sensors/Mpi7002.{hpp,cpp}`.

---

## Этап 1. Единый аппаратный фундамент `src/hal/USB/` (MUSB HAL + IRQ) — **Готово**

* [x] Карты регистров `src/regs/USB.hpp` и `src/regs/USB_CPPI.hpp`.
* [x] `UsbSubsystem`, `UsbHostPort`, `FifoAllocator` (32 КиБ FIFO), `Endpoint`, `UsbIrq` (`IRQ 18/19`).

---

## Этап 2. Интеграция TinyUSB: собственный C++ слой **HCD** (`USB1` Host) + тач в FreeRTOS — **HCD готов, тач в работе**

* [x] Интеграция `thirdparty/tinyusb` (`v0.21.0`) + `cmake/AddTinyUsb.cmake`, `configSUPPORT_STATIC_ALLOCATION 1`.
* [x] Собственный C++ адаптер `HCD` (`src/hal/USB/tusb_hcd_am335x.{hpp,cpp}`), проверен на `examples/hdmi_mouse_tinyusb`.
* [ ] **Завершение тач-панели `MPI7002` поверх TinyUSB + FreeRTOS:**
  * Перевести `MPI7002` на штатный HID Host TinyUSB (`tuh_hid_mount_cb` / `tuh_hid_report_received_cb` → `Mpi7002::TouchReport::Parse()`).
  * Добавить фильтрацию дребезга и калибровку (`0..1024` × `0..600`) под разрешение вывода HDMI/LCD (`Lcdc`) для пульта «Глиномеса».

---

## Этап 3. Собственный C++ слой **DCD** (`USB0` Device) + CDC ACM — **Готово**

* [x] Собственный C++ адаптер `DCD` (`src/hal/USB/tusb_dcd_am335x.{hpp,cpp}`), включая `Ep0DevState::kStatusOut` для High-Speed `480 Мбит/с`.
* [x] Интерактивная консоль CDC ACM (`examples/usb0_cdc_console`), проверена в `Debug`, `RelWithDebInfo` и `Release`.

---

## Этап 4. USB0 Device: Dual-LUN MSC (`microSD` + `eMMC`), `CDC+MSC` Composite и автономный `MLO` — **Готово**

* [x] **USB MSC Device (`examples/usb0_msc_sd`):** `MMC0` (`4-bit @ 25 МГц`, 4 КиБ буфер), проверено в `Debug`/`RelWithDebInfo`/`Release`.
* [x] **Композитное устройство `CDC + Dual-LUN MSC` (`examples/usb0_cdc_msc`, `VID:PID = CAFE:4003`, `HS 480 Мбит/с`):**
  * `LUN 0` — microSD (`MMC0`), `LUN 1` — защищённая встроенная eMMC (`MMC1`, `8-bit @ 24 МГц`, старт в `EJECTED + READ-ONLY`, разблокировка строго через `emmc attach` → `emmc rw confirm`).
  * Проверено на железе в `Debug`, `RelWithDebInfo` и `Release`: `~10,75 МБ/с` на чтении eMMC, побайтовый `SHA256`, `err=0`, `reset=1`, теплограмма `51,4 °C` при `22,1 °C` на 28-й минуте нагрузки.
* [x] **Полевая разметка и форматирование в CDC-консоли (`DiskTools` + `FatFs R0.16`):**
  * Команды `part list / bbb / single / custom / type / wipe` и `mkfs fat16/fat32/exfat` (полная совместимость `part bbb` с `tools/prepare_sd_card.py`).
* [x] **Автономная загрузка `MLO` с eMMC (`MMC1`) + JTAG-отладка без кнопки `S2` (`src/hal/BootControl.hpp`):**
  * Сохранение `r0` от TI ROM в `startup.s`, автовыбор `MMC1`/`MMC0` в `examples/bootloader` (проверено на 4 ГБ и 16 ГБ eMMC без вставленной microSD).
  * Команда `debug`/`jtag` в CDC-консоли → одноразовый флаг `RTC_SCRATCH0/1` → Warm Reset → парковка `MLO` в SRAM (`WDT1 OFF`, `DDR` не тронут, `'C'` в `UART0`, резервный вход по клавише `d`/`Ctrl+C`). Проверено полным циклом `Release eMMC → debug → Ozone Debug → reboot cold → Release eMMC`.
* [ ] *(Опция, низкий приоритет)* **USB HID Device (`CFG_TUD_HID=1`)** — отдельный пример `examples/usb0_hid` при необходимости.

---

## Этап 5. Расширение `USB1` Host: хабы, флешки (MSC), Bluetooth и Wi-Fi — **План**

* [ ] **Поддержка USB-хабов (`CFG_TUH_HUB=1`) — приоритет для «Глиномеса»:**
  * Ревизия `multi_tt`, `RXINTERVAL`/`TXINTERVAL` и `hcd_device_close()` в `tusb_hcd_am335x.cpp` (сначала `HS=OFF`, затем `HS=ON` + Split Transactions).
  * Одновременная работа тач-панели `MPI7002` и USB-флешки через один порт `USB1`.
* [ ] **USB Mass Storage Host (`CFG_TUH_MSC=1`) — приоритет для «Глиномеса»:**
  * Подключение USB-флешек с G-code и автономное обновление `MLO`/`APP.BIN` с флешки.
* [ ] *(Позже)* USB Bluetooth-донгл (`HCI over USB` + `BTstack`) и USB Wi-Fi-донгл (`lwIP`).

---

## Этап 6 (Опционально). Ускорение через `CPPI 4.1 DMA` — **Опция**

* [ ] `CppiChannel` в `src/hal/USB/` (`IRQ 17`, `Non-cacheable` дескрипторы, выравнивание 64 B) — при необходимости разгрузки CPU на Bulk-трафике.

---

## Сводная матрица этапов

| Этап | Модуль | Порт / Слой | Ключевой результат | Статус |
| :--- | :--- | :--- | :--- | :--- |
| **0** | Bring-up `USB1` + `MPI7002` | `USB1` (PIO polling) | Живые координаты тача, VBUS-recovery, `USB.hpp` | **Готово** |
| **1** | MUSB Core HAL + IRQ | `src/hal/USB/` (`IRQ 18/19`) | Общие PHY/Wrapper/FIFO (32 КиБ) и прерывания | **Готово** |
| **2** | TinyUSB + свой **HCD** + Touch | `USB1` (Host + FreeRTOS) | HCD и `hdmi_mouse_tinyusb` готовы; перенос `MPI7002` — в работе | **В работе** |
| **3** | TinyUSB + свой **DCD** + CDC | `USB0` (Device + FreeRTOS) | Свой DCD-адаптер, `examples/usb0_cdc_console` (CDC ACM VCP) | **Готово** |
| **4** | Dual-LUN MSC, `CDC+MSC`, `DiskTools`, `MLO`/`debug` | `USB0` + `MMC0/1` + `RTC` | `usb0_cdc_msc` (SD+eMMC), `part`/`mkfs`, старт с eMMC и `debug` без `S2` | **Готово** |
| **5** | Хабы, MSC-флешки, BT, Wi-Fi | `USB1` (TinyUSB Host) | Хаб + флешка с G-code + тач на одном порту `USB1` | План |
| **6** | `CPPI 4.1 DMA` (опционально) | `USBSS` (`IRQ 17`) | Разгрузка CPU и скорость Bulk для MSC / Wi-Fi | Опция |
