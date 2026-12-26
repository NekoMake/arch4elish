"""UEFI / ESP helpers for the Xiaomi Pad 5 Pro (elish) image build.

The UEFI firmware image and GRUB binary are fetched from a pinned upstream
commit and verified by SHA256.  They are cached under the kupfer images cache
and never committed to this repository.
"""

import hashlib
import logging
import os
import re
import shutil
import urllib.request
from pathlib import Path
from typing import Optional

from kupferbootstrap.config.state import config

UEFI_REPO = "lgs3137/xiaomi-elish-linux"
UEFI_COMMIT = "84a638e0b5a347f4a8eff34820e2f1871f7f3412"
UEFI_BOOT_IMG_REMOTE = "edk2/boot-elish.img"
UEFI_BOOT_IMG_SHA256 = (
    "cea42343d841527272d913356fe6ba709a9df591e2741e49faf5f044f0dfef1c"
)
UEFI_BOOTAA64_REMOTE = "esp/EFI/BOOT/BOOTAA64.EFI"
UEFI_BOOTAA64_SHA256 = (
    "1a528994733e1fe64ea09519c3e8f7b4c07288a773e98c04d95d523a30b0f5f4"
)

ESP_LABEL = "ESP"
ESP_SECTOR_SIZE = 4096
ESP_MIN_SIZE_MB = 260
ESP_MAX_SIZE_MB = 476
ESP_DEFAULT_SIZE_MB = 320

GRUB_CFG_TEMPLATE = """\
insmod part_gpt
insmod fat
insmod ext2
insmod regexp
insmod search
insmod search_fs_file
insmod search_fs_uuid
insmod chain
insmod linux
insmod fdt
insmod echo
insmod ls
insmod sleep
insmod reboot
insmod halt

set timeout=5
set default=0

if regexp --set=1:esp_dev '^(([^)]+))' "$cmdpath"; then
    set root="$esp_dev"
fi

menuentry "Arch Linux (Denial)" {{
    if [ ! -e /Image ]; then
        search --no-floppy --set=root --file /Image
    fi
    if [ -e /Image ]; then
        linux /Image console=tty0 root=PARTLABEL=linux rw rootwait init=/sbin/init clk_ignore_unused pd_ignore_unused loglevel=3 quiet acpi=off {cmdline}
        devicetree /{dtb_name}
    else
        echo "Linux not found! cmdpath=$cmdpath root=$root"
        ls
        sleep 10
    fi
}}

menuentry "Reboot" {{
    reboot
}}

menuentry "Power Off" {{
    halt
}}
"""


def sha256_file(path: str) -> str:
    digest = hashlib.sha256()
    with open(path, "rb") as fd:
        for chunk in iter(lambda: fd.read(1024 * 1024), b""):
            digest.update(chunk)
    return digest.hexdigest()


def _download_verified(remote: str, dest: Path, expected_sha256: str):
    raw_url = (
        f"https://raw.githubusercontent.com/{UEFI_REPO}/{UEFI_COMMIT}/{remote}"
    )
    mirrors = [
        os.environ.get("GHPROXY", ""),
        "https://ghproxy.net",
        "https://gh-proxy.com",
        "https://ghfast.top",
        "",
    ]
    tmp = dest.with_name(dest.name + ".part")
    dest.parent.mkdir(parents=True, exist_ok=True)
    for mirror in mirrors:
        url = f"{mirror.rstrip('/')}/{raw_url}" if mirror else raw_url
        try:
            logging.info(f"Downloading UEFI asset: {url}")
            req = urllib.request.Request(
                url, headers={"User-Agent": "kupferbootstrap-elish-uefi"}
            )
            with urllib.request.urlopen(req, timeout=120) as resp, open(
                tmp, "wb"
            ) as out:
                shutil.copyfileobj(resp, out)
            if sha256_file(str(tmp)) == expected_sha256:
                os.replace(tmp, dest)
                return
            logging.warning(
                f"SHA256 mismatch for {remote} from {url}, trying next source"
            )
        except Exception as ex:
            logging.debug(f"Failed to download {url}: {ex}")
        try:
            tmp.unlink()
        except FileNotFoundError:
            pass
    # GitHub API raw fallback (works when raw.githubusercontent is blocked).
    api_url = (
        f"https://api.github.com/repos/{UEFI_REPO}/contents/"
        f"{remote}?ref={UEFI_COMMIT}"
    )
    try:
        logging.info(f"Downloading UEFI asset via GitHub API: {remote}")
        req = urllib.request.Request(
            api_url,
            headers={
                "Accept": "application/vnd.github.raw",
                "User-Agent": "kupferbootstrap-elish-uefi",
            },
        )
        with urllib.request.urlopen(req, timeout=120) as resp, open(
            tmp, "wb"
        ) as out:
            shutil.copyfileobj(resp, out)
        if sha256_file(str(tmp)) == expected_sha256:
            os.replace(tmp, dest)
            return
    except Exception as ex:
        logging.debug(f"GitHub API download failed: {ex}")
    try:
        tmp.unlink()
    except FileNotFoundError:
        pass
    raise Exception(
        f"Failed to download {remote} (expected SHA256 {expected_sha256})"
    )


def ensure_uefi_assets() -> tuple[str, str]:
    """Return (boot-elish.img path, BOOTAA64.EFI path), fetching if needed."""
    base = Path(
        os.environ.get("ELISH_UEFI_DIR")
        or os.path.join(config.get_path("images"), "uefi-src")
    )
    boot_img = base / "boot-elish.img"
    bootaa64 = base / "esp/EFI/BOOT/BOOTAA64.EFI"
    required = [
        (boot_img, UEFI_BOOT_IMG_REMOTE, UEFI_BOOT_IMG_SHA256),
        (bootaa64, UEFI_BOOTAA64_REMOTE, UEFI_BOOTAA64_SHA256),
    ]
    for path, remote, expected in required:
        if path.is_file() and sha256_file(str(path)) == expected:
            logging.debug(f"UEFI asset cached: {path}")
            continue
        _download_verified(remote, path, expected)
    return str(boot_img), str(bootaa64)


def parse_deviceinfo_file(path: str) -> dict[str, str]:
    data: dict[str, str] = {}
    with open(path, "r", encoding="utf-8", errors="replace") as fd:
        for line in fd:
            line = line.strip()
            if not line or line.startswith("#"):
                continue
            match = re.match(r"^(?:export\s+)?([A-Za-z0-9_]+)=(.*)$", line)
            if not match:
                continue
            key, value = match.groups()
            if len(value) >= 2 and value[0] == value[-1] and value[0] in "\"'":
                value = value[1:-1]
            data[key] = value
    return data


def resolve_dtb(
    device_name: str, deviceinfo: dict[str, str]
) -> tuple[str, str]:
    """Return (deviceinfo_dtb value without .dtb, ESP file name)."""
    dtb = deviceinfo.get("deviceinfo_dtb", "").strip()
    if not dtb:
        prefix = "sm8250-xiaomi-elish-"
        if device_name.startswith(prefix):
            dtb = f"qcom/{prefix}{device_name[len(prefix):]}"
        else:
            dtb = "qcom/sm8250-xiaomi-elish-csot"
    base = os.path.basename(dtb)
    prefix = "sm8250-xiaomi-elish-"
    if base.startswith(prefix):
        dtb_name = f"elish-{base[len(prefix):]}.dtb"
    else:
        dtb_name = "elish.dtb"
    return dtb, dtb_name


def render_grub_cfg(dtb_name: str, kernel_cmdline: str) -> str:
    cmdline = " ".join(kernel_cmdline.split())
    return GRUB_CFG_TEMPLATE.format(dtb_name=dtb_name, cmdline=cmdline)


GRUB_STANDALONE_CFG_PATH = b"boot/grub/grub.cfg\x00"


def patch_grub_standalone_config(efi_path: str, grub_cfg_text: str) -> bytes:
    """Replace the embedded grub.cfg inside a GRUB standalone BOOTAA64.EFI.

    lgs3137's BOOTAA64.EFI is built by grub-mkstandalone and carries a tar
    memdisk with a fixed-size boot/grub/grub.cfg; an external EFI/BOOT/grub.cfg
    is ignored.  Rewrite that tar entry in place, padding the new config to the
    original entry size so the tar header and EFI image layout stay unchanged.
    """
    with open(efi_path, "rb") as fd:
        data = bytearray(fd.read())
    new_cfg = grub_cfg_text.encode("utf-8")
    start = 0
    header = -1
    size = 0
    while True:
        idx = data.find(GRUB_STANDALONE_CFG_PATH, start)
        if idx < 0:
            break
        if data[idx + 257 : idx + 262] == b"ustar":
            raw_size = bytes(data[idx + 124 : idx + 136]).rstrip(b"\x00 ")
            try:
                candidate = int(raw_size, 8)
            except ValueError:
                candidate = -1
            if candidate >= 0:
                header = idx
                size = candidate
                break
        start = idx + 1
    if header < 0:
        raise Exception(
            f"embedded boot/grub/grub.cfg tar entry not found in {efi_path}"
        )
    if len(new_cfg) > size:
        raise Exception(
            f"generated grub.cfg ({len(new_cfg)} bytes) exceeds embedded "
            f"entry size ({size} bytes)"
        )
    data_start = header + 512
    data[data_start : data_start + size] = new_cfg + b"\n" * (size - len(new_cfg))
    logging.info(
        f"Patched embedded grub.cfg in BOOTAA64.EFI "
        f"({len(new_cfg)}/{size} bytes)"
    )
    return bytes(data)


def find_repo_root() -> Optional[str]:
    candidates = []
    env_root = os.environ.get("KUPFER_ARCH4ELISH_ROOT")
    if env_root:
        candidates.append(env_root)
    candidates.extend([os.getcwd(), "/arch4elish"])
    for candidate in candidates:
        if candidate and os.path.isdir(os.path.join(candidate, "rootfs")):
            return candidate
    return None


def module_dir_candidates(
    module_dir: Optional[str],
    repo_root: Optional[str],
    images_dir: Optional[str] = None,
) -> list[str]:
    candidates: list[str] = []
    if module_dir:
        candidates.append(module_dir)
    env_dir = os.environ.get("ELISH_MODULE_DIR")
    if env_dir:
        candidates.append(env_dir)
    kshim_root = os.environ.get("KSHIM_ROOT")
    if kshim_root:
        candidates.append(os.path.join(kshim_root, "out", "module"))
    if repo_root:
        # Preferred layout: kShimC4elish cloned inside this repository
        # (ignored by git), so the Docker repo mount covers it as well.
        candidates.append(
            os.path.join(
                repo_root,
                "kShimC4elish",
                "out",
                "module",
            )
        )
        # Legacy/compatible layout: sibling checkout next to this repository.
        candidates.append(
            os.path.join(
                os.path.dirname(repo_root),
                "kShimC4elish",
                "out",
                "module",
            )
        )
    if images_dir is None:
        try:
            images_dir = config.get_path("images")
        except Exception:
            images_dir = None
    if images_dir:
        candidates.append(os.path.join(images_dir, "module"))
    return candidates


def resolve_module_dir(
    module_dir: Optional[str], repo_root: Optional[str]
) -> str:
    candidates = module_dir_candidates(module_dir, repo_root)
    for candidate in candidates:
        if not candidate or not os.path.isdir(candidate):
            continue
        if any(
            Path(candidate).glob("elish-uefi-boot-*.zip")
        ):
            return candidate
    tried = "\n".join(f"  - {candidate}" for candidate in candidates)
    raise Exception(
        "elish UEFI boot module zip not found. Tried:\n"
        f"{tried}\n"
        "Clone kShimC4elish inside this repository and build the module:\n"
        "  git clone https://github.com/NekoMake/kShimC4elish.git kShimC4elish\n"
        "  kShimC4elish/scripts/build_module.sh\n"
        "or pass `--module-dir <dir>` / set ELISH_MODULE_DIR."
    )


def copy_module_zips(module_dir: str, images_dir: str) -> list[str]:
    zips = sorted(Path(module_dir).glob("elish-uefi-boot-*.zip"))
    if not zips:
        raise Exception(f"No elish-uefi-boot-*.zip in {module_dir}")
    copied = []
    for src in zips:
        dst = Path(images_dir) / src.name
        if src.resolve() != dst.resolve():
            shutil.copy2(src, dst)
        copied.append(str(dst))
    return copied


def write_sha256sums(images_dir: str, artifact_paths: list[str]):
    sums_path = os.path.join(images_dir, "SHA256SUMS")
    entries: dict[str, str] = {}
    for path in artifact_paths:
        name = os.path.basename(path)
        entries[name] = sha256_file(path)
    lines = [f"{entries[name]}  {name}\n" for name in sorted(entries)]
    with open(sums_path, "w", encoding="utf-8") as fd:
        fd.writelines(lines)
    return sums_path
