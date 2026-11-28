# Lockbox

Модель контролю шафки: Омельченко Богдан Юрійович, ІО-32. Nucleo-C031C6, STM32 HAL, MPU6050 через I²C, LDR через ADC, PIR і MODE через GPIO, heartbeat, ALARM та журнал подій. Середовище: Ubuntu 24.04, Docker, STM32 HAL, Wokwi.

ЛР4 переносить власні Guard/Sensors на FreeRTOS-Kernel V11.1.0, порт GCC/ARM_CM0. Sensor має пріоритет 4, MODE 3, worker1; події передаються через bounded queue, стан і шина захищені mutex. [Будова FreeRTOS](docs/rtos-design.md), [підсумок ЛР4](docs/lab4-report.md), [кількісне порівняння](docs/comparison.md), [вимоги](docs/PRD.md), [періоди й дедлайни](docs/tasks.md), [база ЛР3](docs/baseline-lab4.md), [гіпотези порівняння](docs/limitations-current-20261101.md).

Виміряний C9: source `c9c6765aae6eaea7`, ELF SHA-256 `3e101ba12f61c3dcadc1f97a04b57cc0219212f7f345495cff76287b44bbe96b`. База ЛР3: source `484fae964f8e7cb1`, ELF SHA-256 `591c0ee8923ab6f66ceacc4acad3c561a040eec68663a281db92708c3abaa2a1`. Результати нижче належать цим ELF; нова збірка має власну ідентичність у BOOT/VERSION.

## Зібрати й запустити

```sh
make build
make test
make sanitize
make coverage
```

Конфігурація toolchain — у `docker/Dockerfile`. Збірка створює `firmware/build-lab4/lockbox.elf`, `.hex`, `.bin`; для запуску у Wokwi [wokwi.toml](wokwi.toml) використовує виміряну збірку C9, посилання на яку наведено нижче. У VS Code відкрити цю папку та виконати `Wokwi: Start Simulator`. UART 115200 8N1, банер `LB BOOT project=Lockbox lab=4`, RFC2217 localhost:48445.

## Перевірити охорону

Початково LDR 10 lux, MPU x=y=0,z=1 g. Натискання MODE понад 30 ms або `arm` починає стабільне калібрування ~500 ms. Після ARMED змінити accelX на 0.4 g: SHOCK. LDR 10→501 lux: LIGHT. Обидві причини зберігаються до MODE або `disarm`. PIR `Simulate motion` лише записує MOTION_ON/OFF. PA5 показує heartbeat, PB5 — тривогу.

Команди UART із LF: `status`, `arm`, `disarm`, `probe`, `nack`, `journal`, `history`, `persist`, `help`, `imu 69`, `imu 68`, `stats`, `stats reset`, `sample 20/10/5/2/1`. Адреса 69 дає контрольований IMU fault;68 — recovery без скидання ALARM. `sample 10/5/2/1` є діагностичним навантаженням, продуктова перевірка використовує 20 мс. Див. `python3 tools/monitor.py --help`.

## Докази й межі

Парні Wokwi-прогони 14.11.2026 підтвердили SHOCK/LIGHT/cause 3, PIR без alarm cause, NACK startup, fault/recovery та disarm/rearm. У тихому тесті 40/40 натискань дали максимум 31.08405 мс у ЛР3 та 47.89565 мс у C9: RTOS порушила ціль 40 мс. Під 32 запитами stats sample late зменшився 32→2 мс, але command max зріс 36→99 мс, TX dropped 0→15. Повний C9 S3 обірвався на 28182 мс; його максимум реакції невідомий. Lab3 S3 завершився 93155 мс із 40/40 реакціями, max 34.42965 мс.

Erase VERIFY_FAIL залишився в обох версіях: слово після erase дорівнює 0, ticket 0. Після 60Guardevents маємо pending 8+lost 52; алгоритм CRC/commit окремо перевірений host cut-tests. SDA read-анотації Wokwi розходяться з CPU/UART bytes, тому ця траса використовується для адреси, часу й витіснення, а не незалежного підтвердження payload. Failed FR-03/04/09/10/11 не вважаються виконаними.

Годинний Lab3 S2 14.11:3603498 мс безперервного ARMED,7208STATUS,gap≤501 мс,TX dropped 0/RX errors 0. Парний C9 S2:3603500 мс,7208STATUS,gap≤500 мс,RX errors0,TX dropped0→2. Обидва мають точні source/ELF identities і незалежні VCD; номінальний S2 не замінює failed S3.

- [PRD](docs/PRD.md)
- [Піни, монтаж, бюджет, альтернативи](docs/pinout.md)
- [Компоненти](docs/hardware-components.md)
- [Архітектура](docs/architecture.md)
- [Справжні записи, timings і аномалії](docs/captures/analysis.md)
- [Локальна валідація](docs/validation/README.md)
- [Результати ЛР 2](docs/lab2-report.md)

Стартовий STM32-код походить з офіційного [Wokwi ST example](https://github.com/wokwi/stm32-hello-wokwi); залежності STM32 HAL/CMSIS і [FreeRTOS-Kernel V11.1.0](https://github.com/FreeRTOS/FreeRTOS-Kernel/tree/V11.1.0) мають власні ліцензії. Guard, командний протокол, драйверні адаптери й сценарії вимірювань є прикладною частиною Lockbox.


## Звіти та виміряна прошивка

- [ЛР3: редакція звіту на час порівняння](docs/reports/lab3/Лабораторна_робота_3_Богдан_Омельченко_ІО-32.pdf)
- [ЛР3: оновлений звіт](https://github.com/lilbodyn/Lockbox/blob/2191763f8abf57987099deab38254f9f2520733d/docs/reports/lab3/%D0%9B%D0%B0%D0%B1%D0%BE%D1%80%D0%B0%D1%82%D0%BE%D1%80%D0%BD%D0%B0_%D1%80%D0%BE%D0%B1%D0%BE%D1%82%D0%B0_3_%D0%91%D0%BE%D0%B3%D0%B4%D0%B0%D0%BD_%D0%9E%D0%BC%D0%B5%D0%BB%D1%8C%D1%87%D0%B5%D0%BD%D0%BA%D0%BE_%D0%86%D0%9E-32.pdf)
- [ЛР4: фінальний звіт](docs/reports/lab4/Лабораторна_робота_4_Богдан_Омельченко_ІО-32.pdf)
- [ELF](docs/firmware/lab4/firmware.elf) · [HEX](docs/firmware/lab4/firmware.hex)
