# Дорожная карта разработки: BoobOS — микроядерная RTOS на базе AM335x BSP

**Платформа:** Texas Instruments AM335x (Cortex-A8, 512 МБ DDR3) — BeagleBone Black Rev. C  
**Стек:** C++17 (`-fno-exceptions -fno-rtti`, `-mfloat-abi=hard -mfpu=neon`), собственный HAL (`am335x_bsp`), переход с FreeRTOS на микроядро в стиле QNX Neutrino, **lwIP** (Ethernet CPSW), **wolfSSH** (SSH/SFTP), **GDB RSP** (удалённая отладка по TCP), **POSIX/newlib**  
**Цель:** Собственная модульная RTOS **BoobOS** с предсказуемым IPC, удалённым доступом по SSH, удалённой потоковой отладкой по GDB через Ethernet и возможностью собирать/запускать прикладные POSIX-приложения поверх единого BSP.

---

## Архитектурные заметки и принципы миграции

* **Поэтапная замена без поломки текущих прошивок:**
  * На время миграции `am335x_bsp` поддерживает **два бэкенда ОС** через CMake (`AM335X_OS=FREERTOS` и `AM335X_OS=BOOBOS`). Существующие примеры (`usb0_cdc_msc`, `repliclay_stepper_test`, `hdmi_*`) продолжают собираться на FreeRTOS, пока BoobOS проходит обкатку на выделенных стендах.
* **Что берём из архитектуры QNX Neutrino (по мотивам `objects.h`):**
  * **TCB (`Thread`):** `CpuContext` по смещению `0` (для быстрого ASM-переключения), ленивое сохранение VFPv3/NEON, `union BlockArgs` без динамических аллокаций, встроенная телеметрия (`running_time_us`, `timestamp_last_block`).
  * **Интрузивные приоритетные списки (`PrilList`):** единая очередь для потоков и импульсов (`Pulse` со сжатием повторов через поле `count`).
  * **Синхронный IPC (`Channel`):** три очереди (`send_queue`, `receive_queue`, `reply_queue`), zero-copy / short-buffer передача сообщений и сквозное наследование приоритетов (`client` / `real_prio`).
  * **Пул-аллокатор ядра (`SoulPool<T>`):** фиксированные O(1) пулы с учётом `used`/`highwater` без фрагментации кучи.
  * **Тонкий ISR → Pulse:** `InterruptLevel[128]` (выровнен на 16 байт для `irq << 4` с `AINTC`) + отложенные события `IntrEvent`.
* **Что осознанно НЕ тащим на первом этапе:**
  * SMP (`runcpu`/`runmask`), распределённую сеть Qnet (`VTHREAD`), Adaptive Partitioning (`APS`) и полную изоляцию процессов через `fork()` (на одноядерном AM335x для встроенных задач сначала строим модель **единого адресного пространства + POSIX threads + ELF-загрузчик**, а MMU-изоляцию процессов оставляем опциональным Этапом 7.2).

---

## Этап 0. Уборка репозитория `am335x_bsp` и подготовка фундамента — **План (приоритет #1)**

* [ ] **Очистка репозитория от лишних и пользовательских файлов (~10+ МБ):**
  * Удалить `thirdparty/tinyusb-0.21.0.zip` (4,5 МБ — уже распакован в `thirdparty/tinyusb/`).
  * Удалить `thirdparty/ff16/documents/` (`mkfs.xlsx`, `mkfatimg.zip` — >2,2 МБ, оставить `source/` и `LICENSE.txt`).
  * Сжать `examples/uart_dma/pictures/USB_TTL.jpg` (3,7 МБ → <200 КБ).
  * Удалить устаревший `src/rtt/` (заменён на `src/log/` + `src/log/sinks/RttSink.cpp`, в сборке не участвует).
  * Вынести `CMakeUserPresets.json` и все 29 файлов `examples/*/ozone/*.jdebug.user` в `.gitignore` (`git rm --cached`).
  * Убрать вложенные `examples/bootloader/.gitmodules`, `.gitignore` и `examples/freertos/.gitmodules`, `.gitignore`.
  * Вынести непрофильные файлы (`Bridge.svg`, `bridge.cir`, `GARLAND_RU.md`) из `examples/usb0_cdc_console/`.
* [ ] **Исправление `CMakeLists.txt` и структуры документации:**
  * Вынести `-Wall -Wextra` из ветки `else()` блока `if(BSP_USE_HARD_FLOAT)` в корневом `CMakeLists.txt` (сейчас при `BSP_USE_HARD_FLOAT=ON` библиотека собирается без предупреждений).
  * Собрать документацию и дорожные карты в `docs/` (`docs/roadmaps/USB_ROADMAP.md`, `docs/roadmaps/BOOBOS_ROADMAP.md`, `docs/debug/OPENOCD_GDB.md`, `docs/debug/OZONE.md`).
* [ ] **Выделение слоя ОС в CMake:**
  * Вынести FreeRTOS-порт из `examples/freertos/port/` в общий модуль (`src/os/freertos/` + `cmake/AddFreeRtos.cmake`), чтобы приложения не дублировали порт и могли переключаться между FreeRTOS и BoobOS.

---

## Этап 1. Микроядро BoobOS v0.1: `Thread`, O(1) планировщик и ASM-контекст Cortex-A8 — **План**

* [ ] **Базовые примитивы ядра (`src/kernel/`):**
  * `SoulPool<T, N>` — O(1) статический пул ядерных объектов со счётчиками `used`, `total`, `highwater`.
  * `IntrusiveList<T>` (`LINK3`-подход с `prev**`) и `PrilList` (приоритетный список с типами `Thread`/`Pulse`).
  * `Thread` (standard-layout C++17 TCB, `static_assert(offsetof(Thread, reg) == 0)`), `CpuContext` (r0–r12, sp, lr, pc, cpsr) и ленивое сохранение VFPv3/NEON (`fpudata`).
  * `Dispatcher` на 64 приоритета с O(1) выбором потока через аппаратную инструкцию ARMv7 `CLZ` (`__builtin_clzll`).
* [ ] **Низкоуровневый порт Cortex-A8 (`src/kernel/arch/arm_v7a/`):**
  * Потоки работают в режиме `SYS`, ядро и прерывания — на выделенном стеке в `SVC`/`IRQ`.
  * Векторная таблица и контекст-свитч (`SVC` для системных вызовов, `IRQ` для `AINTC` + `DMTimer`).
  * Таблица конфигурации `Syspage` (частоты, карта RAM, параметры платы) и слой `Callouts` (маскировка IRQ, чтение `DMTimer`, warm/cold reset).
* [ ] **Стенд проверки (`examples/boobos_blink_uart`):**
  * 2–3 потока разных приоритетов, `yield()`, `sleep_ms()`, учёт `running_time_us` каждого потока, сборка в `Debug`/`RelWithDebInfo`/`Release`.

---

## Этап 2. QNX-ядро IPC, прерывания и синхронизация — **План**

* [ ] **Синхронный IPC клиент-сервер (`src/kernel/ipc/`):**
  * `Channel` (`send_queue`, `receive_queue`, `reply_queue`), `MsgSend` / `MsgReceive` / `MsgReply` с `Iov` и быстрым буфером `short_msg` (64–256 Б прямо в TCB).
  * Сквозное наследование приоритетов: сервер временно работает на `max(server.real_prio, client.prio)` и откатывает приоритет при `MsgReply`.
* [ ] **Импульсы и модель «тонкий ISR → Pulse» (`src/kernel/irq/`):**
  * Таблица `InterruptLevel[128]` (строго 16 байт, `irq << 4`) поверх `HAL::INTC`.
  * `Pulse` (`code`, `value`, `priority`, `count`-сжатие одинаковых импульсов) и `IntrEvent` из `SoulPool`.
  * Перевод `UART0` (RX/TX) на драйвер-поток, принимающий импульсы из ISR.
* [ ] **Таймеры и синхронизация:**
  * Tickless-таймеры поверх аппаратного `DMTimer` (точное пробуждение без лишних 1 кГц тиков в простое).
  * `Mutex` (с priority inheritance и защитой от вложенных блокировок) и `CondVar` поверх `PrilList`.
  * Адаптер совместимости для **TinyUSB** (`osal_boobos.h`) — проверка запуска существующих `USB0`/`USB1` поверх BoobOS.

---

## Этап 3. Ethernet-подсистема AM335x (`CPSW` + `MDIO` + `LAN8710A`) и стек `lwIP` — **План**

* [ ] **Аппаратный драйвер Ethernet (`src/regs/CPSW.hpp`, `src/regs/MDIO.hpp`, `src/hal/ETH/`):**
  * Тактирование `CPGMAC0`, пинмукс `MII1` на BeagleBone Black (`beaglebone_black.cpp`), чтение заводского MAC из `CONTROL_MODULE::MAC_ID0_LO/HI`.
  * `MdioBus` + драйвер PHY **SMSC LAN8710A** (autonegotiation, link up/down, 10/100 Full-Duplex).
  * `CpswPort` + **CPDMA** (RX/TX кольца дескрипторов в `Non-cacheable` секции DDR, настроенной через `HAL::MMU`, прерывания `CPSW_RX`/`CPSW_TX` → `Pulse` в сетевой поток).
* [ ] **Интеграция `lwIP` (`thirdparty/lwip` + `src/net/`):**
  * Слой `sys_arch` поверх примитивов BoobOS (`Thread`, `Channel`/`Mutex`, `Timer`).
  * Подъём интерфейса `eth0`, DHCP-клиент + fallback на статический IP, проверка `ping` (ICMP), `ARP` и пропускной способности TCP (`iperf` / echo-сервер).

---

## Этап 4. Слой VFS / Resource Manager и POSIX-подмножество — **План**

* [ ] **Единый слой VFS и таблица дескрипторов (`src/vfs/`):**
  * Простая шина монтирования в духе QNX Resource Manager: `/dev/uart0`, `/dev/tty0`, `/dev/null`, `/mnt/sd`, `/mnt/emmc` (обёртка над `FatFs R0.16`), сокеты `lwIP` в едином пространстве `fd`.
  * Поддержка `open`, `close`, `read`, `write`, `lseek`, `ioctl`, `stat`, `poll`/`select`.
  * Псевдотерминал (`pty` — пара `master/slave` на кольцевых буферах) для проброса stdin/stdout в SSH.
* [ ] **Интеграция `newlib` и `pthreads` (`src/posix/`):**
  * Реализация reentrant syscalls `newlib` (`_open_r`, `_read_r`, `_write_r`, `_close_r`, `_sbrk_r`, `_gettimeofday_r`, `_isatty_r`) с per-thread `errno` (в TCB).
  * Базовый `pthread.h` поверх BoobOS: `pthread_create`, `pthread_join`, `pthread_mutex_*`, `pthread_cond_*`, `clock_gettime`, `nanosleep`, BSD-сокеты (`socket`, `bind`, `listen`, `accept`, `send`, `recv`).

---

## Этап 5. Удалённый доступ по SSH и встроенная консоль (`wolfSSH` + Shell) — **План**

* [ ] **Интеграция `wolfSSH` + `wolfCrypt` (`thirdparty/wolfssl`, `thirdparty/wolfssh`):**
  * Выбран `wolfSSH` (не требует `fork()`/`exec()`, предсказуемое потребление RAM, нативная работа с RTOS и сокетами `lwIP`).
  * Энтропия: аппаратный RNG AM335x (при наличии/доступе) или seed из джиттера `DMTimer` + `ADC`/MAC-адреса.
  * Авторизация по публичному ключу (`Ed25519` / `ECDSA`), хранение `host_key` и `authorized_keys` на eMMC/SD.
* [ ] **Интерактивный Shell поверх `pty` (`src/shell/`):**
  * Поддержка базовых ANSI/VT100-последовательностей, истории команд и `Ctrl+C`.
  * Системные команды диагностики (аналоги QNX): `ps` / `pidin` (состояние потоков, приоритеты, `blocked_on`, загрузка CPU по `running_time_us`), `souls` (заполнение пулов и `highwater`), `dmesg` (кольцевой лог), `ifconfig`, `ls`/`cat`/`cp`/`rm`, `reboot`, `debug` (парковка в JTAG).
  * Передача файлов по **SFTP / SCP** для заливки конфигураций и новых бинарников прямо на SD/eMMC без перетыкания карт.

---

## Этап 6. Удалённая отладка по GDB через Ethernet (GDB RSP over TCP) — **План**

* [ ] **Ядерный GDB-stub (`src/debug/gdb_stub/`):**
  * TCP-сервер (порт `2345`) в отдельном высокоприоритетном потоке, реализующий **GDB Remote Serial Protocol (RSP)**: `?`, `g`/`G` (регистры), `m`/`M` (чтение/запись памяти с безопасной проверкой адресов), `c`/`s` (continue/step), `Z0`/`z0` (программные `BKPT` с очисткой I-Cache/D-Cache), `Z1`/`z1` (аппаратные брейкпоинты через CP14 Debug Unit).
  * Поддержка многопоточной отладки (`Hg`, `Hc`, `qfThreadInfo`/`qsThreadInfo`, `qXfer:threads:read`) — `arm-none-eabi-gdb` видит все потоки BoobOS, их стеки и backtrace.
* [ ] **Архитектура «живой сети во время останова» (Thread-Stop Mode):**
  * При попадании целевого потока на `BKPT` или `Data/Prefetch Abort` ядро переводит **только отлаживаемый поток** в состояние `ThreadState::Stopped` и шлёт `Pulse` в `gdb_stub`.
  * Потоки `lwIP` и `CPSW` продолжают работать — TCP-сессия GDB не рвётся, а `arm-none-eabi-gdb` на ПК спокойно инспектирует переменные, память и шагает по коду.
  * Для отладки самого ядра/ISR (all-stop) сохраняется аппаратный JTAG + Ozone через существующий `BootControl` (`debug` → `RTC_SCRATCH`).

---

## Этап 7. Запуск сторонних POSIX-приложений (ELF Loader + MMU L2) — **План / Перспектива**

* [ ] **Этап 7.1. Динамический загрузчик ELF в едином адресном пространстве (`src/loader/`):**
  * Расширение `HAL::MMU` на полные 512 МБ DDR3 и поддержку L2-таблиц (страницы 4 КиБ, раздельные права `RW`/`RX`/`NX`).
  * Загрузчик relocatable ARM ELF (`.elf` с SD/eMMC или залитый по SFTP): разбор `PT_LOAD`, релокации, привязка к таблице экспортируемых POSIX/BoobOS символов ядра, запуск `main(argc, argv)` в новом потоке с привязкой `stdin/stdout` к текущей SSH-сессии.
  * Связка с GDB-stub: уведомление GDB о базовом адресе загруженного `.elf` (`add-symbol-file`) для мгновенной удалённой отладки загруженного приложения.
* [ ] **Этап 7.2 (Опционально). Изоляция процессов через MMU (`TTBR0` + `ASID`):**
  * Отдельные адресные пространства для приложений в режиме `USR`, системные вызовы строго через `SVC` — приближение к полноценной защищённой модели QNX.

---

## Сводная матрица этапов

| Этап | Модуль | Слой / Компоненты | Ключевой результат | Статус |
| :--- | :--- | :--- | :--- | :--- |
| **0** | Уборка репозитория | `CMakeLists.txt`, `docs/`, `src/os/` | Удалён мусор (>10 МБ), фикс `-Wall -Wextra`, общий слой ОС | **Следующий шаг** |
| **1** | Микроядро BoobOS v0.1 | `src/kernel/`, `arch/arm_v7a/` | `Thread`, `Dispatcher` (`CLZ`), `SoulPool`, `SVC`/`IRQ` свитч | План |
| **2** | QNX IPC и прерывания | `Channel`, `Pulse`, `IntrEvent`, `Timer` | `MsgSend/Recv/Reply` с PI, тонкий ISR→Pulse, `osal_boobos` для TinyUSB | План |
| **3** | Ethernet + TCP/IP | `CPSW`, `MDIO`, `LAN8710A`, `lwIP` | Живой `eth0` (100Mbit, CPDMA), DHCP, `ping`, TCP-сокеты | План |
| **4** | VFS + POSIX | `src/vfs/`, `src/posix/`, `newlib`, `pty` | `open/read/write/poll`, `pthreads`, BSD-сокеты, `FatFs` через VFS | План |
| **5** | SSH + Shell + SFTP | `wolfSSH`, `wolfCrypt`, `src/shell/` | Удалённый вход по SSH-ключу, `ps`/`souls`/`dmesg`, заливка по SFTP | План |
| **6** | Удалённый GDB | `src/debug/gdb_stub/` (RSP over TCP) | Потоковая отладка по Ethernet без разрыва сети (`BKPT`, threads) | План |
| **7** | ELF-приложения + MMU L2 | `src/loader/`, `HAL::MMU` (4 КиБ) | Запуск POSIX `.elf` с eMMC/SFTP; опционально `TTBR0`/`ASID` изоляция | Перспектива |
