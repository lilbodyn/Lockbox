"""Reject interrupted/combined hour claims; these are host parser checks only."""
import importlib.util
from pathlib import Path
import contextlib
import io
import json
import sys
import tempfile
import types

path = Path(__file__).parents[1] / "tools/lab4_collect.py"
spec = importlib.util.spec_from_file_location("collector", path)
collector = importlib.util.module_from_spec(spec)
spec.loader.exec_module(collector)
valid = [(n, "ARMED", 0, 0) for n in range(0, 3601001, 500)]
assert collector.validate_status(valid, 3600000, "ARMED")["valid"]
assert not collector.validate_status(valid[:100], 3600000)["valid"]
assert not collector.validate_status(valid[:4000] + valid, 3600000)["valid"]
assert not collector.validate_status(valid[:10] + valid[20:], 3600000)["valid"]
assert not collector.validate_status([(n, "OFF", 0, 0) for n in range(0, 3601001, 500)], 3600000, "ARMED")["valid"]

# Replay the observed rejection shape: the collector must stop immediately,
# preserve raw bytes, and never certify a nominal ARMED interval.
class RejectedArmingPort:
    def __init__(self):
        self.reads = 0

    def __enter__(self):
        return self

    def __exit__(self, *args):
        return False

    def write(self, data):
        return len(data)

    def read(self, count):
        self.reads += 1
        assert self.reads == 1, "collector continued after actual ARM_REJECTED"
        return (b"LB BOOT source=fixture\r\n"
                b"LB STATUS ms=518 mode=OFF dropped=0 rx_errors=0\r\n"
                b"LB EVENT seq=3 ms=2574 type=ARM_REJECTED mode=OFF\r\n")


prior_serial = sys.modules.get("serial")
prior_args = sys.argv
try:
    sys.modules["serial"] = types.SimpleNamespace(
        serial_for_url=lambda *a, **k: RejectedArmingPort(), SerialException=RuntimeError)
    with tempfile.TemporaryDirectory() as temp:
        root = Path(temp)
        for name in ["test.elf", "test.hex", "diagram.json", "source.tar.gz"]:
            (root / name).write_bytes(b"host fixture only")
        sys.argv = ["collector", "rehearsal", "--output", str(root / "output"),
                    "--elf", str(root / "test.elf"), "--hex", str(root / "test.hex"),
                    "--diagram", str(root / "diagram.json"), "--source", "fixture",
                    "--source-archive", str(root / "source.tar.gz")]
        with contextlib.redirect_stdout(io.StringIO()):
            collector.main()
        result = json.loads((root / "output/S2.result.json").read_text())
        assert result["reason"] == "arm_rejected" and not result["valid"]
        assert (root / "output/uart.raw").stat().st_size > 0
        assert json.loads((root / "output/state.json").read_text())["phase"] == "ARMING"
finally:
    sys.argv = prior_args
    if prior_serial is None:
        sys.modules.pop("serial", None)
    else:
        sys.modules["serial"] = prior_serial
print("PASS continuous S2 validator and rejected-arming capture (host fixtures only)")
