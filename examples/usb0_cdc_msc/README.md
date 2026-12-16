# USB0 Composite `CDC + MSC` (`FreeRTOS` + TinyUSB `0.21.0`) на BeagleBone Black Rev C

Композитное USB-устройство на порту **USB0** (`mini-B`, `IRQ 18`), объединяющее на одном кабеле:
* **CDC ACM Virtual COM Port** (интерактивная консоль управления, `EP1 IN 0x81`, `EP2 OUT/IN 0x02/0x82`);
* **Mass Storage Class (microSD на `MMC0`)** (`EP3 OUT/IN 0x03/0x83`, `CFG_TUD_MSC_EP_BUFSIZE = 4096`).

Оба класса работают одновременно поверх собственного C++ адаптера **DCD**
(`src/hal/USB/tusb_dcd_am335x.cpp`) и защищены общим мьютексом арбитража тома FreeRTOS (`g_sd_mutex`).

* **VID:PID:** `CAFE:4003` (IAD Composite — Windows автоматически загружает `usbccgp.sys` + `usbser.sys` + `USBSTOR`).
* **Расход аппаратного FIFO:** `328 B` в Full-Speed (`64 + 8 + 64 + 64 + 64 + 64`) или `2120 B` в High-Speed (`64 + 8 + 512×4`).
* **Команды CDC-консоли:** `help`, `stats`, `sd`, `eject`, `attach`, `ro`, `rw`, `led`, `uptime`, `reboot` / `reboot cold`.

## Сборка

```bash
cmake --preset debug          && cmake --build --preset usb0-cdc-msc-debug
cmake --preset relwithdebinfo && cmake --build --preset usb0-cdc-msc-relwithdebinfo
cmake --preset release        && cmake --build --preset usb0-cdc-msc-release
```

## Расследование: зависание записи больших файлов (16.12.2026)

Исходный аппаратный тест: BBB питается от USB0 mini-B, Windows видит CDC и
microSD как USB Mass Storage; BOOT (MLO/APP.BIN) работает, а копирование MP3
размером 7,69 МБ на DATA (exFAT) зависает. Карта в приложении — 4-bit / 25 MHz.
Отрывок реального лога Release до исправления:

```text
[   88.382]:    [W][usb0_cm]:   EP3 stall diag: TXCSR=2004 RXCSR=0000 RXCNT=0 TXE=000F RXE=000C EN0=000C000F RAW0=00000000 IN(0:13/13) OUT(1:2560/4096)
[   88.394]:    [W][usb0_cm]:   EP3 CBW: op=2A dir=00 lba=278336 blks=128 len=65536 rx_done=8192+2560 (pkts=4280 holds=62 drn=62 short=16 empty=0)
```

Здесь CBW (Command Block Wrapper) объявил SCSI WRITE(10) на 128 секторов
(64 КиБ). TinyUSB выдаёт его порциями по 4096 байт (64 пакета Full-Speed по
64 байта). DCD принял 8192 + 2560 = 10752 байта из 65536. Текущий
OUT-трансфер активен, RX FIFO пуст, ожидающее IRQ отсутствует; TX-трансфер
не активен. Ожидаемые оставшиеся 54784 байта так и не поступили в DCD.
Зависание повторялось на разных границах порций; монитор продолжал работать,
MMC0 не возвращал ошибок (`err=0`), затем Windows неоднократно
переинициализировала устройство. Это не доказательство ошибки exFAT и не
подтверждение зависания всей FreeRTOS. MSC экспортирует сырые сектора, а
разницу между FAT и exFAT обрабатывает ОС компьютера.

### 16.12.2026 — регрессия RX_PARK и очень медленное монтирование

Сравнивались `am335x_bsp_before.zip` (до emmc_probe) и
`am335x_bsp_current.zip` (последний архив). После предыдущей попытки
исправления WRITE(10) возник новый отказ уже при чтении, до первой записи.
Пользователь дважды наблюдал BSOD Windows. Повторять эксперимент на рабочем
ПК или карте с данными не следует.

Фрагмент реального UART0:

```text
[    0.575]: USB0 CDC+MSC mounted (full-speed, addr=8, IRQs=37, FIFO=328B)
[    2.043]: MSC stats: rd=1169 blks wr=0 blks err=0 (IRQs=9790 xfers=568) writes=0 max_write=0 ms
[    6.060]: EP3 stall diag: TXCSR=2003 RXCSR=0003 RXCNT=0 TXE=000F RXE=000C EN0=0004000F RAW0=00000000 IN(1:0/13) OUT(0:31/31)
[    6.072]: EP3 RX: parked=1 park=133 release=132 unexpected=0 overflow=0 ...
[    6.086]: EP3 CBW: op=28 dir=80 lba=264208 blks=8 len=4096 ...
tr[11] t=1630 RX_PARK csr=0003 cnt=31 xfer=31/31
tr[14] t=1637 DONE_IN csr=2000 cnt=0 xfer=4096/4096
tr[15] t=1637 ARM_IN csr=2000 cnt=0 xfer=0/13
```

Повторная регистрация устройства на 41.914 и 62.203 с ростом bus reset
2 -> 4 -> 6. На 46.232 повторился тот же stall на READ(10) 512 B, на
68.402 — на READ CAPACITY(10) 8 B. Показания RX/TX те же; последние 13
байт — CSW (Command Status Wrapper). TXCSR=0x2003: MODE_TX, FIFONOTEMPTY,
TXPKTRDY. CSW поставлен в FIFO, но завершение IN не зарегистрировано.
RXCSR=0x0003 при RXCOUNT=0: уже прочитанный CBW удерживался в RX FIFO самим
DCD предыдущей версии. MMC0 не сообщал ошибок, SD_busy=0, writes=0.
Медленное монтирование объясняется длительными повторами/сбросами USB,
а не измеренной низкой скоростью SD. Причина некорректного завершения CSW
и Windows stop code ещё требуют аппаратного подтверждения.

### Исправление (первый overlay, USB)

- Удалено искусственное удержание уже прочитанного пакета (RX_PARK/RX_REL).
  Сначала копируются данные и публикуются счётчики/состояние, затем
  RXPKTRDY очищается, включая последний пакет порции и CBW.
- При отсутствии активного буфера остаётся только реально непрочитанный
  пакет (RX_HOLD). Single-buffer FIFO может принять один такой пакет,
  следующие OUT ожидают через NAK. При новом arm разрешается IRQ и
  обслуживается непрочитанный пакет; W1C старого wrapper IRQ происходит
  до освобождения FIFO.
- Сохранены one-packet-per-IRQ, проверки переполнения, отказ без записи
  повреждённого буфера, BOT Reset Recovery, диагностика и отправка
  task-events за пределами IrqGuard. При CLEAR_FEATURE(HALT) дополнительно
  отменяется старый IN и очищается его FIFO при наличии ожидающих данных.
- `packets=acked` ожидается после успешного RX; `held` может расти при
  приходе следующего OUT до arm. `overflow=0` и `err=0` обязательны.
  Не используется фиктивное завершение CSW. HS negotiation, буфер MSC,
  FIFO allocation, тактирование, SD/MMCSD, eMMC и FreeRTOS не менялись.
- Отдельный overlay FreeRTOS предназначен для независимого эксперимента:
  пользовательские исправления mask/EOI в текущем проекте сохраняются;
  см. `examples/freertos/README.md` после его распаковки.

Опорные материалы: [AM335x TRM (SPRUH73Q), peripheral bulk OUT](https://www.ti.com/lit/pdf/spruh73),
локальный TinyUSB 0.21.0 `src/portable/mentor/musb/dcd_musb.c`.
USB BOT: CBW (31 B) -> DATA -> CSW (13 B). Ожидание свободного OUT FIFO
не должно подменять завершение DATA/CSW в IN направлении.

### Безопасная последовательность аппаратных проверок

1. Сначала сохранить образ SD/данные и взять тестовую карту. Не подключать
   проблемную прошивку снова к рабочей Windows. Новый вариант также
   экспериментальный; предпочтительно использовать Linux-хост на отдельном
   ПК. Установить первый overlay поверх корня текущего архива.
2. Первую сборку оставить FS, 4096 B и RO, без новых изменений FreeRTOS:

```powershell
cmake --preset release -DAM335X_USB0_HS_NEGOTIATION=OFF -DAM335X_USB0_MSC_BUFFER_SIZE=4096 -DAM335X_USB0_MSC_READ_ONLY=ON
cmake --build --preset usb0-cdc-msc-release
```

   Перенести MLO/APP.BIN обычным кардридером при выключенной BBB. Проверить
   открытие BOOT и DATA, чтение файла с заранее известным SHA256,
   CDC help/stats и стабильные bus reset/MSC counters. Не включать RW через
   CDC. Если зависает чтение, снять UART0 и применить отдельно FreeRTOS
   overlay, повторив тот же тест (без изменения питания/буфера).
3. Только после стабильного чтения собрать с
   `-DAM335X_USB0_MSC_READ_ONLY=OFF` и записывать на тестовую SD.
   Проверить 7,69 МБ, 64 МиБ, 256 МиБ, каталог 1000+ файлов.
   Безопасно извлечь, затем подключить вновь и сравнить SHA256 файлов
   источника и назначения. Проверить CDC во время передачи.
4. Если проблема исходной записи остаётся, отдельный A/B-тест:
   `-DAM335X_USB0_MSC_BUFFER_SIZE=512`. Ещё один независимый тест — штатное
   стабилизированное 5 В питание через DC-jack BBB (не через VBUS),
   USB0 остаётся кабелем передачи данных. USB-only питание ограничено
   PMIC 500 мА; по возможности измерить VBUS/SYS_5V, а также уточнить
   бортовое потребление для bMaxPower (дескриптор сейчас 100 мА).
5. Если Windows уже сохранила minidump, исследовать имеющийся файл из
   C:\Windows\Minidump, не воспроизводя BSOD специально. При длительном
   stall на безопасном тестовом хосте обязательны UART0 и при возможности
   отдельная USB-трасса (на уровне URB либо физическим анализатором).
   До подтверждения стабильного RW не размещать этот загрузчик в eMMC.

### Host-тесты (без BBB)

```bash
bash tests/usb/run_dcd_rx_test.sh
```

GCC 14.2 x86-64, PASS:

- DCD `-O0`, `-Os`: FS 8 МиБ + 64 КиБ, HS 64 КиБ; staged/unread RX,
  повторное IRQ, short/ZLP, overflow, reset, CBW -> DATA IN 4096/512/8 B
  -> CSW 13 B, очистка halted IN.
- Реальный TinyUSB MSC с имитацией транспорта: WRITE(10) и READ(10) по
  8 МиБ, порции 512 и 4096 B, проверка LBA/байтов/CSW, READ CAPACITY,
  failed transfer и BOT reset recovery.
- Regression EP0/CDC, Reset -> SET_ADDRESS -> CDC endpoints -> Deinit.
- Синтаксическая проверка main.cpp/DCD в конфигурации FreeRTOS.

Это не физические USB/SD тесты и не эмуляция планировщика ARM. ARM toolchain
14.3.rel1 и clang-format в окружении отсутствовали; требуется реальная
сборка/проверка на BBB. Правки вручную оформлены близко к корневой
`.clang-format`.
