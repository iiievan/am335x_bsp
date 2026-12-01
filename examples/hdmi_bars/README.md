# HDMI на BeagleBone Black Rev C

Пример выводит неподвижные полосы RGB565 из DDR. Слева направо ожидаются
белая, жёлтая, голубая, зелёная, пурпурная, красная, синяя и чёрная полосы.
Выбор режима происходит по EDID подключённого экрана. Пример ждёт HPD
до пяти секунд после запуска, поэтому удобнее включить питание панели
и подключить HDMI до старта.

## Запуск

Скопируй содержимое `source-overlay/` в корень BSP с установленным
обновлением I²C EEPROM для DDR. Если уже менял `CMakePresets.json`,
перенеси из архива пресеты `hdmi-bars`, `hdmi-bars-sd-release` и
`hdmi-bars-sd`.

| Запуск | Configure preset | Build preset | Проект Ozone |
|---|---|---|---|
| JTAG | AM335x RelWithDebInfo | HDMI Bars (Ozone RTT) | `ozone/am335x_hdmi_bars.jdebug` |
| microSD | AM335x HDMI Bars SD Release | HDMI Bars SD: MLO + APP.BIN | `ozone/am335x_hdmi_bars_sd_attach.jdebug` |

При JTAG выбери **Download & Reset**, затем **Run**. Проект использует
`tools/AM335x_DDR_Init.jlinkscript` и читает RTT 0. Для пошаговой
отладки собери ELF у себя. Если J-Link отличается от адаптера в предыдущем
примере, замени серийный номер в `Project.SetHostIF`.

Для автономного запуска положи
`cmake-build-hdmi-sd-release/examples/bootloader/MLO` и
`cmake-build-hdmi-sd-release/examples/hdmi_bars/APP.BIN` в корень
подготовленного FAT32-раздела. После загрузки для чтения RTT используй
**Attach & Halt Program** в проекте для microSD, затем **Run**.

## Разводка

На BBB Rev C выводы AM335x `LCD_DATA[15:0]`, `LCD_PCLK`, `LCD_VSYNC`,
`LCD_HSYNC` и `LCD_DE` идут на U11 TDA19988 в режиме mux 0.
`LCD_DE` соответствует площадке `lcd_ac_bias_en`. Эти сигналы также
выходят на P8.27–P8.46. В присланном netlist Repliclay этот диапазон
выводов P8 свободен. На I²C0 адрес `0x34` включает блок HDMI, адрес
`0x70` обслуживает регистры передатчика. По I²C передаются настройки TDA19988 и прочитанный EDID.
Передатчик получает EDID через отдельный DDC-интерфейс. Источники — `BBB_revC0.NET`, `struct.NET` и
[BeagleBone Black SRM](https://docs.beagleboard.org/boards/beaglebone/black/ch06.html).

## Память

Пример включает MMU штатными функциями BSP. Адреса отображены
как VA = PA, DDR описана как Normal, периферия как Device/XN,
а OCMC с буфером RTT как некэшируемая Normal. Кэш данных выключен,
поэтому LCDC читает палитру и кадр из DDR после записи процессором
и барьера перед запуском DMA. Адрес и граница кадра задаются в
`LCDDMA_FB0_BASE` и `LCDDMA_FB0_CEILING`. Это собственный DMA
контроллера LCDC. Он подаёт пиксели в FIFO растра, а LCDC гонит RGB565
на параллельный вход TDA19988.

## Что смотреть в RTT

| Строка | Что подтвердилось |
|---|---|
| `Flat mapping active, D-cache off` | BSP включил MMU, бит SCTLR.M равен 1 |
| `TDA19988 ID=0x0301` | CEC включил видеоблок и тот отвечает на I²C0. В ID возможны дополнительные биты функций |
| `HPD=1` | Панель подняла Hot Plug Detect |
| `EDID base OK` | Прочитан базовый EDID с корректной контрольной суммой |
| `Mode …` | Выбран прогрессивный режим из EDID |
| `LCDC EOF0` | DMA LCDC обработал первый кадр RGB565 |
| `HDMI video configured` | Завершилось программирование передатчика. Изображение проверяется на самой панели |

При отсутствии совместимого режима лог сохраняет сырой EDID.
В этой версии поддерживаются прогрессивные режимы до 85 МГц с шириной
кратной 16, максимальным буфером 1280×1024 и таймингами, которые помещаются
в поля LCDC. Читаются базовый блок и до двух расширений. Из CTA
распознаются 480p, 576p и 720p50/60, а также VGA 640×480.
Если EDID описывает HDMI-приёмник, передаётся AVI InfoFrame.
Формат вывода — RGB-видео.

## Источники

- [TI AM335x TRM, §8.1.6.10 и глава 13](https://www.ti.com/lit/ug/spruh73q/spruh73q.pdf)
- [BeagleBone Black System Reference Manual, HDMI Interface](https://docs.beagleboard.org/boards/beaglebone/black/ch06.html)
- [Linux TDA998x, регистры CEC, DDC и видеотайминга](https://linux.googlesource.com/linux/kernel/git/torvalds/linux/+/2b414a95b8f7307d42173ba9e580d6d3e2bcbfce/drivers/gpu/drm/bridge/tda998x_drv.c)
- [TI Processor SDK, LCDC](https://software-dl.ti.com/processor-sdk-linux/esd/docs/latest/linux/Foundational_Components/Kernel/Kernel_Drivers/Display/LCDC.html)
