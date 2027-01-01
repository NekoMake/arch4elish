#!/usr/bin/env python3
"""Synchronize audio package inputs and checksums from canonical rootfs files."""
import argparse
import hashlib
from pathlib import Path
import re
import shutil

ROOT = Path(__file__).resolve().parents[2]
FILES = {
    "usr/share/alsa/ucm2/Xiaomi/elish/elish.conf": "elish.conf",
    "usr/share/alsa/ucm2/Xiaomi/elish/HiFi.conf": "elish_HiFi.conf",
    "usr/share/alsa/ucm2/conf.d/sm8250/sm8250.conf": "sm8250.conf",
    "usr/lib/elish-speaker": "elish-speaker",
    "usr/lib/systemd/system/elish-speaker.service": "elish-speaker.service",
    "etc/wireplumber/wireplumber.conf.d/61-elish-mic-format.conf":
        "61-elish-mic-format.conf",
    "etc/wireplumber/wireplumber.conf.d/99-elish-speaker-compressor.conf":
        "99-elish-speaker-compressor.conf",
    "etc/modprobe.d/50-snd-soc-sm8250.conf": "50-snd-soc-sm8250.conf",
}

if __name__ == "__main__":
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true")
    args = parser.parse_args()
    package = ROOT / "pkgbuilds/device/device-sm8250-common/PKGBUILD"
    for source, target in FILES.items():
        source = ROOT / "rootfs" / source
        target = package.parent / target
        if args.check:
            if not target.exists() or source.read_bytes() != target.read_bytes():
                raise SystemExit(f"out of sync: {target}")
        else:
            shutil.copyfile(source, target)
    sources = [
        "elish.conf",
        "elish_HiFi.conf",
        "sm8250.conf",
        "sm8250-common.conf",
        "elish-speaker",
        "elish-speaker.service",
        "elish-speaker-compressor.c",
        "elish-speaker-eq.c",
        "61-elish-mic-format.conf",
        "99-elish-speaker-compressor.conf",
        "50-snd-soc-sm8250.conf",
    ]
    hashes = [hashlib.sha256((package.parent / name).read_bytes()).hexdigest() for name in sources]
    checksums = "sha256sums=(" + "\n            ".join(repr(value) for value in hashes) + ")"
    text = package.read_text()
    updated = re.sub(r"sha256sums=\([^)]*\)", checksums, text)
    if args.check and text != updated:
        raise SystemExit("PKGBUILD source checksums are out of sync")
    if not args.check:
        package.write_text(updated)
    print("audio package inputs and checksums match rootfs")
