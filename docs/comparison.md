# Lockbox: super loop і FreeRTOS

Парні вимірювання виконано 14.11.2026 у Wokwi на Nucleo-C031C6,
48 MHz, UART 115200 8N1, I²C 100 kHz. Схема й входи кожної пари однакові.
Середовище: Ubuntu 24.04, Docker, STM32 HAL, Wokwi.

Продуктові ELF SHA-256:

- ЛР3: `591c0ee8923ab6f66ceacc4acad3c561a040eec68663a281db92708c3abaa2a1`.
- FreeRTOS C9: `3e101ba12f61c3dcadc1f97a04b57cc0219212f7f345495cff76287b44bbe96b`.

| Метрика / сценарій | Super loop | FreeRTOS C9 | Висновок |
|---|---:|---:|---|
| S2 continuous ARMED, MCU мс | 3603498 | 3603500 | Обидва годинні інтервали валідні |
| S2 STATUS / max gap, мс | 7208 / 501 | 7208 / 500 | Без порушення continuity |
| S2 RX errors / TX dropped | 0 / 0 | 0 / 2 | Два dropped C9 збережено |
| S2 max absolute GPIO sample jitter, мкс | 27433.75 | 9946.7 | −63.74%; вікно 0–3605 с включає closing stats |
| S2 command max, мс | 38 | 103 | +65 мс; C9 порушує 50 мс |
| Quiet MODE max, 40/40 реакцій, мс | 31.08405 | 47.89565 | C9 порушує 40 мс |
| Stats-load sample late max / missed | 32 мс / 14 | 2 мс / 0 | Sampling краще ізольовано |
| Stats-load command max, мс | 36 | 99 | Команда стала повільнішою |
| Повний S3, MCU мс | 93155, завершено | 28182, перервано | Повний максимум C9 невідомий |
| S3 button max, мс | 34.42965 | Немає VCD | Немає підстав оголошувати RTOS кращою |
| Export 16 записів, 30 запитів | max 237.568075 мс | Зупинка під час наповнення | RTOS ціль не підтверджена |
| Flash load, B | 26596 | 28652 | +2056 B |
| RAM із linker reserves, B | 10072 | 11328 | +1256 B |

S2 PERF snapshots передують завершальному форматуванню: sample late 3/0 мс,
missed 0/0. Незалежний GPIO-аналіз включає startup і closing stats, тому його
максимуми більші. Вікна та endpoints різні; closing-stats викиди не вилучено.

У S2 C9 reported runtime: worker 17.556602%, MODE 20.122232%, sensor 6.887741%,
IDLE 55.433341%. IRQ і частина kernel work атрибутуються перерваній задачі;
це не чистий корисний CPU time. Мінімальні вільні стеки: worker 436 B,
MODE 740 B, sensor 608 B, IDLE 244 B. Heap min free 272/5120 B,
MSP used 976/1024 B. Повні S3 watermarks відсутні.

Окремі CPU diagnostic ELF дали TASK body duty 9.771716/14.455868% у тихому
12-секундному вікні та 11.948338/18.157969% під export у 10-секундному вікні.
Це інші ELF, не main S2; ці відсотки не віднімаються від reported runtime
для оцінювання накладних витрат ядра.

Обмеження причинного порівняння: ЛР3 зібрано з `-Og`, C9 з `-Os/LTO`;
TX ring змінено з 4096 на 1280 B, polling TX — на IRQ. Приріст ELF
не дорівнює чистому розміру ядра. Стеки задач уже включено до heap_4 у bss.

## Гіпотези ЛР3

- L1 спростована: quiet MODE missed 843→3507 і max 31.08405→47.89565 мс.
- L2 частково підтверджена: sampling під stats load покращився, command і TX drops погіршилися.
- L3 не досягнута: C9 full S3 обірвався; немає коректного full-S3 loss delta.
- L4 частково підтверджена: після фактичного VERIFY_FAIL обидві версії
  обслуговують 60 Guard events, pending8+lost52=60, ticket0; носій не став справним.
- L5 частково підтверджена статично: 960 B невиділеної RAM і локальні
  watermarks; повного S3 запасу стеків немає.

FR-03, FR-04, FR-09, FR-10 і FR-11 залишаються failed у повному обсязі.
Усі чотири UART-load прогони C9 не завершилися. Нескінченний USART ISR
окрема діагностична траса не підтвердила; причина зупинок невстановлена.
Erase лишив слово 0 замість FF і VERIFY_FAIL. CRC/cut-tests перевіряють
алгоритм носія на хості, не успішність flash моделі.

Для поточного бюджету та командного навантаження super loop має менші
RAM і складність та кращий quiet button maximum. RTOS виправдана потребою
в ізоляції sampling, але загальної переваги для всіх FR не доведено.
