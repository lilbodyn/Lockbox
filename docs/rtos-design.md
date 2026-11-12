# Lockbox на FreeRTOS

Власна модель шафки продовжує PRD і алгоритми Guard/Sensors з ЛР3. Струс від 350 mg, світловий стрибок від 600 ADC counts, median-of-three, три підтвердження, debounce 30 ms, 25 стабільних відліків і timeout калібрування 2 s збережені. OFF є знятою охороною/сервісним станом, CALIBRATING готує ARMED; ALARM зберігає незалежні SHOCK/LIGHT до disarm. PIR сам не додає cause. Механічного замка немає.

| Задача | Пріоритет | Стек, слів / байтів | Очікування і відповідальність |
|---|---:|---:|---|
| mode | 3 | 224 / 896 | EXTI notification або timeout 1 tick; release 1 ms і debounce; критерій MODE 40 ms |
| sensor | 4 | 256 / 1024 | delay-until, період 20 ms; I²C/ADC/PIR, фільтри та Guard |
| worker | 1 | 384 / 1536 | RX notification або 1 tick; команди, telemetry/heartbeat, один archive/export step |
| IDLE | 0 | 80 / 320 | Створюється ядром; WFI вимкнено |

Розміри стеків — стартовий бюджет для вимірювання, не доведений запас. Кінцеві watermarks і статуси зберігаються у власних raw/results; ARM build не встановлює їх достатність.

Guard callback виконує timestamp/perf, GPIO reaction/alarm і копіювання event packet до queue. Форматування `LB LATENCY`/`LB EVENT` виконує worker після приймання packet; response timestamp залишається моментом producer, а не моментом виводу. Callback підключається тільки після створення queue. Отже, mode/sensor не викликають libc formatter під час події. Integer-only форматування після старту scheduler має одного власника — worker; UART IRQ лише переносить байти. Пакет містить незмінну копію події та source/response/name для latency; name посилається на постійний literal, не на стек producer. Переповнення має явний OSQUEUE lost counter. Остаточний запас стеків перевіряється на MCU.

Фаза sensor визначається `release_t.next`. Після `stats reset`/`sample` наступне очікування перераховується до цього epoch, з мінімумом один kernel tick; раннє пробудження лише повторно перевіряє `release_due`. `vTaskDelayUntil` не залишає приховану стару фазу, яка могла б створити штучний late_max. Вирівнювання перевірено host-моделлю на 19 зсувах, тисячах releases та 32-bit wrap; це не вимір MCU.

```mermaid
flowchart LR
  exti[EXTI PA1] -->|FromISR notify| mode[mode p3]
  uart[USART2 RX] -->|IRQ ring + notify| worker[worker p1]
  tick[SysTick] -->|delay-until| sensor[sensor p4]
  mode --> state[Guard mutex]
  sensor --> state
  worker --> state
  sensor --> bus[I2C mutex]
  worker --> bus
  state -->|event copy, nonblocking| queue[8-event OS queue]
  queue --> worker
  worker --> archive[CRC journal, two internal flash pages]
  worker --> tx[bounded TX ring]
  tx --> irq[USART2 TX IRQ]
```

sensor витісняє mode/worker. I²C acquisition і polling не тримають Guard mutex: sensor спочатку читає локальний observation, потім атомарно публікує acceleration/light разом із Guard. Команди probe/imu використовують той самий I²C mutex. Порядок bus→state не має зворотного state→bus у власній прикладній логіці. Guard callbacks не чекають storage: OS queue копіює подію з нульовим timeout, а `LB OSQUEUE lost` рахує відмови приймання. Worker одноосібно змінює archive_t; внутрішня queue 8, CRC і commit doubleword збережені. Відмова erase залишається явним degraded state.

TX ring має 1280 B проти 4096 B у ЛР3: ця зміна потрібна для бюджету 12 KiB і є відмінністю умов буферизації. Тому менші втрати не можна пояснювати лише ОС. Рядок спочатку формується у локальному буфері; його копіювання і публікація head захищені PRIMASK. TX ISR передає байти; RX ring зберігає час/epoch і відкидає пошкоджений рядок до LF. Всі integer-only логи лишаються сумісними за старими префіксами та полями. Нові рядки ОС додаються окремо.

Ядро: офіційний FreeRTOS-Kernel V11.1.0; незмінений GCC/ARM_CM0 для ARMv6-M, `configENABLE_MPU=0`, без FPU і BASEPRI. Порт Cortex-M4F не відповідає ARMv6-M. IRQ→kernel використовує лише FromISR API; порт M0 захищає структури через PRIMASK. SysTick/PendSV мають найнижчий пріоритет; USART2/EXTI — 1. SVC/PendSV ведуть безпосередньо до portasm. SysTick wrapper один раз обслуговує HAL і один раз ядро: 1 HAL ms на 1000 Hz, 10 HAL ms на 100 Hz. Це спільний handler, не два незалежні SysTick. На 100 Hz HAL/perf timestamps квантуються 10 ms; GPIO/VCD лишається незалежним методом. HAL_Delay у задачах не використовується.

`heap_4`, 5120 B; об'єкти створюються тільки перед scheduler. malloc-failed/stack-overflow/assert завершують роботу fail-safe UART-повідомленням без залежності від queue/mutex. Preemption увімкнено. Time slicing і idle-yield вимкнено: у продуктових задач різні пріоритети. Software timers, event groups, MPU та newlib per-task reentrancy не ввімкнено; прикладний код не викликає malloc і не форматує float. Немає потреби створювати окрему задачу на кожну FR.

Старі `LB PERF`, `STAT`, `RELEASE`, `LATENCY`, `COMMAND` використовують ту саму coarse HAL clock для порівняння. OS run-time stats використовують HAL tick + SysTick VAL; pending tick враховується, 32-bit microsecond clock має wrap приблизно через 4294.967 s. S2 триває менше цього; для довших вікон потрібне окреме розширення. Tick cost вимірює тіло HAL+kernel між двома VAL readings, без exception entry/exit. Notification cost включає API, scheduler і відновлення контексту; ISR→mode cost включає очікування готовності mode. Це не повний instruction-only context-save cost.

PB6 високий лише тоді, коли scheduler виконує mode. Разом із SAMPLE/STORE і BUTTON/REACTION у VCD він дає фрагмент витіснення. Маркери SAMPLE/STORE охоплюють wall time, включно з часом витіснення; run-time stats є іншим виміром. Повний текстовий trace доступний лише у спеціальному diagnostic build і не змішується з продуктовими S2.

Окремі `DIAG=1..9` ELF перевіряють inversion mutex/binary, stack reference і hooks on/off, starvation, queue overload, heap exhaustion та 100 notification switches. Це експерименти ядра, не перевірка FR продукту. Зміна тіку перевіряється також повним продуктовим S3 з 1000 і 100 Hz. Для кожного ELF зберігаються власні build flags, hashes, raw і captures.
