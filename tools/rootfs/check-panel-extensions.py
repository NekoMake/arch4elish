#!/usr/bin/python3
"""Validate the QuickJS extensions bundled in this repository.

Checks that each extension.json parses and has the required fields, that each
QuickJS entry passes a JavaScript syntax check when a QuickJS engine is
available (qjs, or Node.js as a fallback), and runs the mocked-host smoke test
in test-panel-extensions.cjs when Node.js is installed.
"""

from __future__ import annotations

import json
import os
from pathlib import Path
import shutil
import subprocess
import sys

ROOT = Path(__file__).resolve().parents[2]
EXT_DIR = ROOT / "rootfs/usr/share/denial-panel/extensions"
EXTENSIONS = {
    "org.elish.charge-control": ["main.js"],
    "org.elish.display-color": ["main.js"],
    "org.elish.speaker-tuning": ["main.js"],
    "org.elish.next-boot": ["main.js"],
}


def check_manifest(ext: str) -> None:
    path = EXT_DIR / ext / "extension.json"
    if not path.is_file():
        raise SystemExit(f"missing {path}")
    data = json.loads(path.read_text())
    for key in ("schema_version", "id", "name", "version"):
        if key not in data:
            raise SystemExit(f"{path}: missing {key}")
    if data["id"] != ext:
        raise SystemExit(f"{path}: id {data['id']!r} does not match directory {ext!r}")
    if data["schema_version"] != 1:
        raise SystemExit(f"{path}: unsupported schema_version")
    script = data.get("script")
    if not isinstance(script, dict) or script.get("engine") != "quickjs":
        raise SystemExit(f"{path}: expected quickjs script provider")
    entry = script.get("entry")
    if not isinstance(entry, str) or entry not in EXTENSIONS[ext]:
        raise SystemExit(f"{path}: unexpected entry {entry!r}")
    if not (path.parent / entry).is_file():
        raise SystemExit(f"{path.parent / entry}: missing script entry")


def main() -> int:
    for ext in EXTENSIONS:
        check_manifest(ext)
    print(f"checked {len(EXTENSIONS)} extension manifests")

    qjs = shutil.which("qjs")
    node = shutil.which("node")
    if qjs:
        for ext, entries in EXTENSIONS.items():
            for entry in entries:
                path = EXT_DIR / ext / entry
                result = subprocess.run([qjs, "-c", str(path)],
                                        capture_output=True, text=True)
                if result.returncode != 0:
                    print(result.stderr, file=sys.stderr)
                    return 1
        print("QuickJS syntax check passed")
    elif node:
        for ext, entries in EXTENSIONS.items():
            for entry in entries:
                path = EXT_DIR / ext / entry
                result = subprocess.run([node, "--check", str(path)],
                                        capture_output=True, text=True)
                if result.returncode != 0:
                    print(result.stderr, file=sys.stderr)
                    return 1
        print("Node syntax check passed (qjs not found)")
    else:
        print("qjs/node not found; skipped JavaScript syntax check")

    harness = ROOT / "tools/rootfs/test-panel-extensions.cjs"
    if node and harness.is_file():
        result = subprocess.run([node, str(harness), str(ROOT)],
                                capture_output=True, text=True)
        if result.returncode != 0:
            print(result.stdout, file=sys.stdout)
            print(result.stderr, file=sys.stderr)
            return 1
        print(result.stdout.strip())
    elif not node:
        print("node not found; skipped mocked-host extension test")
    return 0


if __name__ == "__main__":
    sys.exit(main())
