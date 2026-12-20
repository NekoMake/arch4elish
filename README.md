<p align="center">
  <a href="https://github.com/NekoMake">
    <img src="assets/readme/banner.svg" width="100%" alt="arch4elish：Xiaomi Pad 5 Pro 12.4（elish）双系统 Arch Linux ARM，兼容 CSOT / BOE 屏幕与 FPC / Goodix 指纹，由 NekoMake 维护">
  </a>
</p>

# arch4elish

让 **Xiaomi Pad 5 Pro 12.4（elish）** 在不改动 Android 的前提下跑起完整的 **Arch Linux ARM** 桌面。
基于 [kupferbootstrap](https://gitlab.com/kupfer/kupferbootstrap) 构建镜像，刷入设备的 `linux` 分区，与 Android 组成 A/B 双系统：**A 槽 Android，B 槽 Arch Linux + Denial 桌面**。

## 兼容设备

| 项目 | 支持 |
|---|---|
| 机型 | Xiaomi Pad 5 Pro 12.4（`elish`，Snapdragon 870 / sm8250） |
| 屏幕 | **CSOT** 与 **BOE** 两种面板 |
| 指纹 | **FPC**（Truly 模组，已实机验证）与 **Goodix**（同一 libfprint 构建，待对应实机验收） |
| 内核 | postmarketOS sm8250 fork，Linux 7.2 |

<img src="assets/readme/hardware-status.svg" width="100%" alt="硬件支持状态图：显示与交互、音频、连接、电源与充电、生物识别与相机、启动与桌面六组，分别标出可用、部分可用和不可用的项目">

大部分硬件已实机可用。以下是目前**不可用或不完整**的部分，详情见 [TODO.md](TODO.md)：

- **睡眠 / 挂起**：插 USB 时 dwc3 触发 SMMU fault 导致假醒黑屏，因此电源键设置为只熄屏；应急可用 `systemctl restart gdm` 拉回面板。
- **内置麦克风**：采集为满幅噪声，待排查 UCM 采集路由。
- **相机**：libcamera 可抓双摄 RAW，但没有 3A（无自动曝光 / 增益），Snapshot 门户授权也不可用。
- **震动马达**：本机型未贴装物理马达，软件链路（PM8150B haptics）已验证但无振感是预期结果。
- **Goodix 指纹**变体与指纹登录 GDM 尚未在对应实机验收。

## 快速开始

<img src="assets/readme/dualboot-flow.svg" width="100%" alt="双系统安装流程：主机构建镜像 → fastboot 刷入 B 槽 → 开机经 GDM 登录进入 Denial → 用 qbootctl 在 Android 与 Arch Linux 之间切换；A 槽 Android 保持原厂">

### 准备

- 一台 Xiaomi Pad 5 Pro 12.4（CSOT 或 BOE），已解锁并分好 `linux` / `esp` 分区
- 一台 Linux 构建主机，装有 Docker、Python、adb 与 `kupferbootstrap`（本仓库 `kupferbootstrap/` 为构建所用的 fork）
- 设备私有文件：指纹 TA 与 hexagonfs 固件用 `tools/pull-android-files.sh` 从已连接的 Android 槽拉取；字体 JetBrains Maple Mono 另行下载（这些文件**不随仓库分发**）

完整从零构建教程（主机依赖、kupferbootstrap 配置、PKGBUILD 缓存同步、私有文件提取、镜像构建与 rootfs 注入、刷机）见 [docs/build-and-flash.md](docs/build-and-flash.md)；私有文件路径与提取方法见 [docs/build-and-flash.md › 获取设备私有文件](docs/build-and-flash.md#获取设备私有文件字体--qualcomm-固件--ta)。

### 1. 构建镜像

在 Linux 主机上用 `kupferbootstrap image build` 生成镜像。主机依赖、`kupferbootstrap.toml` 初始化、PKGBUILD 缓存同步、`rootfs/` 注入和开机动画开关，全部见 **[docs/build-and-flash.md › 镜像构建](docs/build-and-flash.md#镜像构建主机)**。

### 2. 刷入 B 槽

全程只动 B 槽，Android 不受影响。首次安装的 recovery 分区教程（缩小 `userdata`、创建 `esp`/`linux`）与直接 `fastboot flash` 写入 `boot.img` / `root.img` 的完整步骤见 **[docs/build-and-flash.md › 刷机](docs/build-and-flash.md#flash)**。

### 3. 开机登录

开机后由 GDM 进入登录界面，输入用户密码即可进入 Denial 桌面。首次开机默认 shell 为 fish，终端为 kitty。

## 日常使用

### 切换 Android / Linux

```sh
qbootctl set_active a   # 下次启动进入 Android
qbootctl set_active b   # 下次启动进入 Arch Linux
```

### 音量

直接用桌面滑块在 0–100% 调节即可。百分比曲线、硬件增益与压缩器参数见 [docs/hardware.md › 扬声器音量](docs/hardware.md#扬声器音量)。

### 通过 USB 连接

主机开启 NAT 后可直接 `ssh user@172.16.42.1`。主机侧命令与常见坑见 [docs/build-and-flash.md › 设备网络](docs/build-and-flash.md#设备网络usb-gadget-nat主机侧)。

### 更新内核

在设备上 `pacman -U` 新构建的内核包即可，pacman hook 会自动重建 initramfs 并重刷 `boot_b`，无需走完整刷机流程。

## 文档

| 文档 | 内容 |
|---|---|
| [docs/build-and-flash.md](docs/build-and-flash.md) | 从零构建教程、目录结构、设备私有文件、镜像构建与 rootfs 注入、刷机、双系统切换、USB 网络、上游依赖 |
| [docs/desktop.md](docs/desktop.md) | GDM / Denial 登录器、kitty + fish 终端栈、字体、传感器与自动旋转 |
| [docs/hardware.md](docs/hardware.md) | 充电、时钟、扬声器、指纹、震动、开机画面 |
| [docs/troubleshooting.md](docs/troubleshooting.md) | 显示合成、WiFi MAC、pacman 源、sudo faillock 等踩坑记录 |
| [BOOT-SPLASH.md](BOOT-SPLASH.md) | Plymouth 开机画面的构建参数与实现 |
| [TODO.md](TODO.md) | 待办与进行中的工作 |

## 致谢

> 本项目由 Kimi K3、DeepSeek V4.1F、GLM 5.3 Flash / 5.4、GPT 6.1 Sol 和作者本人（黑奴）共同完成。

<img src="assets/readme/credits.svg" width="100%" alt="致谢：kupferbootstrap、postmarketOS sm8250 内核、Denial、Arch Linux ARM、qsee-supplicant、Magma-71453 参考仓库、Simple Icons；并欢迎通过 Issue、PR 和实机测试反馈参与">

本项目站在以下工作的基础上：[kupferbootstrap](https://gitlab.com/kupfer/kupferbootstrap) 构建框架、[postmarketOS sm8250 内核](https://gitlab.postmarketos.org/soc/qualcomm-sm8250/linux)、[Denial](https://denialwm.github.io) 桌面、Arch Linux ARM 用户态包、[qsee-supplicant](https://github.com/wrobelda/qsee-supplicant)，以及 [Magma-71453/xiaomi-mipad5pro-archlinuxarm](https://github.com/Magma-71453/xiaomi-mipad5pro-archlinuxarm) 的设备经验。完整列表见 [docs/build-and-flash.md › 致谢与上游依赖](docs/build-and-flash.md#致谢与上游依赖)。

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
