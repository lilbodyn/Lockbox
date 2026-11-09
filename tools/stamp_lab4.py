#!/usr/bin/env python3
"""Content identity for Lab4; preserve the Lab3 source manifest and build."""
import hashlib
import json
from pathlib import Path
import subprocess

root = Path(__file__).resolve().parents[1]
files = sorted(p for p in (root / "firmware").rglob("*")
               if p.is_file() and not any(x.startswith("build") for x in p.relative_to(root).parts)
               and (p.suffix in {".c", ".h", ".s", ".ld", ".ioc"} or p.name in {"Makefile", "VERSION.txt"}))
files += [root / "firmware/Makefile", root / "diagram.json"]
records = {str(p.relative_to(root)): hashlib.sha256(p.read_bytes()).hexdigest() for p in files}
digest = hashlib.sha256(json.dumps(records, sort_keys=True).encode()).hexdigest()
base = subprocess.check_output(["git", "-C", str(root), "rev-parse", "HEAD"], text=True).strip()
(root / "firmware/Board/build_version.h").write_text(
    f'#define LB_BASE_REV "{base[:12]}"\n#define LB_SOURCE_REV "{digest[:16]}"\n')
out = root / "docs/metrics/lab4-source-manifest.json"
out.write_text(json.dumps({"base": base, "source_sha256": digest, "files": records}, indent=2) + "\n")
print(digest)
