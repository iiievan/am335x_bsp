# AM335x StarterWare 02.00.01.01 и USB в нашем BSP

В архиве StarterWare наложен официальный `StarterWare_BBB_support.tar.gz`
поверх 02.00.01.01. Патч заменяет четыре исходника и добавляет два TI MLO,
GEL для BeagleBone Black и руководство в `docs/BBB_support_manual.pdf`.
Загрузчик выбирает конфигурацию DDR по EEPROM платы. USB-исходники в
официальный патч не входят. [Патч и инструкция TI](https://software-dl.ti.com/dsps/dsps_public_sw/am_bu/starterware/02_00_01_01/index_FDS.html)

Готовый MLO TI для GCC находится в
`binary/armv7a/gcc/am335x/beaglebone/bootloader/Release_MMCSD/MLO`.
Каталог CCS содержит побайтово тот же файл. Патч также проверен сборкой
`make release` из `build/armv7a/gcc/am335x/beaglebone/bootloader` с
Arm GNU 14.2.1 и путями `LIB_GCC` и `LIB_C`, соответствующими этой версии.
В архиве остаётся MLO из патча TI. Для железного прогона StarterWare
нужен его собственный образ приложения `app` в формате `tiimage`.
У нашего загрузчика другая упаковка `APP.BIN` с заголовком `APP1` и CRC.

## Сверка регистров

Сопоставлены 315 базовых адресов, номеров IRQ и смещений из
`include/hw/soc_AM335x.h`, `hw_usbOtg_AM335x.h`, `hw_usb.h`,
`hw_usbphyGS70.h` и таблицы системных IRQ. Сверка покрывает общие
регистры, FIFO0–FIFO15 и окна EP0–EP15. Совпали 77 общих масок битовых
полей. Две маски `FIFOADD` разобраны отдельно. [TI AM335x TRM, таблица 2-1 и глава 16](https://www.ti.com/lit/ug/spruh73q/spruh73q.pdf)

| Узел | Что видно в StarterWare | Решение в BSP |
|---|---|---|
| Базы USB1 | Обвязка `0x47401800`, MUSB `0x47401C00`, питание PHY через `0x44E10628`, IRQ 19 | Адреса совпадают |
| EP0 | `CSRL0` и `CSRH0` на смещениях `0x102` и `0x103` от базы MUSB, считанный размер в `COUNT0` на `0x108` | У нас две байтовые части CSR0 представлены одним 16-битным регистром с `.b` и `.reg`. Маска `COUNT0` занимает биты 6:0 |
| `TXFIFOADD`, `RXFIFOADD` | Обе маски `0x01FF` охватывают 4 КиБ с шагом 8 байт. Аллокатор в `usbhostenum.c` планирует те же 4 КиБ. `USBFIFOConfigSet` пишет адрес полусловом после сдвига на 3 | Сохранено поле 12:0 из руководства MUSB. Для 32 КиБ AM335x реально допустимый стартовый код до `0x0FFF`. Весь диапазон выделенного FIFO должен помещаться в пределах 32 КиБ, а первые 64 байта принадлежат EP0 |
| Wrapper EOI и USBSS EOI | Обработчики StarterWare после сброса статуса пишут 0 в `USB_0_IRQ_EOI` по `wrapper + 0x24`. При DMA есть и запись по `USBSS + 0x20` | В SPRUH73Q этих смещений нет в списке доступных регистров. Для нашего опроса остаётся подтверждение событий записью 1 в нужные биты `IRQSTAT0/1` |

Для поля `FIFOADD` исходник Mentor даёт формат из 13 бит, а TRM AM335x
задаёт физические 32 КиБ. Для EOI ориентиром служит таблица Rev. Q и
современный драйвер Linux AM33xx, который подтверждает события в регистрах
статуса wrapper. Различия отмечены рядом с полями в `src/regs/USB.hpp`.
Адреса, ширина доступа и поведение первого примера остаются по проверенной карте.
[TRM §16.2.6](https://www.ti.com/lit/ug/spruh73q/spruh73q.pdf#page=2567) ·
[TRM §16.4.3](https://www.ti.com/lit/ug/spruh73q/spruh73q.pdf#page=2725) ·
[Linux musb_dsps.c](https://codebrowser.dev/linux/linux/drivers/usb/musb/musb_dsps.c.html)

## Слои USB в StarterWare

| Слой | Файлы и точки входа | Что полезно для нашей работы |
|---|---|---|
| SoC и плата | `include/hw/hw_usb*.h`, `platform/beaglebone/usb.c`, `drivers/usbphyGS70.c` | Последовательность включения выхода PER DPLL для PHY, общего `USB0_CLKCTRL`, питание PHY и включение обоих VBUS-компараторов |
| MUSB и PIO | `drivers/usb.c`, `USBEndpointDataPut/Get`, `USBHostEndpointConfig`, `USBFIFOConfigSet` | Работа с FIFO, ширина доступа, преобразование адреса FIFO в единицы по 8 байт, настройка типа и интервала endpoint |
| Общий USB-код | `usblib/usbdesc.c`, `usbdata.c`, `usbtick.c`, `usbbuffer.c`, `usbringbuf.c` | Разбор конфигурации, данные экземпляров контроллера, таймеры и буферизация |
| Host core | `usblib/host/usbhostenum.c`, `USB1HostIntHandler`, `USBHCDMain`, `USBHCDControlTransfer` | Разделение между событиями контроллера и перечислением в основном цикле. Отдельное состояние EP0 и отдельные IN/OUT pipes |
| Host классы | `usbhhid.c`, `usbhhidmouse.c`, `usbhhidkeyboard.c`, `usbhmsc.c`, `usbhscsi.c` | Пример открытия `Interrupt IN` из Endpoint Descriptor, подачи запроса HID Report Descriptor и разделения MSC транспорта и SCSI |
| Device core и классы | `usbdhandler.c`, `usbdenum.c`, `usbdconfig.c`, `usbdcdesc.c`, `usbdcdc.c`, `usbdhid.c`, `usbdmsc.c`, `usbdcomp.c` | Пример разделения обработчика setup-запросов EP0, конфигураций, классов и composite-устройств. Пригодится для USB0 Device |
| Опциональный DMA | `drivers/cppi41dma.c`, `include/cppi41dma.h`, сборка с `DMA_MODE` | Самостоятельная часть стека. EP0 проходит через FIFO. Штатный пример BBB `usb_host_msc` собирается с DMA |

Для USB-тача после первого прогона понадобятся `GET_DESCRIPTOR(Configuration)`,
выбор интерфейса HID, `SET_CONFIGURATION` и `GET_DESCRIPTOR(Report)`.
В последнем запросе `wIndex` должен содержать фактический `bInterfaceNumber`
тача, а длину берём из его HID Descriptor. Затем настраиваем `Interrupt IN`
по адресу endpoint, `wMaxPacketSize` и `bInterval`.

TI даёт ориентир для этой цепочки, но его `HIDDriverOpen` смотрит интерфейс 0
и требует Boot subclass. Мышиный пример рассчитан на четырёхбайтовый формат.
Перед применением этих предположений к MPI7002 нужно прочитать его настоящий
Report Descriptor. Классы и перечисление дальше можно поручить TinyUSB,
используя свой драйвер контроллера и данные, считанные с панели. У
`usblib` TI отдельные условия в `usblib/readme.txt`, поэтому здесь
использованы структура и аппаратные сведения из StarterWare.

## Проверка

Наложение сверено побайтово со всеми восемью файлами патча. ELF загрузчика
StarterWare и его образ `boot_ti.bin` пересобраны отдельно. Пример
`am335x_usb1_device_info` в BSP сохраняет PIO, RTT и UART0. Запуск на
физической BeagleBone Black предстоит проверить.
