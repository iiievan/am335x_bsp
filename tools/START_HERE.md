# Подготовка microSD для BeagleBone Black

`prepare_sd_card.cmd` и `prepare_sd_card.sh` запускают один
`prepare_sd_card.py`. Сборка BSP и файлы прошивки для форматирования не нужны.

| Раздел MBR | Размер | Файловая система | Метка |
|---|---|---|---|
| 1, активный, с отступом 1 МиБ | 128 МиБ | FAT32 | `BOOT` |
| 2 | Остальное доступное место | exFAT | `DATA` |

**Форматирование удалит все разделы и файлы выбранного диска.** Если `BOOT`
и `DATA` уже есть, переходи к запуску нужного примера.

## Windows

Вставь карту и открой терминал от имени администратора в корне BSP.
Нужен Python 3.8+ в PATH или доступный через `py.exe`.

```powershell
.\tools\prepare_sd_card.cmd --dry-run
.\tools\prepare_sd_card.cmd
```

Первая команда покажет список дисков. Во второй выбери физический диск по
модели и размеру и введи `ERASE N`, где `N` — номер карты. В строке `Ready:`
будут буквы обоих томов. Политику выполнения PowerShell менять не нужно.

## Linux

Нужны Python 3.8+, `lsblk`, `sfdisk`, `umount`, `blkid`, `mkfs.fat`
и `mkfs.exfat`. В Debian и Ubuntu это пакеты `util-linux`, `fdisk`,
`mount`, `dosfstools` и `exfatprogs`.

Вставь карту и выполни из корня BSP:

```sh
sh tools/prepare_sd_card.sh --dry-run
sudo sh tools/prepare_sd_card.sh
```

Первая команда покажет список дисков. Во второй выбери **весь диск**,
например `/dev/sdb` или `/dev/mmcblk0`, и введи `ERASE /dev/sdb` с путём
своей карты. Скрипт размонтирует её разделы, проверит разметку и файловые
системы и покажет имена разделов в строке `Ready:`.

## Как записать прошивку

Скрипт ничего не копирует на карту. При запуске через Ozone и JTAG переходи
к README примера. Следующие шаги нужны для загрузки с microSD.

1. Собери цель нужного примера в **Release** или **RelWithDebInfo**.
   Файлы появятся в `cmake_build_release/<пример>/` или
   `cmake_build_relwithdebinfo/<пример>/`. [Инструкция по сборке](../START_HERE.md).
2. Открой `BOOT` в файловом менеджере. Если в Linux том ещё не смонтирован,
   выбери его в списке устройств. Скопируй в корень `BOOT` сначала `MLO`,
   затем `APP.BIN` из одной сборки и безопасно извлеки карту.
3. Вставь карту в обесточенную BeagleBone Black. Удерживай кнопку **BOOT (S2)**,
   подай питание и отпусти кнопку после включения платы.
   [Описание загрузки BeagleBone Black](https://docs.beagleboard.org/boards/beaglebone/black/ch06.html#default-boot-options).

## Примеры

- [sd_fatfs](../examples/sd_fatfs/README.md) проверяет FAT32 и exFAT на одной карте.
- [sd_blocks](../examples/sd_blocks/README.md) проверяет чтение и запись сырых секторов.
