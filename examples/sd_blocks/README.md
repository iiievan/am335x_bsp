# sd_blocks — чтение и запись секторов microSD

Пример проверяет драйвер карты на MMC0 BeagleBone Black без файловой системы.
Он работает с секторами по 512 байт и выводит результат в RTT.

**Возьми отдельную карту без важных данных.** Пример временно перезаписывает
секторы начиная с LBA 8192 (смещение 4 МиБ). При штатном завершении он
восстанавливает исходные байты и проверяет их. Сбой записи, сброс или
отключение питания могут оставить эти секторы изменёнными. При стандартной
разметке они находятся внутри первого раздела.

## Как запустить

Для запуска через JTAG подходит исправная microSD с разметкой или без неё.
Чтобы повторить тест на стандартной карте с MBR или загрузиться с карты,
воспользуйся [инструкцией для Windows и Linux](../../tools/START_HERE.md).

### Через Ozone

1. Вставь карту в BeagleBone Black, подключи J-Link и собери цель
   `am335x_sd_blocks` в конфигурации **AM335x Debug** по
   [инструкции по сборке](../../START_HERE.md).
   ELF появится в `cmake_build_debug/sd_blocks/am335x_sd_blocks.elf`.
2. Открой [проект Ozone](ozone/am335x_sd_blocks.jdebug). Если в `Project.SetHostIF`
   задан другой серийный номер, укажи номер своего J-Link. Выбери **Download & Reset**,
   открой **RTT Terminal** и нажми **Go**. Скрипт J-Link подготовит DDR, Ozone
   загрузит туда ELF.

### Загрузка с microSD

Собери ту же цель в **Release** и возьми файлы из `cmake_build_release/sd_blocks/`.
[Порядок копирования MLO и APP.BIN и запуска платы](../../tools/START_HERE.md#как-записать-прошивку).
Результаты теста выводятся через RTT.

Для прямой загрузки оптимизированного ELF с символами есть
[проект Ozone RelWithDebInfo](ozone/am335x_sd_blocks_relwithdebinfo.jdebug).
Для подключения после загрузки с карты используй
`openocd_attach.cmd sd_blocks` или `./openocd_attach.sh sd_blocks`.
[Памятка по OpenOCD и GDB](../../docs/OPENOCD_GDB.md).

## Что проверяется

1. Инициализация карты. Пример выводит тип, имя из CID, адрес RCA и ёмкость.
2. Чтение LBA 0. В журнале видны первые 64 байта и наличие сигнатуры `55 AA`
   в конце сектора. Пример продолжает работу и без этой сигнатуры.
3. Чтение восьми последовательных секторов начиная с LBA 0 (4096 байт).
4. Запись с проверкой и восстановлением, сначала одного, затем восьми
   секторов начиная с LBA 8192. После каждой серии ожидается
   `original content restored and verified`.
5. Чтение LBA 0 в буфер со смещением на один байт. Ожидается
   `unaligned read succeeded`.

Полный проход завершается строкой `SD block test finished successfully`.
Если карта слишком мала для области записи, пример завершится после чтения
и сообщит `skipping the write test`. Для проверки файлов на FAT32 и exFAT
используй [sd_fatfs](../sd_fatfs/README.md).

## Реальный запуск на карте 16 ГБ

Сокращённый лог с BeagleBone Black. Карта определилась как SDHC/SDXC
с ёмкостью 14 940 МиБ. Для передачи выбран 4-битный режим с настройкой на 25 МГц.

```text
[    0.000]: [I][sd_blk]: card identified: SDHC/SDXC, product 'SD???', RCA 0x0001
[    0.000]: [I][sd_blk]: capacity: 30597120 blocks of 512 bytes (14940 MiB)
[    0.000]: [I][sd_blk]: bus: 4-bit, 25000000 Hz
[    0.000]: [I][sd_blk]: LBA 0 carries the 0x55AA boot signature: this looks like a partitioned card
[    0.000]: [I][sd_blk]: multi block read of 4096 bytes succeeded
[    0.000]: [I][sd_blk]: --- write test: 1 block(s) at LBA 8192 ---
[    0.000]: [I][sd_blk]: pattern verified over 512 bytes
[    0.000]: [I][sd_blk]: original content restored and verified
[    0.000]: [I][sd_blk]: --- write test: 8 block(s) at LBA 8192 ---
[    0.000]: [I][sd_blk]: pattern verified over 4096 bytes
[    0.000]: [I][sd_blk]: original content restored and verified
[    0.000]: [I][sd_blk]: unaligned read succeeded
[    0.000]: [I][main]: SD block test finished successfully
```

В этом прогоне `SD???` — имя из CID с заменой непечатных байтов на `?`.
Обе проверки записи завершились восстановлением исходных данных и их
побайтовой сверкой.
