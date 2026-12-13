#!/bin/bash
# Flash kupfer image (with denial) to Xiaomi Pad 5 Pro (elish) via fastboot
# Device must be in fastboot mode. Serial: 570bfecd
set -e
IMG="${1:-$HOME/.cache/kupfer/images/sm8250-xiaomi-elish-csot-gnome-mobile-minimal-full.img}"
[ -f "$IMG" ] || { echo "Image not found: $IMG"; exit 1; }
echo "Flashing $IMG ..."
echo "!! This wipes userdata. Confirm device is in fastboot and press Enter."; read
# get boot.img from the image's boot partition (offset 25600 sectors * 4096 = 104857600 bytes)
BOOTIMG="$(dirname "$IMG")/extracted-boot.img"
dd if="$IMG" of="$BOOTIMG" bs=4096 skip=25600 count=$((99*1024*1024/4096)) status=progress
fastboot -s 570bfecd flash boot "$BOOTIMG"
# flash rootfs to userdata partition
fastboot -s 570bfecd flash userdata "$IMG"
fastboot -s 570bfecd reboot
