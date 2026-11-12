# ЛР4: Lockbox на FreeRTOS

Омельченко Богдан Юрійович, ІО-32.

Три прикладні задачі зберегли власні Sensors, Guard, CRC archive та команди
ЛР3. Sensor має пріоритет 4, MODE — 3, worker — 1. Guard і I²C захищено
окремими mutex; bounded event queue містить 8 копій подій. UART RX/EXTI
будять задачі notification, TX обслуговує IRQ. Динамічного створення задач
після startup немає. Деталі — [rtos-design.md](rtos-design.md).

Використано FreeRTOS-Kernel V11.1.0, GCC/ARM_CM0 для Cortex-M0+,
heap_4 5120 B, tick 1000 Hz, stack check2, assert і malloc-failed hooks.
Єдиний SysTick wrapper обслуговує HAL і ядро; DWT не використовується.

Парні прогони 14.11.2026 містять S1, обидва годинні S2, короткі
fault/recovery/startup/Guard комбінації, sampling та UART boundaries.
Повний C9 S3 завершився невдачею; невідомі максимуми не підставлено нулями.
Числа та вердикти — [comparison.md](comparison.md).

Шість OS experiments виконано окремими diagnostic ELF:

| Експеримент | Фактичний результат |
|---|---|
| Інверсія, 30+30 | Середнє очікування high: mutex42.031933 мс, binary208.787 мс |
| Stack overflow | Reference2048 B використовує1268 B;1216 B дає hook при check2, корупцію при check0 |
| Starvation | High2.000055 с; lower counter99→99, IDLE runtime без приросту; recovery після suspend |
| Queue exhaustion | 1000 offered,8 accepted,992 lost,8 consumed; timeout0 |
| Heap exhaustion | 800 B: actual FATAL heap до scheduler; reference5120 B |
| Tick1000/100 Hz | Обидва S3 failed; найближчий S1 IDLE55.798734/88.581897%, повний S3 висновок недоступний |

Окремий OS-cost стенд виміряв по100 notification і software-pended NVIC IRQ.
Counter notification116 мкс; GPIO150–150.5 мкс. ISR-task counter121–123 мкс,
GPIO156.2–156.75 мкс. Вони включають API/unblock/PendSV і різні точки
вимірювання, а не тільки асемблерне перемикання. Tick-body GPIO5292 імпульсів:
8.6/11.189035/28.75 мкс min/avg/max; exception entry/exit виключені.

Підтверджені причини та зміни: sensor polling RX втрачав дані під MODE
preemption (sensor4/MODE3); LTO кешував ISR-shared TX indices (volatile
разом із наявними PRIMASK sections). Reference stack та ownership handshake
виправлені в ізольованих експериментах. Функціональні режими, пороги,
формат команд, journal і виміряний erase VERIFY_FAIL збережено.

Host fakebus використовує реальні driver/sample_task/Guard:5000 healthy releases,
210 fault/recovery,120 синтетичних pauses,30 wrap reads. Fakeflash перевіряє
200 writes,65 append cuts,2113 erase/append cuts і512 bit corruptions.
Ці перевірки не емулюють планувальник, IRQ або Wokwi side effects.

Висновок: RTOS покращила ізоляцію sampling, але потребує більше RAM,
не виконала quiet40мс та command50мс і не завершила worst-case S3.
Failed FR03/04/09/10/11 — результат дослідження, а не підтверджене виконання.
