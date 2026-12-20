# 踩坑记录

本文档收集原 README 中分散的故障排查经验。日常使用请看 [README](../README.md)。

## 登录器 / 显示

旧 greetd 方案（已废弃留档）：

- **cage 无 rotation 支持** → 曾换 sway（`transform 90`）。
- **libseat "Failed to open session: ENOSYS"**（从 ssh 启动 compositor）:
  只有真正的 logind seat 会话（PAM + tty）才行。su/ssh 会话没有 VT，必死。
  deniald 同理 —— 必须经显示管理器登录启动。
- **mutter-mobile / gnome-shell-mobile (kupfer 预编译, g-i 1.0 时代) 已移除**：
  与 ALARM gjs 1.90 (g-i 2.0) ABI 冲突 → `cannot register existing type 'GIRepository'` 崩溃循环。
  修复 = 换 stock mutter/gnome-shell 51.2（与设备上的 gdm 51.2 配套）。
  注意 flavour-gnome-mobile-minimal 元包依赖 mobile 包，换包时一并 `pacman -Rdd` 移除，
  再用 stock 包回填（gnome-keyring/flatpak/gnome-control-center 等依赖不受影响）。
- GDM 竖屏旋转由 mutter 内部处理（DSI-1 竖屏面板），无需手动 transform。
- **Denial 横屏（2026-12-12）**: 面板原生竖屏 1600x2560，Denial 要横屏须在
  `/etc/denial/outputs.conf`（系统模板）写 `transform=DSI-1,270`（**90 方向是反的**）。
  源码固化在 `rootfs/etc/denial/outputs.conf`。
- **Denial 文字/图标不显示的大坑**: flavour 必须依赖 **`vulkan-freedreno`**（Adreno
  turnip Vulkan ICD）。缺它时 Stagecraft 场景合成器报
  `ERROR_INCOMPATIBLE_DRIVER` 静默回退 GLES 合成，Adreno 的 GLES 合成路径
  渲染 Denial 自带应用文字/图标失败（滚动时文字闪烁残留甚至全消失）。
  装上后日志出现 `registered native output pools with Stagecraft Vulkan` +
  `vulkan_frames=100 gles_frames=0` 即正常。
  反例：`DENIAL_NO_VULKAN=1`（session.conf）强制全程 GLES 会更糟（文字全无），勿用。
- **libdisplay-info 版本地狱**: gnome-shell/mutter 51.x 需要 .so.3（ALARM 0.3.0+）。
  kupfer 本地 main 仓库若存有旧 0.2.0（.so.2）会**遮蔽** ALARM extra 的版本 →
  greeter 崩溃循环 `libdisplay-info.so.3: cannot open shared object file` → GDM 黑屏。
  已从本地仓库移除（repo-remove + 删 pkg），并禁用其 PKGBUILD（改名 .removed-old-0.2.0）。
- **文字消失**: 缺 emoji 字体全变方块；cairo 遇到非法 UTF-8 会静默停止后续绘制。
  已装 `noto-fonts noto-fonts-cjk noto-fonts-emoji ttf-dejavu`。

## 网络

- **WiFi/蓝牙无 MAC（2026-12-12 修复）**: QCA6390 WiFi 报 00:00 MAC、BT 报
  00:00:00:00:5A:AD（内核 quirk INVALID_BDADDR，mgmt 不发布 index）。
  rootfs 固化三件套（源自 elish-reference）:
  `usr/local/bin/elish-mac-address`（serial 派生地址，bt/wlan 分域）
  `usr/local/bin/elish-wlan-mac` + `etc/systemd/system/wlp-mac.service`（Before=NetworkManager）
  `usr/local/bin/elish-bt-mac` + `etc/systemd/system/elish-bt-mac.service`（After=bluetooth，mgmt public-addr + 重试）
  坑: wlp-mac.service 只装 service 不装 elish-wlan-mac 会 203/EXEC 失败。
- **pacman 源**: ustc 对设备 WiFi 出口超时，已换清华 tuna（rootfs/etc/pacman.conf）。
  ALARM 的 Server 直接写在 pacman.conf 的 [extra]/[alarm] 段（不走 mirrorlist）。
- USB 网络共享的注意事项见 [build-and-flash.md](build-and-flash.md#设备网络usb-gadget-nat主机侧)。

## 系统管理

- **sudo faillock 坑**: ssh 里一条命令串多个 `echo pw | sudo -S` 时第一个 sudo
  吞掉 stdin，后续报 "no password was provided" 且计入 faillock；多次后锁死。
  解法：`faillock --user user --reset`，且每条 ssh 只跑一个 sudo。
- 设备默认 shell 为 fish，ssh 远程执行命令请用 `bash -s`。
