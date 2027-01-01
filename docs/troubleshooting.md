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
- **首启 `rootfsresize` 不扩容（2026-12-26，`mkinitcpio-kupfer-hooks 0.2-4`）**：
  设备无 RTC，initramfs 的 `rootfsresize` 在 `rtc-pm8xxx` probe（约 4.6s）之前运行，
  系统时钟仍是 1970 年。`e2fsck` 在 `time(0) < 2010-01-01` 时设置
  `E2F_FLAG_TIME_INSANE`，跳过未来时间修正且不更新 `s_lastcheck`；镜像构建后
  主机挂载注入 `rootfs/` 会让 `s_mtime` 晚于 `s_lastcheck`，`resize2fs` 因而拒绝
  并报 `Please run 'e2fsck -f ...' first.`。hook 现在记录 `/dev/kmsg` 日志，
  在 `e2fsck -fy` 返回码 `<4` 后执行 `resize2fs -f`。实机重刷验证根分区 7.6G→76G。
- **`nt36523` 首次启动黑屏/Oops（2026-12-26，`0038` + `7.3.8-2`）**：
  probe 超时路径释放 `ts` 后 panel follower 仍挂在 panel 上，后续 prepare 解引用
  已释放对象。已改为显式 `drm_panel_add_follower()` 并在 probe 失败与 `remove()`
  中解除；实机多次启动及重刷后 0 Oops，触摸屏正常。

## 启动链（kShim + UEFI）

- **首次 UEFI 启动报 `/elish-csot.dtb not found`（2026-12-26）**：`BOOTAA64.EFI` 是
  `grub-mkstandalone` 生成的，内嵌固定大小的 `boot/grub/grub.cfg`；外部
  `EFI/BOOT/grub.cfg` 被忽略。`kupferbootstrap/src/kupferbootstrap/image/uefi.py`
  的 `patch_grub_standalone_config()` 会在构建时等长原地替换内嵌 tar 条目（新配置用
  换行填充），设备端 `update-bootimg` 也做同样修补。只改外部文件会导致 GRUB 仍加载
  旧配置；改完需重新 `image build` 或重新运行 `update-bootimg`。
- **请求页与 AVB / OTA**：模块安装后活动槽 boot 变为「原厂 Android + kShim + UEFI」
  合体镜像，AVB hash 失配是预期，必须保持 bootloader 解锁，不要刷 `vbmeta` 或重新锁
  bootloader。Android OTA 会覆盖活动槽 boot，升级后需重新 root 并重装
  `elish-uefi-boot` 模块；ESP 与 `linux` 分区不受影响。
- **切换系统只写请求页**：不要用 `dd` 整分区或 `qbootctl set_active` 切换系统。Android
  用模块按钮 / KernelSU WebUI，Linux 用 `sudo elish-next-boot request android|uefi|auto`；
  请求页为 2 × 4 KiB（`ELISHREQ`，取最高有效 generation，CRC32 校验，损坏回退另一页），
  优先级为有效请求页 > 菜单触摸/音量键临时选择 > SDAM 上次选择 > manifest 默认项。
  有效请求页（`android`/`uefi`）会跳过菜单直接启动目标；需要菜单时写 `auto`。以普通用户
  运行 `elish-next-boot` 且未指定 `--boot` 时会直接提示需要 `sudo`，避免误报找不到 boot。
- **模块还原**：原厂 boot 备份在 `/data/adb/elish-uefi-boot/boot${SLOT}.img`（附
  `.sha256`）。`elish-boot-repack restore --device /dev/block/by-name/boot_${SLOT} --backup
  /data/adb/elish-uefi-boot/boot${SLOT}.img` 仅在当前仍是合体镜像时逐字节还原；若已被
  OTA 覆盖则跳过，避免把旧镜像写回新系统。
- **ESP 容量与扇区**：`esp.img` 使用 FAT32 + 4096 B 逻辑扇区，默认 320 MiB，下限
  260 MiB、上限 476 MiB；小于 260 MiB 会 `mkfs.vfat` 失败或无法刷入。
- **netconsole 持久化（2027-01-01）**：`elish-network` 提供默认关闭的
  `elish-netconsole.service`。在设备 `/etc/elish-netconsole.conf` 设置 `ENABLED=true`、
  `REMOTE_IP=<receiver-ip>`；USB gadget 点到点链路使用 `REMOTE_MAC=ff:ff:ff:ff:ff:ff`，
  避免主机 USB 网卡重新枚举后静态 MAC 失效。服务等待 `usb0` 获得 IPv4 地址后加载模块，
  同时启用 hardlockup/softlockup/hung-task backtrace；接收端监听 UDP 6666 并落盘。
  2027-01-01 实机验证服务自启动及广播传输；一次 60 秒组合压测捕获到 CPU4 hard lockup，
  多核锁死后 USB 网络仍会中断，因此只能保证发送锁死前能够发出的日志，不能替代串口。
- **刚启动就重启延迟 / 偶发卡死（2026-12-26 修复）**：`iio-sensor-proxy` 开机后约
  33 秒阻塞在同步传感器初始化（SDSP registry 未就绪，期间不处理 SIGTERM），而 unit
  默认 `TimeoutStopSec=90s`，导致重启等待 28–30 秒甚至更久。drop-in
  `rootfs/etc/systemd/system/iio-sensor-proxy.service.d/10-hexagonrpcd.conf` 增加
  `TimeoutStopSec=2s` 后，实机 5 轮 SSH 一上线立即重启全部在 42–49 秒内恢复；日志可见
  `iio-sensor-proxy.service: State 'stop-sigterm' timed out. Killing.` 后正常停止
  `hexagonrpcd-sdsp`。
- **USB gadget 网卡/网络**：Linux 下设备为 `172.16.42.1`，主机为 `172.16.42.2`；网卡名
  每次重新枚举可能变化，用 `ip -br addr` 确认。主机 Docker 刷新 iptables 会清掉自定义
  FORWARD 规则，断网先查这里。
- **kShim 菜单触摸（NT36523，2026-12-26 修复）**：
  - `CrQupResources` 的 `bus_pins`/`bus_config` 数组越界写坏相邻字段，导致 GPIO10
    （SCLK）被误写成 `0x00c3`；QUP4 SE4 正确映射为 GPIO8 MISO / GPIO9 MOSI /
    GPIO10 SCLK / GPIO11 CS，IRQ 为 GPIO39；TLMM 偏移必须用 SM8250 `pins_8250` 表
    （GPIO8–11 `0x908000`–`0x90B000`，GPIO39 `0x527000`，加 base `0xF000000`），
    不能按 `0x1000 * pin` 或 8150 表计算。
  - 触摸芯片在关机/重启时被原厂驱动写 `HOST_CMD=0x11` 进入 deep sleep，kShim 必须先
    自行加载 NT36523 固件（header/ILM/DLM/info、bootloader reset、hw CRC、分块写
    SRAM、auto-copy、FW CRC、boot ready），并在 `boot_ready` 后等待
    `RESET_STATE_REK (0xA1)`；成功后 `fw_state=0xA3`。固件不放在 `runtime` 槽位，
    而是作为 manifest `Blob`（`Firmware-csot` / `Firmware-boe`）随合体 boot 携带，
    运行时按 bootargs `msm_drm.dsi_display0=`（`k81_42_02_0a` CSOT / `k81_35_02_0b`
    BOE）选择。
  - Linux 下触摸时 GPIO39 只有很短的上升沿脉冲（空闲低、8mA 上拉），菜单帧循环约
    30 ms/帧会完全漏掉边沿；`kshim_nvt_poll()` 改为每帧无条件读取事件缓冲，不再依赖
    IRQ 电平。Atlas 行此前忽略指针 `CLICKED`，触摸只能改焦点，需按电源键确认；现在
    Atlas 行允许指针点击直接调用 `KshimConfirmIndex()`。
  - 实机验证：CSOT+FPC 设备触摸点击菜单 **UEFI** 行约 20 秒进入 UEFI/Linux；最终
    模块 zip 含默认 5 秒超时与双固件，Android 重启约 34 秒正常启动。BOE 触摸固件
    选择未在 BOE 实机验证。
