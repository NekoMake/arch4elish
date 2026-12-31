# AGENTS.md — arch4elish 操作手册

## 1. 项目定位与架构

`arch4elish` 让 **Xiaomi Pad 5 Pro 12.4（`elish`，Snapdragon 870 / SM8250）**
在不动 Android 的前提下运行 **Arch Linux ARM aarch64 + Denial 桌面**。
设备使用 **kShim + UEFI 双系统**：Android 当前活动槽 boot 由 Magisk / KernelSU 模块修补为「原厂 Android + kShim 选择器 + UEFI BootShim/FD」合体镜像；Linux 内核、DTB、GRUB 与 initramfs 放在 FAT32 `esp` 分区，根文件系统放在 `linux` 分区。不再使用旧的 B 槽 `aboot.img`/`dtbo_b` 方案。

- 构建框架：仓库自带 `kupferbootstrap/` fork（上游为
  `gitlab.com/kupfer/kupferbootstrap`），配合 `pkgbuilds/` 中的本地 PKGBUILD。
- 内核：postmarketOS `sm8250` fork（`pkgbuilds/linux/sm8250/`，当前 PKGBUILD 基线
  **7.3.8**，补丁 `0001`–`0038`）。README/TODO 中 `7.2.0-*` 与旧补丁编号是历史
  实机记录，判断当前状态以 `git status`、PKGBUILD 和 `rootfs/` 为准。
- 桌面：**GDM（Wayland）+ Denial**，`flavour-denial` 使用 stock
  `gnome-shell` / `mutter` 51.x 与 Denial；登录后进入 `denial.desktop`。
- 设备变体：屏幕 **CSOT / BOE** × 指纹 **FPC / Goodix**，共四种设备包组合；
  选错面板会黑屏，选错指纹会不可用。
- 启动链组件：本仓库内 `kShimC4elish/`（被 `.gitignore` 忽略，手动 clone `NekoMake/kShimC4elish`，fork 自 `lgs3137/kShimC4elish`；也兼容相邻 `../kShimC4elish`）提供 kShim 运行时、boot 重打包工具和 Magisk / KernelSU 模块源码；UEFI 素材固定自 `lgs3137/xiaomi-elish-linux` commit `84a638e`（`boot-elish.img` 与 GRUB `BOOTAA64.EFI`）。
- 镜像产物：`kupferbootstrap image build` 生成 `root.img`、FAT32 `esp.img`、`uefi.img`、模块 zip 和 `SHA256SUMS`，并自动叠加仓库 `rootfs/`；不再默认产出 `full.img`/旧 `boot.img`，`image flash`/`image boot` 已移除。

启动链：

```text
Android 活动槽 boot（boot_a/boot_b；由 Magisk/KernelSU 模块现场修补并写回）
   │  原厂 Android kernel/ramdisk + kShim 选择器 + UEFI BootShim/FD（UEFI-only，不嵌 Linux 内核）
   │  默认 Android，菜单 5 秒；有效请求页（android/uefi）跳过菜单直接启动；否则 触摸/音量键临时选择 > SDAM 上次选择 > manifest 默认项；充电启动优先直接进 Android
   ├─ Android：直接跳转原厂内核/ramdisk（不切换 A/B 槽）
   └─ UEFI：kShim FreeExec → BootShim/FD → GRUB BOOTAA64.EFI（内嵌 grub.cfg）
   ▼
esp         FAT32，LABEL=ESP，挂载 /boot（esp.img，默认 320 MiB，FAT32 + 4K 逻辑扇区，下限 260 MiB）
   │        Image / elish-<variant>.dtb / initramfs-linux.img / EFI/BOOT/BOOTAA64.EFI / grub.cfg
   │        deviceinfo_flash_kernel_on_update 已删除；内核包 hook 只更新 ESP 内容
   ▼
mkinitcpio  firmwaresearchpath → udev → rootfsdetect → rootfsresize → fsck → switch_root
   │        按 LABEL=kupfer_root 找根分区；首启 e2fsck -fy + resize2fs 扩到整个 linux 分区
   ▼
linux       ext4，LABEL=kupfer_root（root.img，约 7.62 GiB 起）
   │        systemd → GDM（Wayland，AutomaticLoginEnable=False）→ Denial 会话
```

已实机验收的能力与未完成项见 [README.md](README.md) 与 [TODO.md](TODO.md)；
硬件/桌面细节见 `docs/hardware.md`、`docs/desktop.md`、`BOOT-SPLASH.md`。
**2026-12-26 实机验证（CSOT+FPC，内核 `7.3.8-NekoMake-ysarch-20261226`）**：模块修补/还原、默认 Android、UEFI→GRUB→Linux、双向请求页切换、设备端 `update-bootimg` 幂等更新、`iio-sensor-proxy` 关机 2 秒超时修复、kShim 菜单触摸（点击 UEFI 约 20 秒进入 UEFI/Linux）均已验证；BOE、Goodix、BOE 触摸固件选择与 Linux 单系统（`uefi.img` 刷 `boot_b`）未验证。
**2026-12-26 晚间实机验证（CSOT+FPC，内核 `7.3.8-NekoMake-ysarch-20261226`）**：有效请求页（`android`/`uefi`）直接跳过菜单启动对应目标，`auto` 回菜单；充电启动优先直接进入 Android 充电页面（冷插电路径待测）；`elish-next-boot` 默认路径非 root 直接提示 sudo。实测默认/`auto` 启动 `kshim,diag` 为 `gui=0`，`request uefi` 后约 30 秒 Linux SSH 可用，`sudo request android --reboot` 后约 31 秒 Android 启动且 `gui=-1`。
**历史记录不等于当前构建的验收**：涉及新镜像、新内核或新变体时必须重新实测。

## 2. 硬性约束

1. **只写 `esp`、`linux`，并通过 Android 模块写当前活动槽 boot。** 首次安装的
   recovery 分区会缩小并清空 `userdata`，必须先备份并由用户明确确认；分区完成后
   刷 Linux 绝不再碰 `userdata`、`super`、`modem`、`persist`、`efs`、`boot_a`、
   `boot_b`、`dtbo_a`、`dtbo_b` 等 Android 分区。**禁止** `fastboot flash userdata`、
   刷整盘 `full.img` 或 `kupferbootstrap image flash full userdata`；仓库根目录的
   `flash.sh` 是早期清空 `userdata` 的旧脚本，不得用于双系统方案。正常流程不要向
   `boot_a`/`boot_b` 手工 fastboot 刷镜像，也不擦 `dtbo_b`。
2. **不要切换 A/B 活动槽，不要写 `dtbo`/`vbmeta`。** 双系统通过合体 boot 内的
   2 × 4 KiB 请求页选择下次启动目标（Android 模块 / KernelSU WebUI / Linux
   `elish-next-boot`），不是 `qbootctl set_active`。`qbootctl.service` 只保留为
   当前槽成功标记。模块改写 boot 会导致 AVB hash 失配，必须保持 bootloader 解锁，
   不要刷 `vbmeta` 或重新锁 bootloader；Android OTA 后需重新 root 并重装模块。
   `qbootctl set_active a|b` 与 `fastboot set_active` 都需要单独授权。
3. **未经授权不得接触设备、安装/卸载模块、写请求页、切换活动槽或重启。** 不猜设备
   地址；需要设备时使用用户提供的连接方式（`DEV_HOST` 或已配置的 adb/USB 网络），
   并先说明要执行的命令。`fastboot flash esp/linux`、模块安装/卸载、
   `elish-next-boot request ...` 和重启都必须先获得授权。
4. **绝不为了维护已有设备而重刷整个 rootfs。** 仓库是真相源；获批后只同步受影响的
   文件/包（`pacman -U`、rootfs tar 覆盖、或 `rootfs/` 注入新镜像），核对内容、
   权限、属主和实际运行版本，再重启相关服务。完整刷 `root.img` 会清空 `/home/user`，
   只用于首次安装或用户明确要求。内核/initramfs 更新优先 `pacman -U
   linux-sm8250-*.pkg.tar.xz`，由 hook 自动重建 initramfs 并更新 ESP（`/boot`）中的
   `Image`、变体 DTB、`grub.cfg` 与 `BOOTAA64.EFI` 内嵌配置；不再重打 `aboot.img`
   或刷写 `boot_b`。
5. **`rootfs/` 是设备根文件系统的真相源，设备上的 `/etc` 是副本。**
   `kupferbootstrap image build` 现在会自动探测并叠加仓库 `rootfs/` 到 `root.img`
   （可用 `--rootfs-overlay` / `KUPFER_ARCH4ELISH_ROOT` 指定）；仍需把仓库源与设备
   实际部署路径同步。只对已有镜像做临时修补时才手动 loop 挂载注入（叠加式，不会
   删除旧文件；需要干净结果时重新 `image build`）。改配置时同时覆盖仓库源和实际
   部署路径；只改设备不算完成。
6. **`pkgbuilds/` 也不是 kupferbootstrap 直接读取的目录。** 构建实际读取
   `~/.cache/kupfer/pkgbuilds/`；每次修改 `pkgbuilds/` 后必须
   `rsync -a --exclude='.git' ./pkgbuilds/ ~/.cache/kupfer/pkgbuilds/`。
   删除或改名包时还要清理缓存旧目录和本地仓库旧包（例如旧的
   `main/libdisplay-info 0.2.0` 会遮蔽 ALARM 的 0.3.0，导致 GDM 黑屏）。
7. **不提交二进制、固件、镜像、下载缓存或凭据。** `.gitignore` 已排除
   `artifacts/`、`kbs-venv/`、`diagnostics/`、`*.img`、`*.pkg.tar.xz`、
   `rootfs/usr/share/fonts/`、`rootfs/usr/share/qcom/`、`fpcenu.*` 等。
   仓库中已有的预编译 aarch64 用户态二进制（`rootfs/usr/bin/hexagonrpcd`、
   `ssccli`、`monitor-sensor`、`rootfs/usr/lib/libhexagonrpc.so.0.5`、
   `libssc.so.2`、`rootfs/usr/libexec/iio-sensor-proxy` 等）以及
   `pkgbuilds/device/elish-boot-splash/elish-splash-theme.tar.gz` 是历史固化产物，
   不要随意替换；新增/升级二进制必须先与用户确认来源并记录在文档中。UEFI 素材
   `boot-elish.img`/`BOOTAA64.EFI` 与模块 zip（含 aarch64 `elish-boot-repack` 和
   `runtime.bin`）属于下载/构建产物，只缓存不入库；其固定来源、commit 与 SHA256
   记录在 `docs/build-and-flash.md` 与 `kShimC4elish/scripts/fetch_uefi.sh`。
8. **不在文档中写真实 IP、SSID、密码、代理或设备序列号。** 使用
   `<device-ip>`、`<wifi-ssid>`、`<redacted>`、`<device-password>` 等占位符；
   绝不在命令行上传 PSK（Wi-Fi 配置用交互式 `nmcli --ask`）。历史文档中的旧值
   不要复制到新文档。
9. **进度与缺陷记录以现有文件为准。** `TODO.md` 记录进度、实机验证与待办；
   `docs/troubleshooting.md` 记录踩坑；`docs/hardware.md`、`docs/desktop.md`
   记录硬件/桌面约定。不要新建第二份 issue/defect 文件。代码注释中的 `bug.md
   B-nnn` 来自上游参考仓库，本仓库没有 `bug.md`；不要把历史结论当成当前实测。
   新增记录必须写明日期、内核版本、设备变体和验证命令/结果，区分历史证据与本次
   复测。
10. **提交必须独立、可审查，并在获得授权后执行。** 每个提交说明改了什么、为什么、
    如何验证。任务禁止提交时只交付 diff。文档任务不得修改配置、`TODO.md` 之外的
    跟踪文件或设备。
11. **本地与发布流程一致。** 本仓库没有 GitHub Actions 工作流或统一 `tests/run.sh`；
    发布镜像靠本地构建和人工校验和，不能假设 CI 会替你把关。同一套脚本/配置/包列表
    在本地构建和发布文档中必须一致；发现分叉先修流程，不要绕过校验。
12. **发布自有包前先同步源，再发签名仓库。** 改 `rootfs/` 后先运行
    `python3 tools/rootfs/sync-package.py`（音频改动同时运行
    `python3 tools/audio/sync-package.py`）并确认 `--check`；改 `pkgbuilds/` 后先
    `rsync -a --exclude='.git' ./pkgbuilds/ ~/.cache/kupfer/pkgbuilds/`；新增、
    改名或退役包要同步更新 `tools/repo/packages.txt` 并清理缓存旧包。发包必须通过
    `tools/repo/release.sh`（先 `--dry-run`）或 `tools/repo/build-repo.py` 生成并
    发布新的不可变 `elish-repo-YYYY.MM.DD` GitHub Release（含签名数据库、包
    `.sig`、`elish-migrate.sh` 与 `SHA256SUMS`），不能只 `packages build` 或覆盖
    同名 Release；发布 GitHub Release 前必须获得用户明确授权。发布后确认
    `sha256sum -c SHA256SUMS`、GPG 签名与最新标签解析，设备端
    `/etc/pacman.d/elish-mirrorlist` 由 `elish-update` 自动切到新标签（必要时用
    `--tag` 固定/回滚），并在 `TODO.md` 记录版本与验证结果。
13. **打包镜像前先问用户是否顺手更新软件源。** 执行 `kupferbootstrap image build`
    前必须主动询问用户：“要不要顺手把源更新一下？”（即同步真相源、编译变更包并通过
    `tools/repo/release.sh` 发布新的 `[elish]` Release）。用户同意时先完成发包再构建
    镜像，使新镜像包含最新包；用户只要镜像时跳过发包。未获用户明确确认不得自动发布
    GitHub Release。

## 3. 目录、真相源与私有文件

| 路径 | 用途 |
|---|---|
| `pkgbuilds/` | 本地 PKGBUILD（内核、设备包、固件包、flavour、`pipewire-elish-pulse`/`wireplumber-elish-mixer`/`libpulse-elish-preload` 插件与 `elish-*` 组件包等） |
| `pkgbuilds/linux/sm8250/` | 内核 PKGBUILD、`pmos-sm8250-fork.config`、`extra_config`、补丁 `0001`–`0038`、mkinitcpio hooks/preset |
| `pkgbuilds/device/device-sm8250-xiaomi-elish/` | 四种设备变体包（`csot/boe` × `fpc/goodix`）、deviceinfo、udev 规则、cmdline |
| `pkgbuilds/device/device-sm8250-common/` | UCM、`elish-speaker` 校准服务、LADSPA 压缩器、公共 mkinitcpio 配置 |
| `pkgbuilds/device/elish-boot-splash/` | Plymouth `elish-splash` 主题与 hook |
| `pkgbuilds/boot/android-bootimg-updater/` | 内核包安装 hook：重建 initramfs 后运行 `update-bootimg`，只更新 ESP `/boot`（不再刷 boot_b） |
| `pkgbuilds/firmware/sm8250-xiaomi-elish/` | 固件包；`fpcenu.*` 不随仓库分发，需从本机 Android 槽提取 |
| `pkgbuilds/gnome_mobile/flavour-denial/` | Denial 桌面 flavour（GDM/stock gnome-shell/mutter、vulkan-freedreno、终端栈、libcamera） |
| `rootfs/` | 设备根文件系统覆盖真相源（脚本、systemd、UCM、polkit、udev、dotfiles、ICC/LUT 等） |
| `tools/pull-android-files.sh` | 从 Android 槽拉取私有文件（`fpcenu` TA、hexagonfs 树、可选固件探测） |
| `tools/fetch-uefi-assets.sh` | 下载并校验固定 commit 的 `boot-elish.img` 与 `BOOTAA64.EFI`（缓存不入库） |
| `tools/audio/` | 音频包同步与实机验证脚本（`sync-package.py`、`verify-playback.sh` 等） |
| `tools/rootfs/sync-package.py` | 从 `rootfs/` 同步并检查 `elish-*` 组件包的 `files/` 构建输入 |
| `tools/repo/` | 签名 `[elish]` 仓库工具：`packages.txt` 白名单、`build-packages.sh`、`build-repo.py`、`release.sh`、`elish-migrate.sh` 与说明 `README.md` |
| `tools/fingerprint/` | FPC QSEE 探针、客户端与 mock 测试 |
| `kupferbootstrap/` | 本仓库自带的 kupferbootstrap fork（`download_file` 重试加固；`src/kupferbootstrap/image/{image.py,uefi.py}` 负责 ESP/UEFI 镜像构建） |
| `kShimC4elish/` | 本仓库内被忽略的配套仓库（手动 clone）：kShim fork、请求页实现、`elish-boot-repack` 与 Magisk/KernelSU 模块源码（构建产物不入库）；兼容旧布局 `../kShimC4elish/` |
| `docs/` | 构建/刷机、桌面、硬件、排查、调研与发布稿 |
| `TODO.md` | 进度、实机验证记录与待办（唯一进度跟踪文件） |
| `BOOT-SPLASH.md` | Plymouth 开机画面的构建参数、体积约束与验证 |
| `diagnostics/`、`artifacts/` | 本地诊断与构建缓存，已忽略，不入库 |
| `kbs-venv/` | 本地 Python venv，已忽略 |

**真相源同步规则：**

- 设备根文件系统改动先落 `rootfs/`，再同步到设备或镜像；属主必须是 `root:root`。
  注入镜像用 `tar --owner=0 --group=0 --numeric-owner --xattrs --acls`，不要在
  普通用户下 `cp -a` 产生 uid 1000 文件。
- 音频相关文件存在两份：`rootfs/` 是规范源，
  `pkgbuilds/device/device-sm8250-common/` 保存打包副本和 `sha256sums`。
  改 UCM、`elish-speaker`、`elish-speaker.service` 或压缩器配置后运行
  `python3 tools/audio/sync-package.py`，提交前运行
  `python3 tools/audio/sync-package.py --check`，并 bump `pkgrel`。
- `pkgbuilds/` 改动后同步到 `~/.cache/kupfer/pkgbuilds/`；改了源码/补丁/install
  文件时顺手 bump `pkgrel`，必要时用 `packages build --force`。
- 私有文件不提交：`rootfs/usr/share/fonts/jetbrains-maple-mono/`（字体）、
  `rootfs/usr/share/qcom/sm8250/Xiaomi/elish/`（hexagonfs，含本机 persist 校准
  数据）、`pkgbuilds/firmware/sm8250-xiaomi-elish/fpcenu.*`（TA）。用
  `tools/pull-android-files.sh --dry-run` 先检查，再从 **Android 槽**拉取；
  拉取脚本不会 `git add/commit`。
- UEFI 素材与模块 zip 不提交：`~/.cache/kupfer/images/uefi-src/`、`kShimC4elish/out/`、
  `kShimC4elish/build/` 都是下载/构建缓存；只把来源、commit、SHA256 和构建脚本
  记录在文档与源码中。

## 4. 构建链

主机需 Docker、Python、`adb`/`fastboot`、`rsync`、`sudo`（loop 挂载与 `mkfs`）；
容器内还需要 `dosfstools` 与 `mtools`（`kupferbootstrap/Dockerfile` 已加入），用于生成
FAT32 ESP。本仓库默认 `[wrapper] type = "docker"`。

### 初始化与环境

```sh
python3 -m venv kbs-venv
kbs-venv/bin/pip install -e ./kupferbootstrap
mkdir -p ~/.local/bin
ln -sf "$PWD/kbs-venv/bin/kupferbootstrap" ~/.local/bin/kupferbootstrap

kupferbootstrap packages init
rsync -a --exclude='.git' ./pkgbuilds/ ~/.cache/kupfer/pkgbuilds/
```

配置文件 `~/.config/kupfer/kupferbootstrap.toml` 的关键约定：

- `device = "sm8250-xiaomi-elish-csot-fpc"`（或 `csot-goodix`、`boe-fpc`、
  `boe-goodix`）；`flavour = "denial"`。
- `profiles.default.pkgs_include = ["elish-boot-splash"]`；
  `profiles.nosplash` 继承 default 并排除 `elish-boot-splash`。
- 镜像里的默认用户名是 `user`，密码由本地配置决定，不要沿用示例或公开值。
- 构建/发布前确认私有文件就位（`fpcenu.mdt`、`socinfo/soc_id`、
  `sensors/registry`、`sns_reg.conf`；字体可选但推荐）。
- 需要在仓库内 `kShimC4elish/out/module/elish-uefi-boot-{magisk,ksu}-*.zip`
  （先 `git clone https://github.com/NekoMake/kShimC4elish.git kShimC4elish` 再
  `kShimC4elish/scripts/build_module.sh`），或用 `--module-dir` / `ELISH_MODULE_DIR` /
  `KSHIM_ROOT` 指定模块 zip 目录（也兼容相邻 `../kShimC4elish`）；Docker wrapper 会把
  仓库外解析到的模块目录只读挂载到 `/elish-module`；UEFI 素材会按固定 commit + SHA256
  自动下载到 `~/.cache/kupfer/images/uefi-src/`。

### 常用命令

```sh
# 单包构建（先 rsync 缓存）
kupferbootstrap packages build --arch aarch64 --force linux/sm8250
kupferbootstrap packages build --arch aarch64 --force device/device-sm8250-common
kupferbootstrap packages build --arch aarch64 --force device/device-sm8250-xiaomi-elish
kupferbootstrap packages build --arch aarch64 --force device/elish-boot-splash

# 完整镜像（sudo -E 保留 PATH）
# 先问用户是否顺手同步并发布新的 [elish] 软件源，确认后再执行
sudo -E env "PATH=$PATH" kupferbootstrap image build
sudo -E env "PATH=$PATH" kupferbootstrap image build nosplash
sudo -E env "PATH=$PATH" kupferbootstrap image build --esp-size-mb 320
```

产物在 `~/.cache/kupfer/images/`：
- `sm8250-xiaomi-elish-<variant>-denial-root.img`：ext4，`LABEL=kupfer_root`，约 7.62 GiB，首启由 `rootfsresize` hook 扩容；自动叠加仓库 `rootfs/`。
- `sm8250-xiaomi-elish-<variant>-denial-esp.img`：FAT32（4096 B 逻辑扇区，label `ESP`，默认 320 MiB，`--esp-size-mb` 限制 260–476），含 `EFI/BOOT/BOOTAA64.EFI`（内嵌 `grub.cfg`）、`EFI/BOOT/grub.cfg`、`Image`、`elish-<variant>.dtb`、`initramfs-linux.img`。
- `sm8250-xiaomi-elish-<variant>-denial-uefi.img`：固定版本 `boot-elish.img`（UEFI BootShim/FD，约 1.1 MB），Linux 单系统/独立 UEFI 使用；双系统模块流程不需要单独刷。
- `elish-uefi-boot-{magisk,ksu}-v*.zip`：从 `kShimC4elish` 复制的模块包，在 Android 安装后修补当前活动槽 boot。
- `SHA256SUMS`：全部产物的校验和。
- 不再产出 `full.img` 与旧 `boot.img`，`image flash`/`image boot` 已移除。

### `rootfs/` 覆盖（自动注入，临时修补才手动）

`image build` 会自动探测仓库 `rootfs/` 并叠加进 `root.img`（当前目录、`/arch4elish` 或
`--rootfs-overlay`）。只有对已有镜像做临时修补时才需要手动 loop 挂载：

```sh
IMG_DIR="$HOME/.cache/kupfer/images"
ROOT_IMG="$IMG_DIR/sm8250-xiaomi-elish-csot-fpc-denial-root.img"

sudo mkdir -p /mnt/elish-root
sudo mount -o loop "$ROOT_IMG" /mnt/elish-root
sudo tar --owner=0 --group=0 --numeric-owner --xattrs --acls \
    -C rootfs -cf - . | sudo tar --same-owner --xattrs --acls -xpf - -C /mnt/elish-root
sudo umount /mnt/elish-root
```

覆盖是叠加式，不会删除镜像里已有旧文件；需要干净结果时重新 `image build`。
也可以把 `rootfs/` 打成 tar 在设备 Linux 上以 root 解包（保留属主/xattr/acl），
但正式构建以主机自动注入为准。

### 刷机（仅在授权后执行）

```sh
# 双系统：只写 esp / linux，不写 boot_a/boot_b，不擦 dtbo_b
fastboot flash esp <...-esp.img>
fastboot flash linux <...-root.img>
fastboot reboot
# 回到 Android 后，在 Magisk/KernelSU 中安装模块 zip（模块自动备份并修补活动槽 boot）
```

旧 A/B 设备原地迁移：保留 `linux` 分区与 `/home/user`，先更新旧 rootfs 的 `/etc/fstab`
（`LABEL=ESP /boot vfat`）、`elish-next-boot`、`update-bootimg`、去掉
`deviceinfo_flash_kernel_on_update` 的 `deviceinfo`，再刷新 `esp.img` 并安装模块；详见
[docs/build-and-flash.md](docs/build-and-flash.md) 的「旧 A/B 方案原地迁移」。
Linux 单系统（未实机验证）按上游方式刷 `uefi.img` 到 `boot_b` 并 `fastboot set_active b`。
Release 资源通常为 `root.img.zst.part-*`、`esp.img`、`uefi.img`、模块 zip、`SHA256SUMS`；
先校验再刷。

## 5. 桌面、音频与硬件约定

| 区域 | 约定与真相源 |
|---|---|
| GDM | `rootfs/etc/gdm/custom.conf` 必须保持 `AutomaticLoginEnable=False`（自动登录会跳过登录页）；`display-manager.service -> gdm.service`；`denial.desktop` 在 `/usr/share/wayland-sessions/` |
| Denial | `rootfs/etc/denial/outputs.conf` 固定 `transform=DSI-1,270`（90 方向相反）；`flavour-denial` 必须依赖 `vulkan-freedreno`，缺它时 Stagecraft 回退 GLES 会丢文字/图标；首启默认设置由 `elish-firstboot` 从 `rootfs/usr/share/kupfer-firstboot/denial-settings.json` 播种（电源键只熄屏等），不要直接改用户 home 作为真相源 |
| 终端/字体 | kitty + fish（默认 shell）、starship/zoxide/eza/bat；dotfiles 真相源 `rootfs/usr/share/elish/dotfiles/`，由 `elish-firstboot` 按文件部署；回退字体 `noto-fonts*`/`ttf-dejavu` 不可删；JetBrains Maple Mono 为私有文件 |
| 传感器/旋转 | SLPI DSP → `hexagonrpcd`（FastRPC）→ `libssc` → `iio-sensor-proxy` → `deniald`；`elish-qcom-rootfs` 先从 `/persist` 覆盖本机校准 registry 再启动 `hexagonrpcd-sdsp`；Denial 0.7.4+ 原生消费 `net.hadess.SensorProxy`，不要再部署旧的 `denial-iio-bridge`；`iio-sensor-proxy.service.d/10-hexagonrpcd.conf` 设置 `TimeoutStopSec=2s`，避免刚启动后重启被同步初始化阻塞拖到 90 秒 |
| 音频 | UCM 与内核 `0001`/`0020`/`0021` 补丁是一个契约；8 颗 CS35L41 由 `elish-speaker` 服务加载出厂校准；LADSPA 压缩器只挂真实 Speaker sink；`PLAYBACK_DIGITAL_VOLUME=800` 与分段音量映射已实机验证，`815` 风险高，不要随意提高增益/移除压缩器（B-036 保护）；麦克风强制 S16LE 的 WirePlumber 规则只作用于 Mic source；听音/录音验收必须重新做，历史声学数据不继承 |
| 充电 | 内核 `0013`–`0016`（SMB5/SC8551、安全限制、debugfs 控制、旁路、双 BQ27Z561 瞬时电流）配合 `rootfs/usr/local/bin/elish-charge-control` 后端 + D-Bus `org.elish.ChargeControl` + GTK 应用；禁止用户态直写充电寄存器；旧 `elish-fastcharge` 已移除；插着充电器启动可能停在非 PD 5V，需重插，不是缺陷 |
| 时钟 | 设备无 RTC：`elish-clock-restore.service` + `elish-clock-save.timer`（每 10min + 关机保存）+ `timesyncd` NTP；设备时间回到 1972 会导致 pacman TLS 失败，先校时再装包 |
| Wi-Fi / 蓝牙 | QCA6390 报全零 MAC：`elish-mac-address` 从设备身份派生本机管理地址，`wlp-mac.service` 在 NetworkManager 前写 WLAN MAC，`elish-bt-mac.service` 在 bluetooth 后写 mgmt 地址；地址绝不硬编码，只装 service 不装脚本会导致 203/EXEC |
| 指纹 | FPC（Truly，本机已验证录入/识别）与 Goodix（待对应实机验收）共用 `libfprint-goodixqsee`/`qsee-supplicant`，但设备包与 DTB 互斥；FPC 用 `...-{csot,boe}-fpc` 变体、L4C 1.8V、`fpcenu` TA；Goodix 用原节点与 `gfenu`；`gdm-fingerprint` PAM 栈单独存在，不得合并进 `gdm-password`；`tools/fingerprint` 的数据库导出/回灌预检门禁不得绕过 |
| 显示色彩/HDR/CABC | `rootfs/usr/local/bin/elish-display-color`（+ GTK 应用与 user service）、`elish-hdr`、`rootfs/usr/share/color/icc/elish/`；内核补丁 `0005`–`0007`、`0028`–`0030`、`0033` 与 `rootfs/etc/udev/rules.d/82-elish-panel-cabc.rules`、`50-elish-colord.rules` 配套；改面板补丁/ICC 后必须按 CSOT/BOE 分别验证 |
| 启动选择 | 合体 boot 内 2 × 4 KiB 请求页（`ELISHREQ`，最高有效 generation，CRC32 校验，损坏回退另一页）；优先级：有效请求页 > 菜单触摸/音量键临时选择 > SDAM 上次选择 > manifest 默认项（首次安装 Android），`auto` 不覆盖；有效请求页（`android`/`uefi`）跳过菜单直接启动目标；充电启动（`androidboot.mode=charger` 或 PMIC 充电启动原因）优先跳过菜单直接启动 Android 基镜像以显示 Android 充电页面（无 Android 基镜像才回退内置充电界面）；recovery 启动（`/chosen/bootargs` 有 `androidboot.slot_suffix=` 但无 `androidboot.force_normal_boot=1`，或显式 `bootmonitor.bootmode=recovery`/`androidboot.mode=recovery`/`androidboot.force_normal_boot=0`）同样跳过菜单、请求页与 SDAM 直接交还原厂内核入口，由 boot ramdisk 依 misc BCB 进入 recovery，且不消费请求页；Android 用模块按钮 / KernelSU WebUI，Linux 用 `elish-next-boot`（默认路径需 root，非 root 会提示 sudo）；菜单支持 NT36523 触摸点击直接确认，模块同时携带 CSOT/BOE 双固件并按 bootargs 面板运行时选择；不要 `dd` 整分区或 `qbootctl set_active` |
| 开机画面 | `pkgbuilds/device/elish-boot-splash/` + `profiles.default`；主题必须固定 `DejaVu Sans 12` / `DejaVu Sans Mono 12`，避免 initramfs 塞入 CJK 大字体（当前 `/boot` 为 320 MiB FAT32 ESP，旧 85 MiB `/boot` 已不再使用）；`/etc/mkinitcpio.conf.d/` 不是 kupfer 路径，正确位置是 `/etc/kupfer/mkinitcpio.conf.d/` |
| 震动 | 本机没有物理震动马达，PM8150B haptics 软件链路已结案，不再继续适配 |

## 6. 验证与交付

**主机侧最低检查：**

```sh
# 音频包与 rootfs 同步
python3 tools/audio/sync-package.py --check

# 修改过的 shell / Python 脚本
bash -n tools/fetch-uefi-assets.sh pkgbuilds/boot/android-bootimg-updater/update-bootimg.sh
shellcheck <script.sh>          # 若主机已安装
python3 -m py_compile rootfs/usr/local/bin/elish-next-boot kupferbootstrap/src/kupferbootstrap/image/{image,uefi,cli}.py
# kShimC4elish（仓库内，已忽略）：tests/test_repack.py / test_request.py / test_pack.py

# PKGBUILD 校验和与构建（先 rsync 缓存）
rsync -a --exclude='.git' ./pkgbuilds/ ~/.cache/kupfer/pkgbuilds/
kupferbootstrap packages build --arch aarch64 --force <repo>/<pkg>

# 镜像校验和（发布资源，先 cd 到产物目录）
sha256sum -c SHA256SUMS
```

- 修改内核补丁后必须实际应用并编译通过；`prepare()` 使用
  `patch -Np1 --forward --batch --fuzz=0`，补丁顺序/编号以 PKGBUILD `source`
  列表为准。内核 `UTS_RELEASE` 上限 64 字节，`_localversion` 由
  `_localversion_prefix` + 短主机名 + UTC 日期生成，不要制造超长版本号。
- 修改 `pkgbuilds/` 必须同步缓存并重建对应包；修改 `rootfs/` 后必须重新 `image build`
  （自动注入）或在设备上解包后验证实际生效；修改 `device-sm8250-common` 音频文件必须走
  `tools/audio/sync-package.py` 并 bump `pkgrel`。修改 UEFI/GRUB/模块或请求页时，必须
  重新构建模块 zip 与 `esp.img`，并在设备验证启动、切换与回滚。
- 涉及启动、显示、音频、输入、电源、网络、指纹、充电的改动，主机验证不能替代
  实机验证。实机验证需记录日期、`uname -r`、设备变体、命令与结果；没有设备照片/
  听音/录音记录时，明确写“未在设备验证”。

**设备侧常用核对（需授权连接）：**

```sh
uname -a; pacman -Q linux-sm8250
sudo elish-next-boot status
systemctl --failed
systemctl status gdm NetworkManager bluetooth elish-charge-control elish-speaker \
  iio-sensor-proxy hexagonrpcd-sdsp wlp-mac elish-bt-mac --no-pager
systemctl show iio-sensor-proxy -p TimeoutStopUSec
journalctl -b -u gdm -u elish-charge-control -u elish-speaker --no-pager
ip link show wlp1s0; bluetoothctl list
wpctl status
cat /sys/module/snd_soc_cs35l41/parameters/no_hibernate
bash verify-speaker.sh        # 或 tools/audio/verify-playback.sh（桌面用户下运行）
```

- 设备默认 shell 是 fish：远程多行脚本用 `ssh ... bash -s` 或
  `adb shell 'bash -c "..."'`。
- 设备 sudo 一条 SSH 命令只放一个 `sudo`，否则会触发 faillock；锁了用
  `faillock --user user --reset`。
- 改 `rootfs/` 后若只同步脚本不重启对应服务，不能宣称生效；核对实际运行版本、
  文件 hash、权限和属主。

**发布：**

- 自有包发布：先同步真相源（`python3 tools/rootfs/sync-package.py` /
  `python3 tools/audio/sync-package.py`，并确认 `--check`；`pkgbuilds/` 已 rsync 到
  `~/.cache/kupfer/pkgbuilds/`），再执行 `tools/repo/release.sh --dry-run` 检查，
  确认后发布新的不可变 `elish-repo-YYYY.MM.DD` Release（`release.sh` 或
  `build-repo.py publish` 前需用户明确授权）；发布后核对 `SHA256SUMS`、GPG 签名与
  上传文件含 `elish-migrate.sh`，并确认 `elish-update` 能解析最新标签。老系统先用
  `elish-migrate.sh` 接入签名仓库。详见 [tools/repo/README.md](tools/repo/README.md)。
- 发布资源由本地 `image build` 生成（自动叠加 `rootfs/`，输出 `root.img`、`esp.img`、
  `uefi.img`、模块 zip 与 `SHA256SUMS`）；`root.img` 可 zstd 分卷。发布前确认镜像内
  包含预期的 `linux-sm8250`、`flavour-denial`、`elish-boot-splash` 等版本，并在文档/
  发布稿中写明变体与校验方式；
  发布前确认 `root.img` 内实际包含本次 `rootfs/` 变更（例如 `debugfs -R 'cat ...'` 核对），
  不要只依赖旧缓存镜像。
- `artifacts/`、`diagnostics/`、`kbs-venv/`、镜像和下载缓存都不提交。
- 交付说明需列出：改动范围、Markdown 围栏/链接、是否含真实地址/凭据、命令与
  `--help` 是否与实现一致、产物名与校验和、以及“未在设备验证”标记。

## 7. 常见坑与经验

- **改了 `pkgbuilds/` 不生效**：kupferbootstrap 读 `~/.cache/kupfer/pkgbuilds/`；
  每次 rsync，必要时 bump `pkgrel` 或 `--force`。
- **`rootfs/` 没进镜像**：当前 `image build` 会自动叠加仓库 `rootfs/`；若在仓库外构建或
  看到 `rootfs/ overlay not found` 警告，用 `--rootfs-overlay` / `KUPFER_ARCH4ELISH_ROOT`
  指定。旧流程的 `full.img` 已不再产出。
- **`sudo: kupferbootstrap: command not found`**：用
  `sudo -E env "PATH=$PATH" kupferbootstrap ...`；主机 sudo 密码不是设备密码。
- **rootfs 文件属主错误**：注入/部署必须 `--owner=0 --group=0 --numeric-owner`
  或 root 解包，否则首启服务和桌面配置权限异常。
- **旧包遮蔽**：本地缓存残留旧 `libdisplay-info 0.2.0` 会遮蔽 ALARM 0.3.0，
  GDM 黑屏；删缓存目录并 `repo-remove` 本地旧包。
- **设备无 RTC**：开机时间可能回到 1972，先 `sudo date -s "<UTC时间>"` 再动
  pacman；Linux 侧有自动恢复服务兜底。
- **sudo faillock**：SSH 里连续多条 `echo pw | sudo -S` 会让第一条吞掉 stdin 并
  累计失败；每条 SSH 只放一个 sudo，锁了 `faillock --user user --reset`。
- **Docker 刷新 iptables**：会清掉 USB NAT 的自定义 FORWARD 规则，断网先查这里；
  USB 网卡名会变，用 `ip -br addr` 确认；转发 ICMP 不通正常，用 `curl` 测 TCP。
- **fish 语法**：远程自动化用 `bash -s`，不要假设远端是 bash。
- **服务必须用绝对路径**：`/usr/local/bin/...`；只装 service 不装脚本会 203/EXEC。
- **Plymouth 体积**：主题字体未固定会匹配 NotoSansCJK，导致 initramfs 膨胀；
  `elish-boot-splash` 必须固定 DejaVu 小字体（当前 `/boot` 为 320 MiB FAT32 ESP，
  不再有旧 85 MiB `/boot` 限制）。
- **GRUB standalone 内嵌配置**：`BOOTAA64.EFI` 是 `grub-mkstandalone` 生成，内嵌固定
  大小 `boot/grub/grub.cfg`，外部 `EFI/BOOT/grub.cfg` 不生效。`image build` 与设备端
  `update-bootimg` 会等长原地替换内嵌条目；只改外部文件会出现 `/elish-<variant>.dtb not found`。
- **ESP FAT32 4K 扇区**：`esp.img` 用 `mkfs.vfat -F 32 -S 4096 -n ESP`，默认 320 MiB，
  允许 260–476 MiB；分区小于 260 MiB 会失败。mtools 在容器内以 root 执行。
- **AVB / OTA / 模块备份**：模块写活动槽 boot 后 AVB hash 失配是预期，保持解锁，
  不要刷 `vbmeta` 或锁 bootloader；OTA 后重新 root 并重装模块。原厂 boot 备份在
  `/data/adb/elish-uefi-boot/boot${SLOT}.img`，卸载模块时仅在当前仍是合体镜像时还原。
- **请求页只写 4 KiB**：Android 用模块按钮 / KernelSU WebUI，Linux 用 `elish-next-boot`；
  不要 `dd` 整分区，也不要用 `qbootctl set_active` 切换系统。
- **BOE 的 UEFI DTB 未验证**：`uefi.img` 内嵌 Mu-Silicium 参考 DTB（CSOT），BOE 复用同一
  UEFI DTB、由 GRUB 加载 BOE 设备 DTB；首次使用需备份并准备回滚。
- **刚启动就重启延迟（2026-12-26 修复）**：`iio-sensor-proxy` 开机后约 33 秒阻塞在同步
  传感器初始化且不处理 SIGTERM，旧 unit 默认 `TimeoutStopSec=90s` 会让重启等 30–90 秒。
  drop-in 已设 `TimeoutStopSec=2s`；实机 5 轮即时重启均正常。
- **mkinitcpio 配置路径**：kupfer 用 `/etc/kupfer/mkinitcpio.conf.d/`，不是
  `/etc/mkinitcpio.conf.d/`；`45-plymouth.conf` 要排在 `51-rootfs.conf` 前。
- **设备端时间/包管理**：`rootfs/etc/pacman.conf` 已用 aliyun ALARM + denial +
  kupfer 源；主机 `pkgbuilds/repos.yml` x86_64 用 TUNA、aarch64 用 aliyun。
  不要把官方仓库或其他移植源混进来。
- **内核补丁编号会随基线重排**：README/TODO/docs 中的旧编号（如 `0018`/`0019`
  音频、`0020`–`0024` 充电）与当前 PKGBUILD 的 `0001`–`0038` 不同；改文档时先
  对照当前 `source` 列表和补丁标题，不要盲改或制造重复编号。
- **`kupferbootstrap/` 是 fork**：不要随意用上游覆盖；若需改动（如下载重试、UEFI 镜像
  构建），记录原因并做最小验证。
- **文档漂移**：README/TODO/docs 中仍保留 7.2.0/旧 A/B 时代的历史记录，当前启动链为
  kShim + UEFI（2026-12-26 实机验证）；修改前先 `git status` 与查看实际文件，
  新增记录区分历史证据与本次复测，不要把未提交改动当成已完成验收。

## 8. 文档、提交与任务边界

- **过程可见**：使用工具写代码、构建、刷机或验证时，顺手用简短中文说明当前在做什么、
  为什么做、下一步是什么；长命令开始/结束时给出状态，失败时说明现象与下一步。
  只汇报可观察的行动和结果，不输出内部推理。
- 项目文档正文使用**中文**（与 README/docs/TODO 一致）；代码、标识符、命令和
  commit subject 保持英文。标题层级不超过三级。`README.md` 是唯一项目入口，详细
  内容放 `docs/`；不要复制一份重复的 README 镜像。
- 行为/硬件/构建方式变化时同步更新 `README.md`、`docs/`、`TODO.md`、
  `BOOT-SPLASH.md` 中受影响的页面；文档中的命令要注明运行位置（主机/设备）、
  前提和预期结果，未执行的验证写“待验证/未在设备验证”。
- 提交格式沿用仓库风格：`area: summary`（如 `linux-sm8250:`、`rootfs:`、
  `device-sm8250-common:`、`tools:`、`docs:`），正文说明 what/why/how verified。
  独立、可审查地提交；任务禁止提交时只交付 diff。
- 强制规则：**本地验证后再提交**（主机检查 + 受影响时本地构建 + 涉及设备行为时
  实机复测）；**本地构建与发布/文档命令保持一致**，不靠未记录的步骤或 CI 兜底。
- 任务给定的提交授权和写入边界优先于本手册的一般约定；不要在未授权时改设备、
  切换槽、重启、刷机或重分区。
