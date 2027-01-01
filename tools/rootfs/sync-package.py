#!/usr/bin/env python3
"""Synchronize rootfs component package inputs from the canonical rootfs tree.

Each component package under pkgbuilds/main/elish-* owns a disjoint set of
files.  The generated `files/` directory is an untracked build input (like the
audio package copies) and is rsynced into ~/.cache/kupfer/pkgbuilds/ before a
package build.  Run without --check after changing rootfs files; run --check in
host validation.
"""
import argparse
import hashlib
import os
from pathlib import Path
import shutil
import stat
import sys

ROOT = Path(__file__).resolve().parents[2]
ROOTFS = ROOT / "rootfs"
PKGBUILDS = ROOT / "pkgbuilds/main"
PACKAGE_DIRS = {
    "elish-oobe": ROOT / "pkgbuilds/gnome_mobile/elish-oobe",
}

# Entries ending in "/" are recursive directories.  All other entries are
# exact files or symlinks.
PACKAGES = {
    "elish-base-config": [
        "etc/systemd/system/rmtfs.service.d/10-elish-no-mss.conf",
        "etc/tmpfiles.d/elish-dmaheap.conf",
        "etc/udev/rules.d/60-dma_heap.rules",
    ],
    "elish-boot": [
        "etc/dbus-1/system.d/org.elish.BootControl.conf",
        "etc/polkit-1/rules.d/50-elish-boot-control.rules",
        "etc/systemd/system/elish-boot-control.service",
        "etc/systemd/system/multi-user.target.wants/elish-boot-control.service",
        "usr/local/bin/elish-boot-control",
        "usr/local/bin/elish-next-boot",
        "usr/share/polkit-1/actions/org.elish.boot-control.policy",
    ],
    "elish-panel-extensions": [
        "usr/share/denial-panel/extensions/",
    ],
    "elish-charge-control": [
        "etc/elish-charge-control.conf",
        "etc/dbus-1/system.d/org.elish.ChargeControl.conf",
        "etc/systemd/system/elish-charge-control.service",
        "etc/systemd/system/multi-user.target.wants/elish-charge-control.service",
        "usr/local/bin/elish-charge-control",
        # The old GTK charging app and its desktop entry were folded into
        # org.elish.charge-control (Denial Panel).
    ],
    "elish-display-color": [
        "etc/polkit-1/rules.d/50-elish-colord.rules",
        "etc/udev/rules.d/82-elish-panel-cabc.rules",
        "usr/lib/systemd/user/elish-display-color.service",
        "usr/lib/systemd/user/graphical-session.target.wants/elish-display-color.service",
        "usr/local/bin/elish-display-color",
        "usr/local/bin/elish-hdr",
        "usr/local/lib/elish-display-color/generate-icc.py",
        "usr/share/color/icc/elish/",
    ],
    "elish-sensors": [
        "etc/polkit-1/rules.d/49-elish-sensor.rules",
        "etc/systemd/system/elish-qcom-rootfs.service",
        "etc/systemd/system/hexagonrpcd-sdsp.service",
        "etc/systemd/system/iio-sensor-proxy.service.d/10-hexagonrpcd.conf",
        "etc/systemd/system/multi-user.target.wants/elish-qcom-rootfs.service",
        "etc/systemd/system/multi-user.target.wants/hexagonrpcd-sdsp.service",
        "etc/systemd/system/multi-user.target.wants/iio-sensor-proxy.service",
        "usr/lib/sysusers.d/elish-fastrpc.conf",
        "usr/lib/udev/rules.d/60-fastrpc.rules",
        "usr/lib/udev/rules.d/81-libssc-xiaomi-elish.rules",
        "usr/local/libexec/elish-qcom-rootfs",
    ],
    "elish-fingerprint": [
        "etc/pam.d/gdm-fingerprint",
        "etc/polkit-1/rules.d/50-elish-fprint.rules",
        "etc/systemd/system/fprintd.service.d/device-policy.conf",
    ],
    "elish-network": [
        "etc/elish-netconsole.conf",
        "etc/systemd/system/elish-bt-mac.service",
        "etc/systemd/system/elish-netconsole.service",
        "etc/systemd/system/wlp-mac.service",
        "etc/systemd/system/multi-user.target.wants/elish-bt-mac.service",
        "etc/systemd/system/multi-user.target.wants/elish-netconsole.service",
        "etc/systemd/system/multi-user.target.wants/wlp-mac.service",
        "etc/tmpfiles.d/elish-bluetooth.conf",
        "usr/lib/sysctl.d/60-elish-netconsole.conf",
        "usr/local/bin/elish-bt-mac",
        "usr/local/bin/elish-netconsole",
        "usr/local/bin/elish-wlan-mac",
        "usr/local/bin/elish-mac-address",
    ],
    "elish-clock": [
        "etc/systemd/system/elish-clock-restore.service",
        "etc/systemd/system/elish-clock-save.service",
        "etc/systemd/system/elish-clock-save.timer",
        "etc/systemd/system/multi-user.target.wants/elish-clock-restore.service",
        "etc/systemd/system/timers.target.wants/elish-clock-save.timer",
        "etc/systemd/timesyncd.conf.d/10-ntp.conf",
        "usr/local/bin/elish-clock-restore",
        "usr/local/bin/elish-clock-save",
    ],
    "elish-desktop": [
        "etc/systemd/system/display-manager.service",
        "etc/systemd/system/elish-firstboot.service",
        "etc/systemd/system/multi-user.target.wants/elish-firstboot.service",
        "etc/systemd/system/gdm.service.d/10-oobe.conf",
        "etc/tmpfiles.d/elish-dotfiles.conf",
        "usr/local/bin/elish-display-manager",
        "usr/local/bin/elish-firstboot",
        "usr/local/bin/elish-provision-user",
        "usr/local/bin/elish-oobe-cleanup",
        "usr/share/elish/dotfiles/",
        "usr/share/kupfer-firstboot/denial-settings.json",
    ],
    "elish-oobe": [
        "etc/denial-oobe/config.toml",
        "etc/sway/oobe.conf",
        "etc/polkit-1/rules.d/50-elish-oobe-greeter.rules",
        "etc/sysusers.d/zz-elish-greeter.conf",
        "etc/tmpfiles.d/elish-greeter.conf",
        "etc/tmpfiles.d/elish-wayland-sessions.conf",
        "usr/local/bin/elish-greeter-session",
        "usr/local/bin/elish-oobe-client",
        "usr/local/bin/elish-oobe-finish",
    ],
    "elish-update": [
        "etc/pacman.d/elish-mirrorlist",
        "usr/local/bin/elish-update",
    ],
}

# Files intentionally kept in the rootfs overlay only (owned by another
# package, or precompiled/private artifacts not duplicated into pkgbuilds).
OVERLAY_ONLY = {
    # Owned by ALARM / denial / gdm / greetd / plymouth / pipewire-alsa.
    "etc/alsa/conf.d/99-pipewire-default.conf",
    "etc/denial/outputs.conf",
    "etc/gdm/custom.conf",
    "etc/greetd/config.toml",
    "etc/pacman.conf",
    "etc/plymouth/plymouthd.conf",
    "usr/bin/monitor-sensor",
    "usr/bin/ssccli",
    "usr/lib/libssc.so.2",
    "usr/lib/systemd/system/iio-sensor-proxy.service",
    "usr/lib/udev/rules.d/80-iio-sensor-proxy.rules",
    "usr/share/dbus-1/system.d/net.hadess.SensorProxy.conf",
    "usr/share/polkit-1/actions/net.hadess.SensorProxy.policy",
    "usr/share/wayland-sessions/denial.desktop",
    # Owned by device-sm8250-xiaomi-elish-common.
    "etc/udev/rules.d/60-goodix-qsee.rules",
    "etc/udev/rules.d/61-fpc-qsee.rules",
    # Owned by device-sm8250-common (audio package).
    "etc/modprobe.d/50-snd-soc-sm8250.conf",
    "etc/wireplumber/wireplumber.conf.d/61-elish-mic-format.conf",
    "etc/wireplumber/wireplumber.conf.d/99-elish-speaker-compressor.conf",
    "usr/lib/elish-speaker",
    "usr/lib/systemd/system/elish-speaker.service",
    "usr/share/alsa/ucm2/Xiaomi/elish/elish.conf",
    "usr/share/alsa/ucm2/Xiaomi/elish/HiFi.conf",
    "usr/share/alsa/ucm2/conf.d/sm8250/sm8250.conf",
    "etc/systemd/system/multi-user.target.wants/elish-speaker.service",
    # Precompiled historical binaries kept as overlay-only artifacts.
    "usr/bin/hexagonrpcd",
    "usr/lib/libhexagonrpc.so.0.5",
    "usr/libexec/iio-sensor-proxy",
}

OVERLAY_PREFIXES = (
    "usr/share/qcom/",
    "usr/share/fonts/",
    "usr/local/bin/__pycache__/",
)


def selected_paths(package: str) -> list[str]:
    result = set()
    for entry in PACKAGES[package]:
        source = ROOTFS / entry.rstrip("/")
        if entry.endswith("/"):
            if not source.is_dir():
                raise SystemExit(f"missing rootfs directory: {entry}")
            for path in sorted(source.rglob("*")):
                if path.is_file() or path.is_symlink():
                    result.add(str(path.relative_to(ROOTFS)))
        else:
            if not (source.is_file() or source.is_symlink()):
                raise SystemExit(f"missing rootfs path: {entry}")
            result.add(entry)
    return sorted(result)


def is_private(rel: str) -> bool:
    return any(rel.startswith(prefix) for prefix in OVERLAY_PREFIXES)


def file_mode(path: Path) -> int:
    return stat.S_IMODE(os.lstat(path).st_mode)


def copy_entry(source: Path, target: Path):
    target.parent.mkdir(parents=True, exist_ok=True)
    if source.is_symlink():
        if target.exists() or target.is_symlink():
            target.unlink()
        os.symlink(os.readlink(source), target)
    else:
        shutil.copyfile(source, target)
        os.chmod(target, file_mode(source))


def check_entry(source: Path, target: Path) -> bool:
    if source.is_symlink():
        return target.is_symlink() and os.readlink(source) == os.readlink(target)
    if not target.is_file() or target.is_symlink():
        return False
    return (
        file_mode(source) == file_mode(target)
        and source.read_bytes() == target.read_bytes()
    )


def sync_package(package: str, check: bool) -> bool:
    package_dir = PACKAGE_DIRS.get(package, PKGBUILDS / package)
    if not (package_dir / "PKGBUILD").is_file():
        raise SystemExit(f"missing PKGBUILD for {package}")
    files_dir = package_dir / "files"
    paths = selected_paths(package)
    ok = True
    if check:
        expected = set(paths)
        actual = set()
        if files_dir.is_dir():
            for path in files_dir.rglob("*"):
                if path.is_file() or path.is_symlink():
                    actual.add(str(path.relative_to(files_dir)))
        if expected != actual:
            print(f"{package}: file list out of sync (missing={sorted(expected - actual)}, extra={sorted(actual - expected)})", file=sys.stderr)
            ok = False
        for rel in paths:
            if not check_entry(ROOTFS / rel, files_dir / rel):
                print(f"{package}: out of sync: {rel}", file=sys.stderr)
                ok = False
        return ok
    if files_dir.exists():
        shutil.rmtree(files_dir)
    files_dir.mkdir(parents=True)
    for rel in paths:
        copy_entry(ROOTFS / rel, files_dir / rel)
    print(f"{package}: synced {len(paths)} files")
    return True


def check_coverage():
    assigned = set()
    for package in PACKAGES:
        assigned.update(selected_paths(package))
    unclassified = []
    for root, dirs, files in os.walk(ROOTFS):
        for name in files:
            path = Path(root) / name
            rel = str(path.relative_to(ROOTFS))
            if is_private(rel) or rel in OVERLAY_ONLY or rel in assigned:
                continue
            unclassified.append(rel)
        # os.walk does not list symlinked directories as files; include symlinks.
        for name in dirs:
            path = Path(root) / name
            if path.is_symlink():
                rel = str(path.relative_to(ROOTFS))
                if is_private(rel) or rel in OVERLAY_ONLY or rel in assigned:
                    continue
                unclassified.append(rel)
    if unclassified:
        raise SystemExit(
            "unclassified rootfs paths (add to PACKAGES or OVERLAY_ONLY): "
            + ", ".join(sorted(unclassified))
        )


def main():
    parser = argparse.ArgumentParser(description=__doc__)
    parser.add_argument("--check", action="store_true")
    args = parser.parse_args()
    check_coverage()
    ok = True
    for package in sorted(PACKAGES):
        ok = sync_package(package, args.check) and ok
    if args.check and not ok:
        raise SystemExit(1)
    print("rootfs component package inputs match rootfs")


if __name__ == "__main__":
    main()
