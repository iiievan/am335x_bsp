# edma_test — проверка DMA и QDMA на AM335x

Пример проверяет EDMA3 на BeagleBone Black. Он передаёт данные между
буферами в DDR, ждёт завершения и сравнивает содержимое. Для передачи
обслуживается D-cache, а прерывания AINTC доставляют завершения и ошибки.
Для проверки нужны плата и RTT через J-Link.

## Сборка и запуск

Во всех конфигурациях собирай цель `am335x_edma_test`.
[Общая инструкция по сборке](../../START_HERE.md).

| Конфигурация | Каталог от корня BSP | Что использовать |
|---|---|---|
| **AM335x Debug** | `cmake_build_debug/edma_test/` | `am335x_edma_test.elf` для Ozone |
| **AM335x Release** | `cmake_build_release/edma_test/` | `MLO` и `APP.BIN` для microSD |
| **AM335x RelWithDebInfo** | `cmake_build_relwithdebinfo/edma_test/` | Пара файлов для microSD и ELF с символами |

- **Debug.** Открой [проект Ozone](ozone/am335x_edma_test.jdebug).
  При необходимости подставь серийный номер J-Link в `Project.SetHostIF`.
  Выбери **Download & Reset**, открой **RTT Terminal** и продолжи выполнение.
  Скрипт J-Link подготовит DDR, Ozone загрузит туда ELF.
- **Release / RelWithDebInfo.** [Подготовь карту и скопируй MLO и APP.BIN из одной сборки](../../tools/START_HERE.md).
  Для отладки уже работающего приложения с карты укажи ELF из
  `cmake_build_relwithdebinfo/edma_test/` в отдельном проекте Ozone.
  За основу можно взять
  [профиль I²C для microSD](../i2c_eeprom/ozone/am335x_i2c_eeprom_sd_attach.jdebug),
  заменить путь в `File.Open` и выбрать **Attach & Halt Program**.

Результаты тестов выводятся по RTT, канал 0. Открой RTT до запуска,
чтобы увидеть весь прогон даже при большом числе сообщений. На UART0
доступны короткие строки запуска приложения.

## Что проверяется

| Раздел журнала | Проверка | Ожидаемый результат |
|---|---|---|
| `A-transfer test` | A-синхронизация на всех каналах DMA и QDMA | `DMA: 64/64 PASSED`, `QDMA: 8/8 PASSED` |
| `AB-transfer test` | AB-синхронизация на всех каналах DMA и QDMA | Те же два счётчика |
| `Chain-transfer test` | Связанные параметры PaRAM на всех каналах DMA и QDMA | Те же два счётчика |
| `Ping-Pong test` | Чередование двух буферов на DMA 0 и 1 | `Hardware Ping-Pong test` с `PASSED` для обоих каналов |
| `Selflink test` | Повторная загрузка собственного PaRAM на DMA 0 и 1 | `PASSED` после 5 и 10 передач |
| `all triggerfields test` | Восемь вариантов запуска QDMA 3 записью слова PaRAM | `PASSED` для полей 0–7 |

Тесты выполняются последовательно. Для одиночных передач проверяется
64-байтный буфер. При сбое лог показывает режим, канал и причину
(`ERROR`, `TIMEOUT` или первое несовпадение данных).

`EDMA test finished` отмечает конец прогона. Для оценки результата
проверь счётчики всех трёх серий и строки `PASSED` в дополнительных
тестах. После прогона CPU переходит в ожидание.
