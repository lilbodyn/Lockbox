#!/usr/bin/env python3
"""MCU-clock collection with exact identities and a continuous S2 validator.

Does not start/stop a simulator. Raw bytes and failed runs are always retained.
The simulator must use the exclusive experiment lease and an isolated folder.
"""
import argparse
import hashlib
import json
from pathlib import Path
import re
import shutil
import time

STATUS = re.compile(rb"^LB STATUS ms=(\d+) mode=(\w+).*?dropped=(\d+) rx_errors=(\d+)")


def validate_status(records, required_ms, expected_mode=None):
    errors = []
    if len(records) < 2:
        return {"valid": False, "errors": ["fewer than two complete STATUS records"], "mcu_interval_ms": 0}
    deltas = [b[0] - a[0] for a, b in zip(records, records[1:])]
    if any(d <= 0 for d in deltas):
        errors.append("MCU time reset or regression")
    if max(deltas) > 2000:
        errors.append("STATUS continuity gap above 2000ms")
    span = records[-1][0] - records[0][0]
    if span < required_ms:
        errors.append("insufficient continuous MCU interval")
    if expected_mode and any(r[1] != expected_mode for r in records):
        errors.append("unexpected product mode")
    # A dropped or RX-error counter is a measured product result, not a reset.
    return {"valid": not errors, "errors": errors, "mcu_interval_ms": span,
            "status_count": len(records), "max_gap_ms": max(deltas),
            "dropped_first_last": [records[0][2], records[-1][2]],
            "rx_errors_first_last": [records[0][3], records[-1][3]]}


def main():
    ap = argparse.ArgumentParser(description=__doc__)
    ap.add_argument("scenario", choices=["S1", "S2", "S3", "rehearsal", "fault", "boundary", "app", "profile", "statsload", "cal", "uartload", "export16"])
    ap.add_argument("--output", type=Path, required=True)
    ap.add_argument("--elf", type=Path, required=True)
    ap.add_argument("--hex", type=Path, required=True)
    ap.add_argument("--diagram", type=Path, required=True)
    ap.add_argument("--source", required=True)
    ap.add_argument("--source-archive", type=Path, required=True)
    ap.add_argument("--port", type=int, default=48445)
    ap.add_argument("--required-ms", type=int)
    ap.add_argument("--host-timeout", type=int, default=28800)
    ap.add_argument("--flood-rate", type=int, choices=[320,1280,5120,11520])
    args = ap.parse_args()
    if args.scenario == "uartload" and args.flood_rate is None:
        ap.error("uartload requires --flood-rate in host bytes/second")
    import serial
    required = args.required_ms or {"S1": 120000, "S2": 3601000, "rehearsal": 240000,
                                   "S3": 90000, "fault": 30000, "boundary": 185000, "app": 45000, "profile": 60000, "statsload": 65000, "cal":45000, "uartload":90000, "export16":65000}[args.scenario]
    args.output.mkdir(parents=True, exist_ok=False)
    inputs=args.output/"inputs"; inputs.mkdir()
    identity={}
    for key, original in [("elf",args.elf),("hex",args.hex),("diagram",args.diagram),("source_archive",args.source_archive)]:
        copy=inputs/original.name; shutil.copy2(original,copy)
        identity[key]={"path":str(copy.resolve()),"loaded_from":str(original.resolve()),"sha256":hashlib.sha256(copy.read_bytes()).hexdigest()}
    collector_copy=inputs/"collector.py";shutil.copy2(Path(__file__),collector_copy)
    identity["collector"]={"path":str(collector_copy.resolve()),"loaded_from":str(Path(__file__).resolve()),"sha256":hashlib.sha256(collector_copy.read_bytes()).hexdigest()}
    for original in args.diagram.parent.iterdir():
        if original.name=="wokwi.toml" or original.name=="build-identity.json" or ".chip." in original.name:
            copy=inputs/original.name; shutil.copy2(original,copy)
            identity[original.name]={"path":str(copy.resolve()),"sha256":hashlib.sha256(copy.read_bytes()).hexdigest()}
    (args.output / "identity.json").write_text(json.dumps(identity, indent=2))
    origin = time.monotonic()
    buffer = bytearray()
    version = False
    records = []
    first_ms = last_ms = None
    phase = "CONNECTING"
    setup = False
    end_requested = None
    latest_status_host = time.monotonic()
    schedule = []
    commands = []
    reason = "interrupted"
    result = None
    flood_last_host = None
    flood_credit = 0.0
    elapsed = -1
    raw_path = args.output / "uart.raw"
    try:
        connect_deadline=time.monotonic()+180
        while True:
            try:
                connection=serial.serial_for_url(f"rfc2217://localhost:{args.port}", baudrate=115200, timeout=.05)
                break
            except serial.SerialException:
                if time.monotonic()>=connect_deadline: raise
                time.sleep(.25)
        latest_status_host=time.monotonic()
        with connection as port, raw_path.open("wb") as raw:
            def send(command):
                port.write((command + "\n").encode("ascii"))
                commands.append({"host_s": time.monotonic() - origin, "mcu_ms": last_ms, "command": command})

            send("help"); send("status")
            phase = "VERSION_GATE"
            while time.monotonic() - origin < args.host_timeout:
                if time.monotonic()-latest_status_host>60:
                    reason="status_stalled_60s"; break
                data = port.read(4096)
                if data:
                    raw.write(data); raw.flush(); buffer.extend(data)
                if args.scenario == "uartload":
                    now = time.monotonic()
                    if setup and 16000 <= elapsed < 76000:
                        if flood_last_host is not None:
                            flood_credit += (now-flood_last_host)*args.flood_rate
                            count = min(int(flood_credit)//8,128)*8
                            if count:
                                payload=b"journal\n"*(count//8)
                                written=port.write(payload)
                                flood_credit -= written
                                commands.append({"host_s":now-origin,"mcu_ms":last_ms,
                                                 "flood_bytes":written,"pattern":"journal\\n",
                                                 "target_host_Bps":args.flood_rate})
                        flood_last_host = now
                    else:
                        flood_last_host = None
                        flood_credit = 0.0
                while b"\n" in buffer:
                    line, _, rest = buffer.partition(b"\n"); buffer[:] = rest
                    if (args.source.encode() in line and (line.startswith(b"LB VERSION") or line.startswith(b"LB BOOT"))) or (args.source == "lab=5" and line.startswith(b"LB HELP ") and b"|TASKS|STACK|QSTAT" in line):
                        version = True
                    if args.scenario in {"S2", "rehearsal"} and b"type=ARM_REJECTED " in line:
                        reason = "arm_rejected"
                        break
                    match = STATUS.search(line)
                    if not match:
                        continue
                    ms = int(match[1]); last_ms = ms; latest_status_host=time.monotonic()
                    if version and not setup:
                        send("sample 20"); send("disarm"); send("stats reset")
                        if args.scenario in {"S2", "rehearsal", "fault"}:
                            send("arm")
                        if args.scenario == "S3":
                            schedule = [(1000+n*1200, "arm") for n in range(10)]
                            schedule += [(1750+n*1200, "disarm") for n in range(10)]
                            schedule += [(14000, "status"), (15000, "stats reset")]
                            schedule += [(16000 + n * 400, "journal") for n in range(115)]
                            schedule += [(16000 + n * 2000, "status") for n in range(23)]
                            schedule += [(63000, "stats"), (64000, "imu 69"), (69000, "imu 68"), (74000, "status")]
                        elif args.scenario == "statsload":
                            schedule=[(2000+n*1500,"stats") for n in range(30)]+[(51000,"stats"),(55000,"status")]
                        elif args.scenario == "export16":
                            # Fill the real16-record ring with realGuard events,
                            # then request30 isolated exports at1.5s spacing.
                            # No hoststatus/stats traffic during measuredexports.
                            schedule=[(1000+n*1200,"arm") for n in range(10)]
                            schedule += [(1750+n*1200,"disarm") for n in range(10)]
                            schedule += [(16000+n*1500,"journal") for n in range(30)]
                        elif args.scenario == "profile":
                            schedule=[(16000,"arm")]+[(26000+n*500,"journal") for n in range(24)]+[(40000,"stats"),(44000,"status"),(52000,"status")]
                        elif args.scenario == "app":
                            schedule=[(14000,"arm"),(22000,"status"),(27000,"imu 69"),(28000,"status"),(29500,"imu 68"),(30000,"journal"),(31000,"status"),(32000,"disarm"),(34000,"status"),(35000,"arm"),(40000,"stats")]
                        elif args.scenario == "cal":
                            schedule=[(1000,"arm"),(3500,"status"),(5000,"arm"),(7000,"status"),
                                      (27000,"imu 69"),(27500,"disarm"),(28000,"arm"),(30500,"status"),
                                      (31500,"imu 68"),(33000,"arm"),(35000,"status"),(40000,"stats")]
                        elif args.scenario == "uartload":
                            # Closest driverload check after the seeded S3 model
                            # exited before injection. OFF/empty RAM is explicit;
                            # this does not establish worst-case journal export.
                            schedule=[(14000,"status"),(15000,"stats reset"),(80000,"status"),(86000,"stats")]
                        elif args.scenario == "fault":
                            schedule = [(8000,"status"),(12000,"status"),(14000,"status"),(20000,"stats")]
                        elif args.scenario == "boundary":
                            for i, period in enumerate([20, 10, 5, 2, 1]):
                                t = 2000 + i * 35000
                                schedule += [(t, f"sample {period}"), (t + 400, "stats reset"), (t + 30000, "stats")]
                            schedule += [(178000, "sample 20")]
                        schedule.sort()
                        setup = True; phase = "RUNNING"; first_ms = ms
                    if not setup:
                        continue
                    elapsed = ms - first_ms
                    mode = match[2].decode()
                    if args.scenario in {"S2", "rehearsal"} and not records and mode != "ARMED":
                        state = {"phase": "ARMING", "source_confirmed": version,
                                 "mcu_latest_ms": ms, "mode": mode,
                                 "host_elapsed_s": time.monotonic() - origin}
                        temp = args.output / "state.tmp"
                        temp.write_text(json.dumps(state, indent=2))
                        temp.replace(args.output / "state.json")
                        first_ms = ms
                        continue
                    records.append((ms, mode, int(match[3]), int(match[4])))
                    due_clock=ms if args.scenario in {"app","fault","cal"} else elapsed
                    while schedule and due_clock >= schedule[0][0]:
                        _, command = schedule.pop(0); send(command)
                    if elapsed >= required and end_requested is None:
                        send("stats"); send("persist"); end_requested = ms; phase = "DRAINING"
                    state = {"phase": phase, "source_confirmed": version, "mcu_first_ms": first_ms,
                             "mcu_latest_ms": ms, "mcu_elapsed_ms": elapsed,
                             "host_elapsed_s": time.monotonic() - origin,
                             "model_speed": elapsed / 1000 / max(.001, time.monotonic() - origin)}
                    temp = args.output / "state.tmp"
                    temp.write_text(json.dumps(state, indent=2)); temp.replace(args.output / "state.json")
                    if end_requested is not None and ms - end_requested >= 3000:
                        reason = "complete"; break
                if reason in {"complete", "arm_rejected"}:
                    break
            else:
                reason = "host_timeout"
    except Exception as exc:
        reason = f"{type(exc).__name__}: {exc}"
    finally:
        result = validate_status(records, required, "ARMED" if args.scenario in {"S2", "rehearsal"} else None)
        result.update(scenario=args.scenario, source_confirmed=version, reason=reason, identity=identity,
                      host_elapsed_s=time.monotonic() - origin, vcd_validation="pending simulator stop/export")
        result["valid"] = result["valid"] and version and reason == "complete"
        if raw_path.exists(): result["uart_sha256"] = hashlib.sha256(raw_path.read_bytes()).hexdigest()
        (args.output / "commands.json").write_text(json.dumps(commands, indent=2))
        (args.output / ("S2.result.json" if args.scenario in {"S2", "rehearsal"} else "result.json")).write_text(json.dumps(result, indent=2))
    print(json.dumps(result, indent=2))


if __name__ == "__main__":
    main()
