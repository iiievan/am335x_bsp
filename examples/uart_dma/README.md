# uart_dma — эхо UART0 через EDMA

Пример выполняет два обмена по восемь байт. UART0 получает данные через канал
EDMA 27 (RX) и возвращает их через канал 26 (TX). Ход теста виден в RTT,
приглашения и эхо идут через UART0.

## Подключение

Для запуска в **Debug** нужны BeagleBone Black, J-Link с подключением к JTAG
и USB–TTL-адаптер с уровнем сигналов **3,3 В**. Подключи адаптер к отладочному
разъёму **J1** на обесточенной плате.

| Контакт J1 на BeagleBone Black | Сигнал платы | Контакт адаптера |
|---|---|---|
| 1 (у белой метки) | GND | GND |
| 4 | UART0 RX | TX |
| 5 | UART0 TX | RX |

Пример подключения usb-ttl на ft232rl:
![usb_ttl](./pictures/USB_TTL.jpg)

Оставь VCC адаптера свободным и подай питание на плату отдельно.
Распиновка приведена в [руководстве BeagleBone Black](https://docs.beagleboard.org/boards/beaglebone/black/ch07.html#serial-header).

В PuTTY выбери **Serial** и порт адаптера (в Windows это `COM` с номером).
Настройки порта — **115200, 8N1, без управления потоком**. В разделе
**Terminal** поставь **Local echo** и **Local line editing** в **Force off**.

## Сборка и проверка в Ozone

1. Собери цель `am335x_uart_dma` в конфигурации **AM335x Debug** по
   [инструкции по сборке](../../START_HERE.md).
   ELF появится в `cmake_build_debug/uart_dma/am335x_uart_dma.elf`.
2. Открой [проект Ozone](ozone/am335x_uart_dma.jdebug). Если в `Project.SetHostIF`
   задан другой серийный номер, укажи номер своего J-Link. Открой сеанс PuTTY,
   выбери в Ozone **Download & Reset**, открой **RTT Terminal** и нажми **Go**.
   Скрипт J-Link подготовит DDR, Ozone загрузит туда приложение. microSD не нужна.
3. После первого приглашения `Enter exactly 8 characters:` отправь
   `12345678` без Enter. В PuTTY появится `Echo: 12345678`. После второго
   приглашения отправь `ABCDEFGH` и проверь второе эхо.
4. В RTT появятся `UART EDMA transfer 1 passed`, `UART EDMA transfer 2 passed`
   и `Both UART EDMA echo tests passed`. После двух обменов приложение
   переходит в ожидание. Для повтора запусти пример заново.

Если видно приглашение, а эхо не приходит, проверь провод **TX адаптера → J1.4**
и отправь все восемь байт до истечения тайм-аута. В случае ошибки номер
неудавшегося обмена указан в RTT.

![Успешная проверка UART0 в PuTTY](pictures/PuTTY_out.jpg)

Для оптимизированной сборки с символами выбери
[проект Ozone RelWithDebInfo](ozone/am335x_uart_dma_relwithdebinfo.jdebug).
После запуска этой сборки с microSD подключайся через
`openocd_attach.cmd uart_dma` или `./openocd_attach.sh uart_dma`.
[Памятка по OpenOCD и GDB](../../docs/OPENOCD_GDB.md).

## Что происходит в драйвере

Пример вызывает `init_dma()`, `read()` и `write()` на объекте UART0.
Драйвер управляет каналами EDMA и обслуживает D-cache перед передачей,
а также до и после приёма. Буфер приёма выровнен на 64 байта.
Полные группы по восемь байт идут через EDMA. Хвост из одного–семи байт
обрабатывается опросом UART, а для приёма действует тайм-аут.
