# Сборка BSP и примеров

Нужны CMake 3.24+, Ninja и Arm GNU Toolchain (`arm-none-eabi-gcc/g++`).
Для сборки образов microSD также нужен Python 3.8+. Инструменты должны
быть доступны CMake Tools в VS Code.

## VS Code

1. В **Configure** выбери **AM335x Debug**, **AM335x Release** или
   **AM335x RelWithDebInfo**.
2. В **Build** выбери цель нужного примера, например `am335x_hdmi_bars`.
   В палитре это **CMake: Set Build Target**. Строка Build Preset может
   показывать **[Default]**. Оставь её как есть и нажми **Build**.

| Конфигурация | Что получаем в папке примера |
|---|---|
| Debug | `cmake_build_debug/<пример>/am335x_<пример>.elf` с символами, `-O0` для приложения и BSP |
| Release | `cmake_build_release/<пример>/MLO` и `APP.BIN`, `-Os` для приложения и BSP |
| RelWithDebInfo | `cmake_build_relwithdebinfo/<пример>/MLO`, `APP.BIN` и `am335x_<пример>.elf` с символами. Оптимизация совпадает с Release |

Папка `<пример>` соответствует имени каталога в `examples/`. В целях
`all` и `am335x_<пример>` используется одна схема упаковки. Промежуточный
Release ELF нужен линковщику и упаковщику и находится в `CMakeFiles`.

Для приложения загрузчик пакуется автоматически. Отдельная цель
`am335x_boot` даёт ELF загрузчика в Debug, `MLO` в Release и оба файла
в RelWithDebInfo. Цель `am335x_ddr_lab` даёт только ELF для Ozone в
Debug и RelWithDebInfo при включённом RTT.

## HDMI Bars из командной строки

```text
cmake --preset release
cmake --build cmake_build_release --target am335x_hdmi_bars
```

- **JTAG.** Собери Debug и открой
  `examples/hdmi_bars/ozone/am335x_hdmi_bars.jdebug`. Выбери
  **Download & Reset**, открой RTT и запусти программу. Скрипт J-Link
  подготовит DDR и Ozone загрузит ELF.
- **microSD.** Собери Release. Из `cmake_build_release/hdmi_bars/` скопируй
  `MLO`, затем `APP.BIN` в корень подготовленного FAT32-раздела.
  AM335x запускает MLO в SRAM, а MLO загружает приложение в DDR
  по адресу `0x80000000`.
- **Отладка после загрузки с microSD.** Собери RelWithDebInfo, скопируй
  `MLO` и `APP.BIN` из этой сборки на карту и загрузи плату.
  Для подключения к запущенной прошивке используй OpenOCD и ELF из той же
  папки. [Памятка по OpenOCD и GDB](OPENOCD_GDB.md).
- **RelWithDebInfo через JTAG.** Открой
  [проект Ozone](examples/hdmi_bars/ozone/am335x_hdmi_bars_relwithdebinfo.jdebug)
  и выбери **Download & Reset** для загрузки оптимизированного ELF с символами.

При обновлении проекта замени также `CMakeUserPresets.json`. В нём
раньше были отдельные пресеты SD и DDR Lab. Новые конфигурации используют
свои каталоги `cmake_build_*`.

Подготовка пустой карты описана в [tools/START_HERE.md](tools/START_HERE.md).
