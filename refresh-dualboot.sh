#!/bin/bash
# 重刷 B 槽 Linux（保留 A 槽 Android）。在设备 fastboot/recovery 模式下使用。
# 流程与 README.md「刷机」一致；rootfs 走 tar+设备端 mkfs，不 raw dd。
set -e
SER=570bfecd
IMG="${1:-$HOME/.cache/kupfer/images/sm8250-xiaomi-elish-csot-gnome-mobile-minimal-full.img}"
echo "IMG=$IMG  （确认是最新构建）"
echo "设备需处于 recovery 或 fastboot；本脚本分步交互执行，不一键完成。"
echo "步骤:"
echo " 1) fastboot 擦 dtbo_b（如未擦）"
echo " 2) 刷 boot_b (boot.img 来自镜像或 /tmp/kboot)"
echo " 3) recovery 中 mke2fs + tar 解包 rootfs（含 rootfs/ 覆盖）"
echo " 4) kupfer_boot 分区更新 kernel/initramfs/dtbs"
echo " 5) fastboot set_active b"
