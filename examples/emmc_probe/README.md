# Проверка eMMC на MMC1 BeagleBone Black Rev C

1. В VS Code выбери **Debug**, затем сборку **eMMC Probe (Debug)** или цель
   `am335x_emmc_probe`. Из терминала выполни `cmake --preset debug` и
   `cmake --build --preset emmc-probe-debug`.
2. Открой [проект Ozone](ozone/am335x_emmc_probe.jdebug), сделай
   **Download & Reset**, запусти приложение и открой **RTT Terminal**, канал 0.
3. В RTT должны появиться `EXT_CSD rev=...`, число секторов и итог
   `MMC1 eMMC probe passed`. При сбое журнал покажет разрядность,
   номер последней команды и снимок регистров контроллера.

Пример отдельно инициализирует eMMC в режимах 1, 4 и 8 бит. Для каждого
режима читает LBA0 одиночной командой, LBA0–1 многоблочной командой
и последний сектор. Данные в 4 и 8 бит сравниваются с результатом
в 1 бит. Тесту подходят как пустая eMMC, так и eMMC с уже записанной
системой. Все обращения к пользовательским секторам выполняются на чтение.

`mmcsd1_t::init()` включает MMC1 и настраивает его выводы и напряжение 3,3 В.
`Card::init_emmc()` отправляет инициализационные такты и `CMD0`, затем
выполняет `CMD1` в open-drain, назначает RCA командой `CMD3` и читает
`EXT_CSD` командой `CMD8` после выбора устройства. Ёмкость в секторах по
512 байт берётся из `SEC_COUNT[215:212]`. Для 4 и 8 бит драйвер записывает
`BUS_WIDTH[183]` командой `CMD6`, проверяет R1 и статус `CMD13`,
переключает контроллер и повторно читает EXT_CSD на новой ширине.
На фазе передачи используется legacy SDR. При запросе 25 МГц делитель
контроллера даёт 24 МГц. Поддерживается адресация по 512-байтным секторам
пользовательской области.

## Связь с USB Mass Storage

`usb0_msc_sd` экспортирует съёмную microSD на MMC0. Для будущего запуска
MSC из eMMC понадобятся raw-образ первой стадии для AM335x ROM и путь
загрузчика, который читает MSC-приложение с MMC1. Текущий загрузчик читает
`APP.BIN` с MMC0, поэтому для проверки здесь используется запуск в DDR
через J-Link.

- [BeagleBone Black System Reference Manual, eMMC Circuit Design](https://docs.beagleboard.io/boards/beaglebone/black/ch06.html)
- [TI AM335x TRM, §18 MMC/SD/SDIO](https://www.ti.com/lit/ug/spruh73q/spruh73q.pdf)
- [JEDEC JESD84-B51, §6.4 и §7.4](https://e2e.ti.com/cfs-file/__key/communityserver-discussions-components-files/791/JESD84_2D00_B51-_2800_1_2900_.pdf)
