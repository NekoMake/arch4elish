<p align="center">
  <a href="https://github.com/NekoMake">
    <img src="assets/readme/banner.svg" width="100%" alt="arch4elish：Xiaomi Pad 5 Pro（elish）双系统 Arch Linux ARM，兼容 CSOT / BOE 屏幕与 FPC / Goodix 指纹，由 NekoMake 维护">
  </a>
</p>

# arch4elish

让 **Xiaomi Pad 5 Pro（elish）** 在不改动 Android 系统的前提下跑起完整的 **Arch Linux ARM** 桌面。
基于 [kupferbootstrap](https://gitlab.com/kupfer/kupferbootstrap) 构建镜像，使用 kShim + UEFI 合体启动：Android 当前槽的 boot 分区由 Magisk / KernelSU 模块现场修补为「Android + kShim 选择器 + UEFI」，Linux 内核、DTB、GRUB 与 initramfs 放在 FAT32 `esp` 分区，根文件系统放在 `linux` 分区。开机默认进入 Android，也可在开机菜单或系统内切换进入 Arch Linux + Denial 桌面，无需每次 fastboot 刷写多个分区。

## 兼容设备

| 项目 | 支持 |
|---|---|
| 机型 | Xiaomi Pad 5 Pro（`elish`，Snapdragon 870 / sm8250） |
| 屏幕 | **CSOT** 与 **BOE** 两种面板 |
| 指纹 | **FPC**（Truly 模组，已实机验证）与 **Goodix**（同一 libfprint 构建，待对应实机验收） |
| 内核 | postmarketOS sm8250 fork，Linux 7.3.8 |

<img src="assets/readme/hardware-status.svg" width="100%" alt="硬件支持状态图：显示与交互、音频、连接、电源与充电、生物识别与相机、启动与桌面六组，分别标出可用、部分可用和不可用的项目">

大部分硬件已实机可用。以下是目前**不可用或不完整**的部分，详情见 [TODO.md](TODO.md)：

- **睡眠 / 挂起**：插 USB 时 dwc3 触发 SMMU fault 导致假醒黑屏，因此电源键设置为只熄屏；应急可用 `systemctl restart gdm` 拉回面板。
- **内置麦克风**：采集为满幅噪声，待排查 UCM 采集路由。
- **相机**：libcamera 可抓双摄 RAW，但没有 3A（无自动曝光 / 增益），Snapshot 门户授权也不可用。
- **震动马达**：本机型未贴装物理马达，软件链路（PM8150B haptics）已验证但无振感是预期结果。
- **Goodix 指纹**变体与指纹登录 GDM 尚未在对应实机验收。

## 快速开始

<img src="assets/readme/dualboot-flow.svg" width="100%" alt="UEFI 双系统流程：主机构建 root.img / esp.img / uefi.img 与模块 zip → fastboot 刷入 esp 与 linux → Android 安装模块修补当前槽 boot → 开机菜单或系统内请求页在 Android 与 Arch Linux 间切换">

### 准备

- 一台 Xiaomi Pad 5 Pro（CSOT 或 BOE），已解锁 bootloader 并分好 `linux` / `esp` 分区；Android 侧已 root（Magisk 或 KernelSU）
- 一台 Linux 构建主机，装有 Docker、Python、adb 与 `kupferbootstrap`（本仓库 `kupferbootstrap/` 为构建所用的 fork）
- 设备私有文件：指纹 TA 与 hexagonfs 固件用 `tools/pull-android-files.sh` 从已连接的 Android 槽拉取；字体 JetBrains Maple Mono 另行下载（这些文件**不随仓库分发**）
- 合体启动模块源码位于本仓库内的 `kShimC4elish/`（已加入 `.gitignore`，clone 本仓库后在其中再 clone 一份 `NekoMake/kShimC4elish`，fork 自 `lgs3137/kShimC4elish`），也兼容相邻 `../kShimC4elish`，或用 `ELISH_MODULE_DIR` / `--module-dir` 指定已构建的模块 zip

完整从零构建教程（主机依赖、kupferbootstrap 配置、PKGBUILD 缓存同步、私有文件提取、UEFI 镜像构建与刷机）见 [docs/build-and-flash.md](docs/build-and-flash.md)；私有文件路径与提取方法见 [docs/build-and-flash.md › 获取设备私有文件](docs/build-and-flash.md#获取设备私有文件字体--qualcomm-固件--ta)。

### 1. 构建镜像

在 Linux 主机上用 `kupferbootstrap image build` 生成 `root.img`、FAT32 `esp.img`、`uefi.img`、Magisk / KernelSU 模块 zip 和 `SHA256SUMS`，并自动应用仓库 `rootfs/` 覆盖。UEFI 固件与 GRUB 素材按固定 commit + SHA256 自动下载并缓存。主机依赖、`kupferbootstrap.toml` 初始化、PKGBUILD 缓存同步和开机动画开关，全部见 **[docs/build-and-flash.md › 镜像构建](docs/build-and-flash.md#镜像构建主机)**。

### 2. 刷入 ESP 与安装模块

- **首次安装**：`fastboot flash esp ...-esp.img`、`fastboot flash linux ...-root.img`，不再需要刷 `boot_b` 或擦 `dtbo_b`。
- **从旧 A/B 方案原地迁移**：保留 `linux` 分区和 `/home/user` 数据，只刷新的 `esp.img`；`boot_a`/`boot_b` 不需要 fastboot 操作。
- **安装 Android 侧模块**：在 Android 的 Magisk / KernelSU 中安装 `elish-uefi-boot-magisk-*.zip` 或 `elish-uefi-boot-ksu-*.zip`。模块会备份当前槽原厂 boot，并用 kShim + UEFI 重打包当前活动槽 boot；默认启动 Android，菜单 5 秒可用触摸点击或音量键临时选择、电源键确认。模块同时携带 CSOT / BOE 两份 NT36523 触摸固件，运行时按面板选择。关机插电的充电启动会跳过菜单直接进入 Android 自带充电页面；`reboot recovery` 也会跳过菜单直接进入设备上的 recovery（本机为 TWRP），并且不会消费已保存的启动请求页。

完整步骤见 **[docs/build-and-flash.md › 刷机](docs/build-and-flash.md#flash)**。Linux 单系统不需要合体 BOOT 与 Android 模块，直接刷 `uefi.img` + `esp.img` + `root.img`（详见同一文档，尚未实机验证）。

### 3. 开机登录

默认进入 Android；在模块操作按钮 / KernelSU WebUI / Linux 侧 `elish-next-boot` 设置有效请求页（`uefi` 或 `android`）后，下次开机会跳过菜单直接进入对应系统；请求 `auto` 时回到 5 秒菜单，可用触摸点击或音量键选择 UEFI 进入 Arch Linux。首次进入 Linux 会先运行 `denial-oobe` 首次启动向导创建普通用户，完成后卸载 OOBE 组件并交给 GDM 登录界面，输入刚创建的用户密码即可进入 Denial 桌面。新用户默认 shell 为 fish，终端为 kitty；OOBE 完成后 GDM 会话列表只保留 Denial（及 GNOME）。

## 日常使用

### 切换 Android / Linux

Android 侧：Magisk 模块操作按钮会切换下次启动目标；KernelSU 使用模块自带原生 WebUI（`webroot/index.html`）查看状态并选择 Android / UEFI / auto。

Linux 侧：

```sh
sudo elish-next-boot status                  # 查看当前槽与请求页
sudo elish-next-boot request android         # 下次启动 Android
sudo elish-next-boot request uefi            # 下次启动 UEFI / Linux
sudo elish-next-boot request auto            # 取消覆盖，回退菜单默认项
sudo elish-next-boot request uefi --reboot   # 写入后重启
```

请求页写在合体 boot 的 kShim manifest 内（2 × 4 KiB，带 generation 与 CRC32），只写 4 KiB，不重写整个 boot 分区。优先级为：有效请求页 > 开机菜单触摸/音量键临时选择 > SDAM 上次选择 > manifest 默认项（首次安装默认 Android）。有效请求页（`android` 或 `uefi`）会直接跳过菜单启动对应目标；`auto` 或无效请求页才显示菜单。充电启动（`androidboot.mode=charger` 或 PMIC 充电启动原因）优先于请求页：跳过菜单直接启动 Android 基镜像，以使用 Android 自带充电页面。检测到 recovery 启动时，Recovery 优先于请求页、SDAM 保存路线和菜单：kShim 直接交还原厂内核入口，由 boot ramdisk 依 misc BCB 进入 recovery（本机为 TWRP）。elish 的 ABL 不提供 recovery bootmode 标记，判据是存在 `androidboot.slot_suffix=` 但没有 `androidboot.force_normal_boot=1`（ABL 只在正常启动时置 1），另兼容 `bootmonitor.bootmode=recovery`、`androidboot.mode=recovery`、`androidboot.force_normal_boot=0`。

### Denial Panel 扩展

`elish-panel-extensions` 为 `denial-panel` 提供四个 QuickJS 扩展，入口在
`/usr/share/denial-panel/extensions/`：充电控制（`org.elish.charge-control`）、屏幕色彩
（`org.elish.display-color`）、扬声器音质（`org.elish.speaker-tuning`）和双系统启动
（`org.elish.next-boot`）。扩展以当前用户权限运行；写启动请求页通过新增的系统 D-Bus
服务 `org.elish.BootControl1`（polkit 动作 `org.elish.boot-control.set-request`）完成，
只写 4 KiB 请求页，不切换 A/B 槽、不刷写分区。扬声器扩展提供 10 段均衡曲线
（`-12..+6 dB`，随最大提升自动预衰减）与压缩器预设，写入用户级
`$XDG_CONFIG_HOME/wireplumber/wireplumber.conf.d/99-elish-speaker-profile.conf` 并重启用户
`wireplumber`；压缩器始终保持 `Makeup=0 dB`、`Ceiling=-2 dB`，不提高
`PLAYBACK_DIGITAL_VOLUME=800`。均衡器使用 `device-sm8250-common` 新增的 LADSPA 插件
`elish-speaker-eq`，与压缩器拆成两个 filter graph（PipeWire 按索引降序处理，数组写成
`[压缩器, EQ]`，保证限幅器在均衡之后）。`curve`、`text` 与动作后刷新需要
`denial-panel >= 0.1.0.r24.gb92a27d`。原 GTK 充电/显示色彩应用及桌面入口已删除，统一由
面板扩展提供。详见
[docs/desktop.md › Denial Panel 扩展](docs/desktop.md#denial-panel-扩展)。

### 音量

直接用桌面滑块在 0–100% 调节即可。百分比曲线由三个独立插件包实现（`pipewire-elish-pulse`、`wireplumber-elish-mixer`、`libpulse-elish-preload`），不再覆盖上游同名包；硬件增益与压缩器参数见 [docs/hardware.md › 扬声器音量](docs/hardware.md#扬声器音量)。

### 更新软件包

自有包发布在 GPG 签名的不可变 GitHub Release 仓库（`[elish]`，标签
`elish-repo-YYYY.MM.DD`）；上游 Arch Linux ARM / denial / kupfer 仓库继续滚动。
设备上执行：

```sh
elish-update --check     # 只解析最新不可变标签
sudo elish-update        # 更新 mirrorlist/keyring → 预检完整事务 → pacman -Su
```

`elish-update` 会把旧同名音频覆盖包（`pipewire-pulse` / `wireplumber` / `libpulse`
的高 `pkgrel` 版本）在同一个完整事务中降级回上游版本，再安装插件包；预检失败
不会升级任何包。

旧镜像（没有 `[elish]`、`elish-keyring`、`elish-update`）先用迁移脚本接入同一
签名仓库，之后同样执行 `sudo elish-update`：

```sh
curl -fsSLO https://github.com/NekoMake/arch4elish/releases/latest/download/elish-migrate.sh
bash elish-migrate.sh --dry-run
sudo bash elish-migrate.sh
```

迁移脚本会写入 keyring、备份并插入 `[elish]`、降级旧同名覆盖包、让组件包接管
未跟踪的 rootfs 文件，再执行完整事务；详见
[tools/repo/README.md](tools/repo/README.md)。迁移脚本已用本地测试源在实机验证；
从 GitHub Release 下载并执行 `elish-update` 的完整链路尚未实机验证。主机侧构建与
发布工具见 [tools/repo/README.md](tools/repo/README.md)。

### 通过 USB 连接

主机开启 NAT 后可直接 `ssh user@172.16.42.1`。主机侧命令与常见坑见 [docs/build-and-flash.md › 设备网络](docs/build-and-flash.md#设备网络usb-gadget-nat主机侧)。

### 更新内核

推荐直接运行 `sudo elish-update`（会先校验签名与预检完整事务）。也可以把新构建的内核包推到设备执行 `pacman -U`：pacman hook 会自动重建 initramfs 并更新 ESP（`/boot`）中的 `Image`、变体 DTB 和 `grub.cfg`，不再重打 `aboot.img` 或刷写 boot 分区。Android OTA 后需重新 root 并重装本模块才能恢复合体启动。

## 文档

| 文档 | 内容 |
|---|---|
| [docs/build-and-flash.md](docs/build-and-flash.md) | 从零构建教程、目录结构、设备私有文件、UEFI 镜像构建、刷机与模块安装、双系统切换、USB 网络、上游依赖 |
| [docs/desktop.md](docs/desktop.md) | GDM / Denial 登录器、kitty + fish 终端栈、字体、传感器与自动旋转 |
| [docs/hardware.md](docs/hardware.md) | 充电、时钟、扬声器、指纹、震动、开机画面 |
| [docs/troubleshooting.md](docs/troubleshooting.md) | 显示合成、WiFi MAC、pacman 源、sudo faillock 等踩坑记录 |
| [BOOT-SPLASH.md](BOOT-SPLASH.md) | Plymouth 开机画面的构建参数与实现 |
| [TODO.md](TODO.md) | 待办与进行中的工作 |

## 致谢

> 本项目由 Kimi K3、DeepSeek V4.1F、GLM 5.3 Flash / 5.4、GPT 6.1 Sol 和作者本人（黑奴）共同完成。

<img src="assets/readme/credits.svg" width="100%" alt="致谢：kupferbootstrap、postmarketOS sm8250 内核、Denial、Arch Linux ARM、qsee-supplicant、Magma-71453 参考仓库、kShimC4elish、xiaomi-elish-linux、xiaomi-elish-firmware、lgs3137、lujianhua、Simple Icons；并欢迎通过 Issue、PR 和实机测试反馈参与">

本项目站在以下工作的基础上：[kupferbootstrap](https://gitlab.com/kupfer/kupferbootstrap) 构建框架、[postmarketOS sm8250 内核](https://gitlab.postmarketos.org/soc/qualcomm-sm8250/linux)、[Denial](https://denialwm.github.io) 桌面、Arch Linux ARM 用户态包、[qsee-supplicant](https://github.com/wrobelda/qsee-supplicant)、[kShimC4elish](https://github.com/lgs3137/kShimC4elish)（本仓库使用 [NekoMake/kShimC4elish](https://github.com/NekoMake/kShimC4elish) fork）与 [xiaomi-elish-linux](https://github.com/lgs3137/xiaomi-elish-linux) 的 UEFI 启动方案、[lujianhua/xiaomi-elish-firmware](https://github.com/lujianhua/xiaomi-elish-firmware) 的触摸固件与 hexagonfs 参考，以及 [Magma-71453/xiaomi-mipad5pro-archlinuxarm](https://github.com/Magma-71453/xiaomi-mipad5pro-archlinuxarm) 的 7.3.8 内核与设备经验（本仓库在其基础上做设备补丁与打包）。完整列表见 [docs/build-and-flash.md › 致谢与上游依赖](docs/build-and-flash.md#致谢与上游依赖)。

## 欢迎参与

arch4elish 由 [NekoMake](https://github.com/NekoMake) 维护，是一个 hobby 项目，欢迎任何形式的支持：

- **实机测试**：手上有 BOE 屏或 Goodix 指纹版本的 Xiaomi Pad 5 Pro？刷上后开个 Issue 告诉我们结果，这是目前最需要的帮助。
- **修 Bug**：[TODO.md](TODO.md) 里列着挂起、麦克风、相机 3A 等待解决的问题，欢迎提 PR。
- **反馈体验**：日常使用中遇到的任何问题或建议，都可以开 [Issue](https://github.com/NekoMake/arch4elish/issues) 讨论。
- **Star ⭐**：如果这个项目对你有帮助，点个 Star 就是最大的鼓励。

## 另一个项目：Neo-MoFox

<a href="https://github.com/MoFox-Studio/Neo-MoFox">
  <img src="assets/readme/promo-neomofox.svg" width="100%" alt="同一作者的另一个项目 Neo-MoFox：下一代高度弹性的 AI 数字生命体引擎，不只是聊天机器人，而是真正属于你的 AI 伙伴">
</a>

如果你喜欢 arch4elish，也欢迎看看我主导的另一个开源项目 **[Neo-MoFox](https://github.com/MoFox-Studio/Neo-MoFox)** —— 一个高度弹性的 AI 数字生命体引擎。它不只是回答问题的聊天机器人：插件系统、可层层自定义的心智与记忆、跨平台流式交互，让你能搭出一个真正属于自己的 AI 伙伴。QQ、Discord 等社群适配器一套插件通吃。

---

<p align="center">
  <sub>arch4elish 由 <a href="https://github.com/NekoMake"><b>NekoMake</b></a> 维护</sub>
</p>
