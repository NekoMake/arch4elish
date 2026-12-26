#!/bin/bash
# Keep the UEFI ESP (/boot) in sync with the installed Linux kernel package.
#
# On the device /boot is the FAT32 ESP (LABEL=ESP). During image builds /boot
# is a plain directory inside root.img; the image builder copies these files
# into esp.img afterwards. No boot/aboot.img or Android boot partition is
# touched anymore.

set -e

if [ "$(id -u)" -ne "0" ]; then
  echo "This script requires root."
  exit 1
fi

if [ ! -f /etc/kupfer/deviceinfo ]; then
  echo "No deviceinfo found at /etc/kupfer/deviceinfo. This might be intentional"
  exit 1
fi

eval "$(cat /etc/kupfer/deviceinfo)"

if [ -z "${deviceinfo_dtb:-}" ]; then
  echo "deviceinfo_dtb is not set in /etc/kupfer/deviceinfo"
  exit 1
fi

dtb_base="$(basename "$deviceinfo_dtb")"
case "$dtb_base" in
  sm8250-xiaomi-elish-*)
    dtb_name="elish-${dtb_base#sm8250-xiaomi-elish-}.dtb"
    ;;
  *)
    dtb_name="elish.dtb"
    ;;
esac

# Decompress /boot/Image.gz to /boot/Image for GRUB.
if [ -f /boot/Image.gz ]; then
  tmp_image="$(mktemp /boot/.Image.XXXXXX)"
  gzip -dc /boot/Image.gz >"$tmp_image"
  chmod 0644 "$tmp_image" 2>/dev/null || true
  mv -f "$tmp_image" /boot/Image
  echo "Updated /boot/Image from /boot/Image.gz"
fi

# Copy the variant DTB to a stable name referenced by grub.cfg.
dtb_src="/boot/dtbs/${deviceinfo_dtb}.dtb"
if [ -f "$dtb_src" ]; then
  tmp_dtb="$(mktemp /boot/.dtb.XXXXXX)"
  cp "$dtb_src" "$tmp_dtb"
  chmod 0644 "$tmp_dtb" 2>/dev/null || true
  mv -f "$tmp_dtb" "/boot/${dtb_name}"
  echo "Updated /boot/${dtb_name} from ${dtb_src}"
fi

if [ ! -f /boot/Image ]; then
  echo "Missing /boot/Image (and /boot/Image.gz); cannot prepare ESP"
  exit 1
fi
if [ ! -f "/boot/${dtb_name}" ]; then
  echo "Missing /boot/${dtb_name} (from ${dtb_src}); cannot prepare ESP"
  exit 1
fi

# Generate GRUB configuration for the selected panel/fingerprint DTB.
mkdir -p /boot/EFI/BOOT
cmdline="$(printf '%s' "${deviceinfo_kernel_cmdline:-}" | tr '\n' ' ')"
tmp_grub="$(mktemp /boot/.grub.cfg.XXXXXX)"
cat >"$tmp_grub" <<EOF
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

if regexp --set=1:esp_dev '^(([^)]+))' "\$cmdpath"; then
    set root="\$esp_dev"
fi

menuentry "Arch Linux (Denial)" {
    if [ ! -e /Image ]; then
        search --no-floppy --set=root --file /Image
    fi
    if [ -e /Image ]; then
        linux /Image console=tty0 root=PARTLABEL=linux rw rootwait init=/sbin/init clk_ignore_unused pd_ignore_unused loglevel=3 quiet acpi=off $cmdline
        devicetree /$dtb_name
    else
        echo "Linux not found! cmdpath=\$cmdpath root=\$root"
        ls
        sleep 10
    fi
}

menuentry "Reboot" {
    reboot
}

menuentry "Power Off" {
    halt
}
EOF
chmod 0644 "$tmp_grub" 2>/dev/null || true
mv -f "$tmp_grub" /boot/EFI/BOOT/grub.cfg
echo "Updated /boot/EFI/BOOT/grub.cfg (dtb=$dtb_name)"

# GRUB standalone (lgs3137 BOOTAA64.EFI) embeds a fixed-size grub.cfg in its
# tar memdisk and ignores the external grub.cfg. Patch the embedded copy too.
if [ -f /boot/EFI/BOOT/BOOTAA64.EFI ] && command -v python3 >/dev/null 2>&1; then
  tmp_efi="$(mktemp /boot/.BOOTAA64.EFI.XXXXXX)"
  if python3 - /boot/EFI/BOOT/grub.cfg /boot/EFI/BOOT/BOOTAA64.EFI "$tmp_efi" <<'PY'
import sys

cfg_path, efi_path, out_path = sys.argv[1:4]
data = bytearray(open(efi_path, "rb").read())
cfg = open(cfg_path, "rb").read()
name = b"boot/grub/grub.cfg\x00"
start = 0
header = -1
size = 0
while True:
    idx = data.find(name, start)
    if idx < 0:
        break
    if data[idx + 257 : idx + 262] == b"ustar":
        raw = bytes(data[idx + 124 : idx + 136]).rstrip(b"\x00 ")
        try:
            size = int(raw, 8)
        except ValueError:
            size = -1
        if size >= 0:
            header = idx
            break
    start = idx + 1
if header < 0:
    raise SystemExit("embedded grub.cfg tar entry not found")
if len(cfg) > size:
    raise SystemExit(f"grub.cfg too large: {len(cfg)} > {size}")
data[header + 512 : header + 512 + size] = cfg + b"\n" * (size - len(cfg))
open(out_path, "wb").write(data)
PY
  then
    chmod 0644 "$tmp_efi" 2>/dev/null || true
    mv -f "$tmp_efi" /boot/EFI/BOOT/BOOTAA64.EFI
    echo "Patched embedded grub.cfg in /boot/EFI/BOOT/BOOTAA64.EFI"
  else
    rm -f "$tmp_efi"
    echo "Warning: failed to patch embedded grub.cfg in BOOTAA64.EFI" >&2
  fi
fi

# Remove artifacts from the legacy A/B ext2 boot partition workflow.
rm -f /boot/aboot.img /boot/aboot.bin
