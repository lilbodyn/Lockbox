# Виміряна база ЛР3 для порівняння Lockbox

База — власна super-loop реалізація Nucleo-C031C6, source
`484fae964f8e7cb195ec5a3d413a9cb406f8f9d6c21041568ff3d5a529d6dac7`.
ELF SHA-256:
`591c0ee8923ab6f66ceacc4acad3c561a040eec68663a281db92708c3abaa2a1`.
HEX SHA-256:
`6bdc00688a6d26ef0f7743f005319e3b14fb4e655df73d489e3cd2610d153182`.

Точні джерела, залежності, конфігурація та build recipe збережено в
`baseline-lab3-frozen-source.tar.gz` відповідного пакета вимірювань.
ARM rebuild відтворює load image SHA-256
`fbbedd295a2c183985589445c4d590e547161c60df4a830d287696e0d1960cee`.
Debug ELF metadata від rebuild може відрізнятися; тотожність виконавчого
образу перевірено окремо. Старі сусідні BIN/MAP не визначають цю базу.

## Однакові умови

48 MHz, UART1152008N1, I²C100kHz, MPU0x68 ±4g, LDR PA0,
PIR PA10, MODE PA1, ALARM PB5. Середовище: Ubuntu 24.04, Docker,
STM32 HAL, Wokwi. Періоди й часові цілі — [tasks.md](tasks.md).
П'ять власних гіпотез — [limitations-current-20261101.md](limitations-current-20261101.md).

Парні прогони 14.11.2026 повторили S1/S2/S3, startup, SHOCK/LIGHT/PIR,
комбіновані причини, calibration timeout, SDA fault/recovery,
20/10/5/2/1мс sampling boundary, stats load, UART320/1280/5120/11520 hostB/s,
40 quiet button edges та30 max16-record exports. GPIO, UART і source
identities збережено в окремих пакетах кожного запуску.

## Фактичні результати

- S2:3603498мс continuousARMED,7208STATUS,maxgap501мс,TXdropped0,RXerrors0.
- S3:93155мс,40/40 responses,max34.42965мс; command77мс порушує50мс.
- Quiet40edges:max31.08405мс; MODE missed843 за60062мс.
- Stats load:sample late32мс,missed14; command36мс,TXdropped0.
- Max16export:30/30 complete; RX-LF→останнійTX-LF max237.568075мс.
- UART320hostB/s:valid;1280:TXdrops13930/gap8000мс;5120/11520:foregroundstall.
- Після erase лишається0 замістьFF, VERIFY_FAIL іticket0.

Годинний GPIO window0–3605000мс включає startup/closingstats:
maxabsolute samplejitter27433.75мкс. Останній PERF snapshot маєsamplelate3мс,
missed0,deadlines0 іMSP1208/2048B; він передує closingstats.
Це різні endpoints, а не взаємозамінні оцінки.

Повне порівняння з поточною FreeRTOS реалізацією — [comparison.md](comparison.md).
Історичні результати попередніх кандидатів не підставляються за ці ELF.
