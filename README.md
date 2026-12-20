# arch4elish — Xiaomi Pad 5 Pro (elish/CSOT) 双系统 Arch Linux ARM

基于 kupferbootstrap 构建镜像，刷入设备 `linux` 分区（A/B 双系统，A=Android，B=Linux）。
桌面使用 **Denial**（官方 aarch64 二进制仓库），登录管理器 **GDM**（stock mutter/gnome-shell/gdm 51.2，非 mobile 包）。

## 致谢与上游依赖（我们用了谁的什么）

| 项目 | 用途 | 来源 |
|---|---|---|
| [kupferbootstrap](https://gitlab.com/kupfer/kupferbootstrap) | 镜像/包构建框架（本仓 `kupferbootstrap/` 为带 download_file 重试加固的 fork） | kupfer 项目 |
| [postmarketOS sm8250 内核 fork](https://gitlab.postmarketos.org/soc/qualcomm-sm8250/linux) | 内核 7.2.0 基线（本仓 pkgrel=6 的 0013/0014 补丁叠加其上） | postmarketOS SOC |
| Magma-71453 参考仓库 | `pmos-sm8250-fork.config` 内核配置起点 | 社区 |
| [Denial](https://denialwm.github.io)（denialwm/phonewave） | 手机桌面 shell（官方 aarch64 二进制仓库）；震动服务 hapticd 亦出自该组织 | Denial 团队 |
| [qsee-supplicant](https://github.com/wrobelda/qsee-supplicant) | QSEE TEE TA 加载器/listener（wrobelda 的 Goodix 指纹栈组件，本机 FPC 变体复用） | wrobelda |
| [linux-qcom-qseecom-tee](https://github.com/erecz/lin-qcom-qseecom-tee)（0011 补丁参考） | QSEECOM TEE 内核驱动补丁 | 社区（wrobelda/erecz 系） |
| AW8695 haptics 内核驱动 | 主线 `drivers/input/misc/aw8695-haptics.c`，0013 DT 节点直接用其 `awinic,aw8697` compatible | 主线内核 |
| ALARM (Arch Linux ARM) | 用户态包（GNOME/GDM 等） | alarm 项目 |

设备私有文件（Qualcomm 固件、TA 镜像）从本机 Android 槽提取，**不入库**，见下方[获取设备私有文件](#获取设备私有文件)。

## 获取设备私有文件（字体 / Qualcomm 固件 / TA）

以下文件**不随本仓库分发**，需从你自己的设备（Android 槽或原厂包）提取：

| 内容 | 本仓路径（gitignore 掉） | 设备端来源 |
|---|---|---|
| JetBrains Maple Mono 字体（~95M） | `rootfs/usr/share/fonts/jetbrains-maple-mono/` | 任意发行渠道下载后放入 |
| Qualcomm 固件 blob（DSP `.so`、acdb 校准、modem 等） | `rootfs/usr/share/qcom/sm8250/` | Android 槽 `/vendor/firmware_mnt/`、`/vendor/etc/`，用 adb pull 提取后按上述目录结构放置 |
| fpcenu TA（FPC 指纹） | `/usr/lib/firmware/fpcenu.{mdt,b00..b07}` | Android 槽 `/vendor/firmware_mnt/`（本机提取备份示例见 `elish-fp-work/ta-backup-fpc-elish/`） |

qsee-supplicant / libfprint-goodixqsee 等包由 `pkgbuilds/` 中的 PKGBUILD 自动拉取源码编译，无需手动准备。

## 目录结构

```
pkgbuilds/            本地 PKGBUILD（kupferbootstrap 用）
  linux/sm8250/       内核: postmarketOS sm8250 fork 7.2.0（含 SMB5 充电 + bq2597x 电荷泵）
                      关键: pmos-sm8250-fork.config (来自 Magma-71453 参考仓库)
  main/libdisplay-info/  0.2.0 (mutter 51 需要 .so.2，ALARM 已升到 0.3.0 时代)
rootfs/               设备根文件系统覆盖（真相源，改动同时更新这里和设备）
  etc/gdm/custom.conf               AutomaticLoginEnable=False（勿开自动登录！）
  etc/systemd/system/display-manager.service -> gdm.service
  usr/share/wayland-sessions/denial.desktop
setup-greeter.sh.legacy-greetd   旧 greetd+sway+gtkgreet 方案（已废弃，留档）
kupferbootstrap/      kupferbootstrap 源（download_file 有重试加固）
BOOT-SPLASH.md        开机画面（Plymouth elish-splash）：默认构建带，`image build nosplash` 不带
```

## 镜像构建（主机）

```sh
echo '<sudo-pass>' | sudo -S -v
sudo -E env "PATH=$PATH" kupferbootstrap image build
# 产物: ~/.cache/kupfer/images/sm8250-xiaomi-elish-csot-denial-*.img
```

flavour 配置（kupferbootstrap.toml）: `flavour = "denial"`。
本地新增 `pkgbuilds/gnome_mobile/flavour-denial/`：depends 为 stock
gnome-shell/mutter/gdm + denial + gnome-control-center + gnome-keyring
（**不含 mobile 包**——mobile 与 ALARM gjs/g-i 2.0 ABI 冲突）。

## 刷机（双系统，不破坏 Android）

> 内核增量更新捷径（2026-12-12 实测）: 把 `linux-sm8250-*-aarch64.pkg.tar.xz` 推到设备
> `pacman -U`，hook 会自动 mkinitcpio + **重打 aboot.img 并刷写 boot_b**，
> 不用走完整 image build + fastboot 流程。

分区表已就绪: sda34 userdata (160G) / sda35 esp / sda36 linux (82G)。

1. `fastboot erase dtbo_b`（必需，Android 的 dtbo 与主线内核冲突；只擦 B 槽）
2. `fastboot flash boot_b aboot.img && fastboot set_active b`
3. recovery 中写 rootfs（**不要直接 dd raw 镜像**——e2fsprogs 1.47 的 orphan_file
   特性设备端旧工具不识别）：
   - 设备端 `mke2fs -t ext4 -L kupfer_root /dev/block/by-name/linux`
   - rootfs 内容打 tar 推送解包（见 build 流程）
   - esp 分区: `mke2fs -t ext2 -L kupfer_boot`，放入 aboot.img / initramfs / Image.gz / dtbs
4. initramfs 通过 `LABEL=kupfer_root` 自动定位 rootfs。

## 登录器（GDM，2026-12-12 起为正式方案）

**GDM 51.2 (stock)** + stock `mutter` / `gnome-shell`（ALARM extra，gjs 1.90 / g-i 2.0 ABI 匹配）。
greeter 会话 gnome-shell；登录后启动 `denial-session`（denial.desktop）。
`/etc/gdm/custom.conf` 必须保持 `AutomaticLoginEnable=False`（自动登录会跳过登录页直接进桌面）。

踩坑记录（旧 greetd 方案，已废弃留档）：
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
- **WiFi/蓝牙无 MAC（2026-12-12 修复）**: QCA6390 WiFi 报 00:00 MAC、BT 报
  00:00:00:00:5A:AD（内核 quirk INVALID_BDADDR，mgmt 不发布 index）。
  rootfs 固化三件套（源自 elish-reference）:
  `usr/local/bin/elish-mac-address`（serial 派生地址，bt/wlan 分域）
  `usr/local/bin/elish-wlan-mac` + `etc/systemd/system/wlp-mac.service`（Before=NetworkManager）
  `usr/local/bin/elish-bt-mac` + `etc/systemd/system/elish-bt-mac.service`（After=bluetooth，mgmt public-addr + 重试）
  坑: wlp-mac.service 只装 service 不装 elish-wlan-mac 会 203/EXEC 失败。
- **pacman 源**: ustc 对设备 WiFi 出口超时，已换清华 tuna（rootfs/etc/pacman.conf）。
  ALARM 的 Server 直接写在 pacman.conf 的 [extra]/[alarm] 段（不走 mirrorlist）。
- **sudo faillock 坑**: ssh 里一条命令串多个 `echo pw | sudo -S` 时第一个 sudo
  吞掉 stdin，后续报 "no password was provided" 且计入 faillock；多次后锁死。
  解法：`faillock --user user --reset`，且每条 ssh 只跑一个 sudo。
- **libdisplay-info 版本地狱**: gnome-shell/mutter 51.x 需要 .so.3（ALARM 0.3.0+）。
  kupfer 本地 main 仓库若存有旧 0.2.0（.so.2）会**遮蔽** ALARM extra 的版本 →
  greeter 崩溃循环 `libdisplay-info.so.3: cannot open shared object file` → GDM 黑屏。
  已从本地仓库移除（repo-remove + 删 pkg），并禁用其 PKGBUILD（改名 .removed-old-0.2.0）。

## 充电（内核 7.2 fork 后生效）

- elish 双电池: `bq27z561-0` + `bq27z561-1`（**读两个求和**，只读一个功率减半）
- 主充电 IC: `pm8150b-charger`（SMB5），电荷泵 `bq2597x`（i2c 15-0065/0066）
- 内核 6.9 无 SMB5 驱动 → 无充电。换 postmarketOS soc/qualcomm-sm8250 fork
  `sm8250-7.2.0_git20261010`（`CONFIG_CHARGER_QCOM_SMB5=y` + `CONFIG_CHARGER_BQ25970=m`
  + elish dts 有完整充电节点）。
- 快充守护已入位: `rootfs/usr/local/bin/elish-fastcharge` + `elish-fastcharge.service`（2026-12-12）。
  条件: USB online + PD 9V（vbus≥8V）+ 电芯 3.4-4.35V + ≤42°C，寄存器 `0c c7` 开泵；
  5V 充电时自动关闭（正常现象），需 PD 9V 充电器才触发。

## 时钟（无 RTC，2026-12-12 自动恢复方案）

- 三件套（源码 rootfs 固化 + 设备已部署）:
  `elish-clock-restore.service`（开机 `elish-clock-restore` 从 /var/lib/elish-clock/last 恢复；
  `RemainAfterExit` + `ExecStop=elish-clock-save` 在关机时回存当前时间）
  `elish-clock-save.timer`（每 10min 周期保存，防断电/死机丢基准）
  `timesyncd.conf.d/10-ntp.conf`（NTP=ntp.aliyun.com，网络通后精调）
- 恢复脚本防呆: 只向前跳（NTP 已校准的时钟不回拨）、拒绝 1972 基准、拒绝超前一天的未来值。
- 实测: 重启 1972 → 自动恢复 → NTP 精调，全链路 OK。手动校时 `date -s` 依然可用作兜底。

## 终端栈（kitty + fish，2026-12-12 = 本机同款）

- kitty 0.51.1 / fish 4.9.3（**默认 shell**，`elish-firstboot.service` 首启 usermod）/ starship / zoxide / eza / bat
- 配置真相源 `rootfs/usr/share/elish/dotfiles/`，由 `tmpfiles.d/elish-dotfiles.conf` 逐文件 C 到
  `/home/user/.config/`（**目录级 C 会被 fish 包自建的 ~/.config/fish 挡住**——必须逐文件）
- 字体 JetBrains Maple Mono 5 字重固化在 `rootfs/usr/share/fonts/jetbrains-maple-mono/`（92MB）
- 默认终端/文件管理器: `mimeapps.list`（x-scheme-handler/terminal=kitty, inode/directory=thunar）
- 精简版: yazi/fastfetch/lolcat/sl 不装（fish 里 y/f/sl/滚 函数没搬，只搬 apt 函数）

## 字体（防"文字消失"）

`noto-fonts noto-fonts-cjk noto-fonts-emoji ttf-dejavu` 已装。参考仓库同款坑:
cairo 非法 UTF-8 会静默停止后续绘制；缺 emoji 字体全变方块。

## 传感器 + 自动旋转（2026-12-12 全链路打通）

链路: **SLPI DSP → hexagonrpcd(FastRPC) → libssc → iio-sensor-proxy → deniald 自动旋转**

- 硬件事实: elish 的加速度计(LSM6DSO)/光感(BU27030)/罗盘(AK0991x)/SAR 全挂 SLPI，无内核 iio 驱动。
  内核侧只需 `/dev/fastrpc-sdsp`（CONFIG_QCOM_FASTRPC=y 原生有）
- 用户态栈（交叉编译于主机，二进制已固化 rootfs）:
  - `hexagonrpcd` + `libhexagonrpc.so.0.5`（linux-msm/hexagonrpc @ da7a3742，aarch64-linux-gnu-gcc）
  - `libssc.so.2` + `ssccli`（DylanVanAssche/libssc v0.4.4 + Magma error-propagation 补丁）
  - `iio-sensor-proxy` 3.9（Magma claim-race 补丁，ssc-support=enabled）
  - `hexagonfs` 固件树 28MB → `/usr/share/qcom/sm8250/Xiaomi/elish`（lujianhua/xiaomi-elish-firmware @ 51e9ac8c）
  - `elish-qcom-rootfs`（/persist 校准 registry 覆盖）→ `/var/lib/qcom/sm8250/Xiaomi/elish`
- 服务链: `elish-qcom-rootfs.service` → `hexagonrpcd-sdsp.service`（fastrpc 用户, `-R /var/lib/qcom/...`）→ `iio-sensor-proxy.service`（Magma override: After/Wants + Restart=on-failure）
- udev: `60-fastrpc.rules`（/dev/fastrpc-* root:fastrpc 0660）、`81-libssc-xiaomi-elish.rules`（SSC mount matrix + ssc-accel 类型）
- polkit: `49-elish-sensor.rules` 允许 user claim sensor（SSH 非 seat 场景需要；真实桌面 seat 会话本就放行）
- **Denial 0.7.4 起原生支持 iio-sensor-proxy fallback**（denialwm/denial#391，上游提交 f1422a7）：
  `org.steinerd` 不可用时，deniald 直接消费 `net.hadess.SensorProxy` 的方向、光线和接近传感器；
  steinerd 后续出现时会自动接管。原先临时的 `denial-iio-bridge` 已从设备和 rootfs 删除，
  `flavour-denial` 通过 `denial>=0.7.4` 保证新镜像具备原生支持。
- 交叉编译要点: meson cross file + PKG_CONFIG_LIBDIR 指向手工拼装的 aarch64 sysroot（从 ALARM 镜像下载
  glib2/pcre2/libffi/util-linux/sysprof/libqmi/libmbim/protobuf-c/json-c 等包解压）；libssc 的
  glib-compile-resources 2.90 需 --target 显式输出（meson.build 已改 custom_target）
- 实测: ssccli 加速度计/光感/磁力计/罗盘四路出数；monitor-sensor orientation 随平板转动实时变化；
  deniald 日志 `claimed a system sensor sensor="orientation"` + `applied automatic orientation rotation=Rotate90`
- **验证要求（denialwm/denial#391 已完成）**: deniald 日志应显示
  `claimed a system sensor sensor="orientation" service="iio-sensor-proxy"`；
  设备 rootfs 不再部署 `/usr/libexec/denial-iio-bridge`、其 systemd service、
  multi-user.target wants 链接或 `/usr/share/dbus-1/system.d/org.steinerd.conf`。

## 设备网络（USB gadget NAT，主机侧）

```sh
sysctl -w net.ipv4.ip_forward=1
iptables -t nat -A POSTROUTING -s 172.16.42.0/24 -o <wan-if> -j MASQUERADE
iptables -I FORWARD 1 -i <usb-if> -j ACCEPT
iptables -I FORWARD 1 -o <usb-if> -m state --state RELATED,ESTABLISHED -j ACCEPT
# 设备侧 (ssh user@172.16.42.1): sudo ip route add default via 172.16.42.2 metric 50
# 注意: docker 会刷掉 FORWARD 规则，断网先查这里
# 注意: USB iface 名会变（enp0s20f0u3 / u9u3 都出现过），用 ip -br addr 确认
# 注意: 转发的 ICMP 不通是正常现象，测网络用 curl (TCP) 不要用 ping
```

## 双系统切换

```sh
qbootctl set_active a   # → Android（Linux 内）
qbootctl set_active b   # → Linux
```

## 扬声器音量

Linux 侧通过 LADSPA 压缩/限幅插件（`elish-speaker-compressor`，经 WirePlumber 只挂在真实硬件 Speaker sink 上）处理高音量响段。默认硬件数字音量由 `rootfs/usr/lib/elish-speaker` 的 `PLAYBACK_DIGITAL_VOLUME = 800` 决定（数字约 `-2.25 dB` + 模拟 `20` 的约 `+20.5 dB`；`815` 已属高风险）。
软件音量百分比已改为分段映射（0–25% 为 `0.5*p^1.5`、25–100% 为 `p²`：10% ≈ `-36 dB`、25% ≈ `-24 dB`、50% ≈ `-12 dB`、100% = `0 dB`），覆盖 GNOME 滑块、`wpctl`、`pactl`。
日常用桌面滑块、`wpctl` 或 `pactl` 在 0–100% 调节即可；参数、映射、本地重打包说明及风险提示见 [docs/speaker-volume-control.md](docs/speaker-volume-control.md) 与 [docs/speaker-compression-investigation.md](docs/speaker-compression-investigation.md)（后果自负）。

## 参考仓库

[Magma-71453/xiaomi-mipad5pro-archlinuxarm](https://github.com/Magma-71453/xiaomi-mipad5pro-archlinuxarm)
（本地克隆: `~/elish-reference`，AGENTS.md 是高质量操作手册，bug.md 记录了全部设备坑）
