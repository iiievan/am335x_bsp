# HDMI Mouse (Beagle Paint + дублирующий лог на дисплее + Hot-Plug)

Пример объединяет вывод HDMI (`TDA19988` + `LCDC` в `RGB565`), USB1 Host
для HID-мыши (проверено на Logitech B100 `046D:C077`) и встроенный
**дублирующий экранный лог** в шапке `DRAW PAD` во всех трёх конфигурациях
(`Debug`, `RelWithDebInfo`, `Release`).

## Логирование по конфигурациям

| Конфигурация | Основной канал лога | Дублирующий канал на экране | Выход |
|---|---|---|---|
| **Debug** | `RTT` (можно выбрать `UART0` / `BOTH` через `AM335X_HDMI_LOG`) | 2 последние строки (`I`/`W`/`E`) в шапке `DRAW PAD` | ELF (Ozone) |
| **RelWithDebInfo** | `RTT` (или `UART0` / `BOTH` через `AM335X_HDMI_LOG`) | 2 последние строки (`I`/`W`/`E`) в шапке `DRAW PAD` | ELF + `MLO` / `APP.BIN` |
| **Release** | **Только `UART0` (115200 8N1, без SEGGER RTT)** | 2 последние строки (`I`/`W`/`E`) в шапке `DRAW PAD` | `MLO` + `APP.BIN` (microSD) |

Экранный приёмник (`ScreenLogSink`) регистрируется параллельно с основным
`RttSink` / `UartSink`, складывает форматированные строки `INFO`/`WARN`/`ERROR`
в компактный RAM-буфер без обращений к framebuffer внутри `LOG_*` и сбрасывает
их на экран посимвольным diff-выводом **только в паузах простоя мыши**
(либо не чаще раза в 120 мс при непрерывном рисовании), поэтому мерцаний нет.

## Что на экране

* **Верхняя панель статуса:** статус USB1 (`WAITING USB MOUSE` / `USB OK #N VID:PID`),
  индикаторы кнопок `[L] [M] [R]` и координаты `X:.... Y:....`.
* **4 интерактивные кнопки (`BTN 1`, `BTN 2`, `BTN 3`, `RESET`):** ЛКМ переключает
  `ON`/`OFF`, ПКМ меняет цвет, `RESET` очищает холст, кнопки и колесо.
* **Шапка `DRAW PAD` + экранный лог:**
  * верхняя строка — подсказка управления, текущий размер кисти `BRUSH=N` и бейдж
    сборки (`DBG RTT+LCD` / `RWDI RTT+LCD` / `REL UART0+LCD`);
  * две строки ниже — живой дублирующий лог с цветовой индикацией уровня
    (бирюзовый `I`, янтарный `W`, красный `E`).
* **Поле рисования и шкала колеса:** ЛКМ рисует бирюзовым, ПКМ — жёлтым,
  СКМ центрирует курсор, колесо меняет толщину кисти (`1..5`) и двигает шкалу `WHEEL`.

## Сборка и запуск

```bash
cmake --preset debug          && cmake --build --preset hdmi-mouse-debug
cmake --preset relwithdebinfo && cmake --build --preset hdmi-mouse-relwithdebinfo
cmake --preset release        && cmake --build --preset hdmi-mouse-release
```

Для запуска Release с microSD скопируй `MLO` и `APP.BIN` из
`cmake_build_release/hdmi_mouse/` на карту памяти.
