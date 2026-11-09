"""Mechanically instrument MMIO, without changing production source or logic.

The generated source is test-only. Record its diff/hash with the results. Fake
register behavior does not establish the behavior of Wokwi or physical silicon.
"""
from pathlib import Path
import re
import sys

source = Path(__file__).parents[1] / "firmware/Board/board_io.c"
text = source.read_text()
anchor = "    bus_result_t result = transfer(address, &reg, 1, false);"
assert text.count(anchor) == 1
text = text.replace(anchor, "    fake_register_request(address,reg,length);\n" + anchor)
for reg in ("ICR", "CR2", "TXDR"):
    pattern = rf"I2C1->{reg}\s*=\s*([^;]+);"
    text, count = re.subn(pattern, lambda m: f"fake_write_{reg.lower()}({m[1]});", text)
    assert count == {"ICR": 2, "CR2": 2, "TXDR": 1}[reg], (reg, count)
text, count = re.subn(r"I2C1->CR2\s*\|=\s*([^;]+);",
                      r"fake_write_cr2(fake_read_cr2() | \1);", text)
assert count == 1
for reg in ("ISR", "RXDR"):
    text = text.replace(f"I2C1->{reg}", f"fake_read_{reg.lower()}()")
text = text.replace("SysTick->VAL", "fake_systick_val()")
text = text.replace("SysTick->LOAD", "fake_systick_load()")
assert "I2C1->" not in text and "SysTick->" not in text
out = Path(sys.argv[1])
out.parent.mkdir(parents=True, exist_ok=True)
out.write_text(text)
