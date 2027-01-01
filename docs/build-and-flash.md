# 构建、刷机与双系统切换（kShim + UEFI）

本文档是 **从零构建并刷入** arch4elish 的完整教程：主机依赖、kupferbootstrap 安装与配置、PKGBUILD 缓存同步、设备私有文件提取、UEFI 分离镜像构建、ESP 刷写、Android 模块安装与双系统切换。日常使用请看 [README](../README.md)。

> 当前默认启动链为 **Android 活动槽 boot（原厂 Android + kShim + UEFI BootShim/FD 合体）→ FAT32 ESP（GRUB + Linux Image + 变体 DTB + initramfs）→ linux 分区 rootfs**。旧的 A/B 双槽方案（`boot_b` 放 `aboot.img`、擦 `dtbo_b`、`qbootctl set_active`）已被替换，仅保留为历史记录。
>
> **验证状态（2026-12-26，CSOT + FPC，内核 `7.3.8-NekoMake-ysarch-20261226`）**：主机镜像构建、模块修补当前活动槽 boot、默认 Android 启动、UEFI → GRUB → Linux 启动、Android ↔ UEFI 请求页双向切换、模块卸载逐字节还原、设备端 `update-bootimg` 幂等更新均已实机验证。**BOE 面板、Goodix 指纹与 Linux 单系统（`uefi.img` 刷 `boot_b`）流程尚未在对应实机验证。**

## 目录结构

```
pkgbuilds/            本地 PKGBUILD（kupferbootstrap 用，共 100+ 个）
  linux/sm8250/       内核: postmarketOS sm8250 fork 7.3.8（含 SMB2/SMB5 充电 + SC8551 双泵/PPS + 双 BQ27Z561 电量计）
                      关键: pmos-sm8250-fork.config (来自 Magma-71453 参考仓库)
  main/libdisplay-info/  旧 0.2.0 已移除/禁用（会遮蔽 ALARM 的 0.3.0，见 troubleshooting）
  device/device-sm8250-xiaomi-elish/   设备包（deviceinfo、cmdline、CSOT/BOE × FPC/Goodix 变体）
  device/device-sm8250-common/         公共设备包（UCM、扬声器、传感器等）
  device/elish-boot-splash/            Plymouth 开机动画包
  boot/android-bootimg-updater/        ESP 更新 hook（更新 /boot 的 Image/DTB/grub.cfg）
  firmware/sm8250-xiaomi-elish/        elish 固件包（fpcenu.* 需本地放入，其余从 GitHub 下载）
  gnome_mobile/flavour-denial/         桌面 flavour 元包
  main/elish-{base-config,boot,charge-control,display-color,sensors,fingerprint,network,clock,desktop,update}/  从 rootfs/ 拆出的组件包（files/ 由 tools/rootfs/sync-package.py 同步）
  main/{pipewire-elish-pulse,wireplumber-elish-mixer,libpulse-elish-preload}/  音量百分比映射插件包
  main/{elish-keyring,elish-meta}/     签名仓库公钥与运行时元包
rootfs/               设备根文件系统覆盖（真相源；image build 自动应用）
  etc/gdm/custom.conf               AutomaticLoginEnable=False（勿开自动登录！）
  etc/pacman.conf                  [elish] 签名仓库配置（elish-update 管理 mirrorlist）
  etc/systemd/system/display-manager.service -> gdm.service
  usr/share/wayland-sessions/denial.desktop
  usr/local/bin/elish-*             充电控制 / 时钟 / MAC 地址 / 传感器 / elish-next-boot / elish-update 等本机脚本
  usr/share/qcom/...                Qualcomm hexagonfs 树（不入库，由脚本拉取）
  usr/share/fonts/...               字体（不入库，自行下载）
tools/rootfs/sync-package.py         同步 rootfs/ 到组件包 files/ 并检查覆盖
tools/repo/                          显式包清单、签名建库与 GitHub Release 发布工具（见 tools/repo/README.md）
tools/pull-android-files.sh          从 Android 槽 adb 拉取私有文件到本仓库
tools/fetch-uefi-assets.sh           下载并校验固定版本的 UEFI 素材（不入库）
setup-greeter.sh.legacy-greetd       旧 greetd+sway+gtkgreet 方案（已废弃，留档）
kupferbootstrap/      kupferbootstrap 源（本仓自带 fork；image/uefi.py 负责 ESP 与 UEFI）
  src/kupferbootstrap/image/uefi.py  UEFI 素材下载校验、DTB/grub.cfg/模块解析
  src/kupferbootstrap/image/image.py root.img + FAT32 esp.img + uefi.img 构建
BOOT-SPLASH.md        开机画面（Plymouth elish-splash）构建参数与实现
kShimC4elish/         仓库内配套仓库（.gitignore 忽略，手动 clone）：kShim fork、设备端重打包工具与 Magisk/KernelSU 模块源码
```

注意：`kupferbootstrap` 实际读取的是 `~/.cache/kupfer/pkgbuilds/`，**不是**本仓库的 `pkgbuilds/`。本地改完 `pkgbuilds/` 后必须手动同步过去（见下文）。**同步时不要使用 `rsync --delete`**：缓存里还存放 kupfer 下载的源码 tarball（例如 `qsee-supplicant-0.1.1.tar.gz`），带 `--delete` 会把它们删掉并导致后续构建失败。

## 从零构建

### 0. 前置条件

- 设备：Xiaomi Pad 5 Pro（`elish`，Snapdragon 870 / sm8250），已解锁 bootloader，已 root（Magisk 或 KernelSU）。首次安装需在 recovery 中缩小 `userdata` 并创建 `esp`/`linux` 分区（见[刷机 › 分区教程](#flash)）；已有 `esp`/`linux` 可直接刷入 ESP/rootfs 并安装模块。**分区操作有风险，先备份；刷 Linux 全程不要动 `userdata`、`super`、`modem`、`persist` 等 Android 分区。**
- 构建主机：Linux（推荐 Arch Linux；其他发行版需要 Docker）。至少预留 ~30 GB 磁盘（chroot、ccache、8 GB 级镜像）与足够内存。
- 一台能通过 USB 连接设备的电脑，安装 `adb` / `fastboot`，设备已开启 USB 调试并授权本机。
- 私有文件提取需要设备处于 Android 模式；如果当前在 Linux，先切回 Android（模块按钮 / KernelSU WebUI / Linux `elish-next-boot request android`）。
- 构建 UEFI 镜像还需要 `kShimC4elish` 仓库：推荐直接 clone 到本仓库内（`kShimC4elish/`，已被 `.gitignore` 忽略），也兼容相邻 `../kShimC4elish`，或通过 `--module-dir` / `ELISH_MODULE_DIR` 提供模块 zip。模块构建脚本会自动下载并校验固定版本的 NT36523 触摸固件，不需要先构建 arch4elish 的固件包。UEFI 素材 `boot-elish.img` 与 `BOOTAA64.EFI` 会按固定 commit + SHA256 自动下载并缓存到 `~/.cache/kupfer/images/uefi-src/`。

### 1. 主机依赖

Arch Linux 主机：

```sh
sudo pacman -S --needed base-devel python python-pip git android-tools docker rsync
sudo systemctl enable --now docker
sudo usermod -aG docker "$USER"
# 重新登录桌面/终端，让 docker 组生效
```

本仓库的配置默认使用 Docker wrapper（`[wrapper] type = "docker"`），因此即使 Arch 主机也建议装 Docker 并加入 `docker` 组。非 Arch 主机必须安装 Docker（或 Podman 兼容环境，未测试）。如果你完全在 Arch 主机上用宿主机工具构建，也可把配置里的 `type = "docker"` 改为 `type = "none"`（需要宿主机具备 `pacman`/`pacstrap`/`makepkg` 等工具）。

构建还需要 `sudo` 权限来创建 loop 设备、挂载镜像、执行 `mkfs`。**主机 sudo 密码不是设备密码**，请使用你自己的主机密码。

### 2. 获取仓库并安装 kupferbootstrap

```sh
git clone https://github.com/NekoMake/arch4elish.git
cd arch4elish

# 配套的 kShim 模块源码放在仓库内，已被 .gitignore 忽略（不要求与主仓库同名或相邻）
git clone https://github.com/NekoMake/kShimC4elish.git kShimC4elish

# 用本仓库自带的 kupferbootstrap fork 创建虚拟环境
python3 -m venv kbs-venv
kbs-venv/bin/pip install -e ./kupferbootstrap

# 软链到 PATH（~/.local/bin 需在 PATH 中）
mkdir -p ~/.local/bin
ln -sf "$PWD/kbs-venv/bin/kupferbootstrap" ~/.local/bin/kupferbootstrap
kupferbootstrap --help
```

`kbs-venv/` 已被 `.gitignore` 排除。若你已有 `~/.local/bin/kupferbootstrap` 软链，确认它指向本仓库的 `kbs-venv/bin/kupferbootstrap`（而不是其他版本）。

### 3. 配置 kupferbootstrap

配置文件位于 `~/.config/kupfer/kupferbootstrap.toml`。可先运行 `kupferbootstrap config init -N` 生成默认配置再编辑，或直接写入下面这份与本仓库配套的配置：

```toml
[wrapper]
type = "docker"

[build]
ccache = true
clean_mode = true
crosscompile = true
crossdirect = false
threads = 0

[pkgbuilds]
git_repo = "https://gitlab.com/kupfer/packages/pkgbuilds.git"
git_branch = "dev"

[pacman]
parallel_downloads = 4
check_space = true
repo_branch = "dev"

[paths]
cache_dir = "/home/<你的用户名>/.cache/kupfer"
chroots = "%cache_dir%/chroots"
pacman = "%cache_dir%/pacman"
packages = "%cache_dir%/packages"
pkgbuilds = "%cache_dir%/pkgbuilds"
jumpdrive = "%cache_dir%/jumpdrive"
images = "%cache_dir%/images"
ccache = "%cache_dir%/ccache"
rust = "%cache_dir%/rust"

[profiles]
current = "default"

[profiles.default]
parent = ""
device = "sm8250-xiaomi-elish-csot-fpc"
flavour = "denial"
pkgs_include = ["elish-boot-splash", "elish-oobe"]
pkgs_exclude = []
hostname = "kupfer"
username = "user"
skip_create_user = true
password = "<your-device-password>"
size_extra_mb = "0"

# 用 `kupferbootstrap image build nosplash` 构建不带 Plymouth 的版本
[profiles.nosplash]
parent = "default"
pkgs_exclude = ["elish-boot-splash"]
```

要点：

- `paths.cache_dir` 改成你的实际 home；其余 `%cache_dir%` 会展开到它。
- `device` 选择硬件变体（四种组合均在同一设备包中定义）：
  - `sm8250-xiaomi-elish-csot-fpc`（本机实测：CSOT 面板 + FPC 指纹）
  - `sm8250-xiaomi-elish-csot-goodix`
  - `sm8250-xiaomi-elish-boe-fpc`
  - `sm8250-xiaomi-elish-boe-goodix`
  刷错面板（CSOT/BOE）会黑屏；FPC/Goodix 选错则指纹不可用。
- `flavour = "denial"` 使用本仓库的 `pkgbuilds/gnome_mobile/flavour-denial`（stock gnome-shell/mutter/gdm + denial + vulkan-freedreno，不含 mobile 包）。
- `skip_create_user = true` 不在镜像里预创建普通用户；首次启动由 `denial-oobe` 引导创建账户，并设置默认 shell 与 dotfiles。`username`/`password` 此时仅作为构建配置占位，不再是默认登录凭据。
- `elish-oobe` 元包依赖 `denial-oobe`、`denial-oobe-service`、`greetd`、`sway` 与 `elish-desktop`，只在首启 OOBE 期间使用；`denial-oobe`/`denial-oobe-service` 来自上游预编译 `[denial-apps-gpui]` 仓库（`https://github.com/minecraft1024a/denial-apps-gpui/releases/download/pacman-$arch`，`repos.yml` 标记 `remote_only: true`，不在本地编译），`rootfs/etc/pacman.conf` 同时写入该仓库供设备更新。创建首用户后 `elish-oobe-cleanup` 会卸载这组包（含 `denial-oobe-service`）并清理 greeter 配置，随后由 GDM 接管登录。OOBE 栈不放在 `flavour-denial` 依赖里，避免卸载后桌面 flavour 依赖破损。
- `device-sm8250-xiaomi-elish-common` 依赖 `elish-meta`，由它拉入从 `rootfs/` 拆分出的组件包（`elish-base-config`、`elish-boot`、`elish-panel-extensions`、`elish-charge-control`、`elish-display-color`、`elish-sensors`、`elish-fingerprint`、`elish-network`、`elish-clock`、`elish-desktop`、`elish-update`、`elish-keyring`）以及三个音频插件包。`elish-boot` 同时提供 `elish-boot-control` 系统 D-Bus 服务（供 Denial Panel 双系统页面调用，见 [desktop.md › Denial Panel 扩展](desktop.md#denial-panel-扩展)）。组件包的 `files/` 构建输入由 `tools/rootfs/sync-package.py` 从 `rootfs/` 同步（未跟踪，需 rsync 到 kupfer 缓存）；私有 `rootfs/usr/share/qcom/`、字体与历史预编译二进制仍只通过 rootfs 覆盖层提供。
- `pkgs_include = ["elish-boot-splash", "elish-oobe"]` 让默认构建带 Plymouth 开机动画与首启 OOBE；`nosplash` profile 继承 default 但排除 `elish-boot-splash`。详见 [BOOT-SPLASH.md](../BOOT-SPLASH.md) 与 [desktop.md](desktop.md)。

可用 `kupferbootstrap config get profiles.default.device` 之类命令确认配置已被解析。

### 4. 初始化 PKGBUILD 缓存并同步本仓库改动

```sh
# 1) 克隆上游 PKGBUILDs 到 ~/.cache/kupfer/pkgbuilds/，并填充 SRCINFO 缓存
kupferbootstrap packages init

# 2) 用本仓库的 pkgbuilds/ 覆盖（同步本地修改/新增包，不删除上游其余包）
python3 tools/rootfs/sync-package.py
rsync -a --exclude='.git' ./pkgbuilds/ ~/.cache/kupfer/pkgbuilds/
```

为什么需要第 2 步：kupferbootstrap 的所有包查找、SRCINFO 解析和 `makepkg` 都在 `~/.cache/kupfer/pkgbuilds/` 中进行；只改仓库里的 `pkgbuilds/` 不会生效。每次修改 `pkgbuilds/`（PKGBUILD、补丁、install 文件等）或 `rootfs/` 组件包文件后都要重新执行同步。**不要加 `--delete`**：缓存中的 `~/.cache/kupfer/pkgbuilds/<pkg>/*.tar.gz` 等下载源码不在仓库里，`--delete` 会误删它们（如 `qsee-supplicant-0.1.1.tar.gz` 需按 PKGBUILD 的 SHA256 从上游重新生成/下载）。`pkgbuilds/**/files/` 是组件包生成目录，已加入 `.gitignore`。

- `kupferbootstrap packages update` 会 `git pull` 上游并可能覆盖/冲突本地改动；执行后要重新 rsync 本仓库 `pkgbuilds/`。
- 如果本仓库**删除或改名**了某个包（例如 `main/libdisplay-info` 旧 0.2.0），仅 rsync 不会删除缓存里的旧目录；请手动从 `~/.cache/kupfer/pkgbuilds/` 删除旧 PKGBUILD/包，并用 `repo-remove` 从本地仓库移除旧包，否则旧包会遮蔽 ALARM 版本（GDM 黑屏，见 [troubleshooting.md](troubleshooting.md)）。
- 首次 `image build` 会自动构建缺失/过期的本地包；单独构建某个包用：

  ```sh
  kupferbootstrap packages build --arch aarch64 --force linux/sm8250
  kupferbootstrap packages build --arch aarch64 --force device/elish-boot-splash
  kupferbootstrap packages build --arch aarch64 --force device/device-sm8250-xiaomi-elish
  kupferbootstrap packages build --arch aarch64 --force boot/android-bootimg-updater
  kupferbootstrap packages build --arch aarch64 --force base-kupfer
  kupferbootstrap packages build --arch aarch64 --force firmware/sm8250-xiaomi-elish
  ```

  构建产物在 `~/.cache/kupfer/packages/aarch64/<repo>/*.pkg.tar.*`，同时更新本地仓库索引。没有改 `pkgrel` 时 `--force` 可强制重编；常规修改建议顺手 bump `pkgrel`。

## 获取设备私有文件（字体 / Qualcomm 固件 / TA）

以下文件**不随本仓库分发**（`.gitignore` 已排除），需要从你自己的设备或上游单独获取。推荐用 `tools/pull-android-files.sh` 自动从 Android 槽提取 TA 与 hexagonfs 树。

| 内容 | 本仓路径（gitignore 掉） | 实际来源 / 获取方式 |
|---|---|---|
| JetBrains Maple Mono 字体（5 字重，约 92 MB） | `rootfs/usr/share/fonts/jetbrains-maple-mono/` | **不来自 Android**。从字体上游发行渠道下载 `JetBrainsMapleMono-{Regular,Bold,Italic,SemiBold,Medium}.ttf` 放入该目录；`tools/pull-android-files.sh` 不处理字体。缺失时系统回退到 Noto/DejaVu，桌面仍可启动但 kitty 等不会使用预期字体 |
| hexagonfs 树（289 文件，约 28 MB：`acdb/`、`dsp/{adsp,cdsp,sdsp}`、`sensors/{config,registry,sns_reg.conf,sensors_list.txt,sensors_settings,sns_reg_version}`、`socinfo/`） | `rootfs/usr/share/qcom/sm8250/Xiaomi/elish/` | 由 `tools/pull-android-files.sh` 按 `hexagonrpcd(1)` 的路径映射从 Android 槽提取：`/vendor/etc/acdbdata`、`/vendor/dsp`、`/vendor/etc/sensors/config`、`/vendor/etc/sensors/sns_reg_config`、`/mnt/vendor/persist/sensors/...`、`/sys/devices/soc0/*`。**注意**：`sensors/registry/` 是每台设备独立的 persist 校准数据（约 155 个文件），必须从本机提取；运行时 `elish-qcom-rootfs` 还会用 `/persist/sensors/registry/registry/*` 再覆盖一次。仓库此前引用的 GitHub `lujianhua/xiaomi-elish-firmware@51e9ac8c` hexagonfs 只作上游参考/离线兜底，并非 Android 原始路径的直接拷贝 |
| fpcenu TA（FPC 指纹，9 个文件） | `pkgbuilds/firmware/sm8250-xiaomi-elish/fpcenu.{mdt,b00..b07}`（另同步到 `~/.cache/kupfer/pkgbuilds/firmware/sm8250-xiaomi-elish/`） | Android 槽 `/vendor/firmware_mnt/image/`（备用 `/vendor/firmware/image/` 等，由脚本探测）；SHA256 必须与 `pkgbuilds/firmware/sm8250-xiaomi-elish/PKGBUILD` 的 `sha256sums` 一致。脚本也会探测 Goodix 变体的 `gfenu.*` 并提示，不会拉取 |
| 可选内核固件：`adsp.mbn` / `cdsp.mbn` / `slpi.mbn` / `venus.mbn` / `a650_zap.mbn`、`cirrus/cs35l41*`、`novatek/nt36523*` | 不需要本地放置 | 由 `firmware-sm8250-xiaomi-elish` 的 PKGBUILD 从 GitHub tarball 下载并安装到 `/usr/lib/firmware/...`；脚本只探测设备上是否存在并报告，不拉取 |

qsee-supplicant / libfprint-goodixqsee 等包由 `pkgbuilds/` 中的 PKGBUILD 自动拉取源码编译，无需手动准备。

### 自动拉取脚本 `tools/pull-android-files.sh`

前提：设备已连接、处于 **Android 系统（A 槽）**、`adb devices` 状态为 `device` 且已授权 USB 调试；需要能读取 `/vendor`、`/mnt/vendor/persist` 与 `/sys/devices/soc0`。部分系统/权限收紧时 `adb shell` 读不到 `/vendor/firmware_mnt/image` 或 persist，脚本会明确提示 Permission denied；可尝试 `adb root`（userdebug/rooted）或使用 root/recovery 提取。

```sh
# 先干跑：只检查设备与路径，不写文件
tools/pull-android-files.sh --dry-run

# 全部拉取：fpcenu TA + hexagonfs + 可选固件探测
tools/pull-android-files.sh

# 只拉某一类
tools/pull-android-files.sh --only ta
tools/pull-android-files.sh --only qcom
tools/pull-android-files.sh --only extra

# 多设备或指定序列号
tools/pull-android-files.sh --serial <device-serial>

# 写入其他仓库根目录（测试/备用）
tools/pull-android-files.sh --dest /path/to/arch4elish
```

脚本行为与选项：

- `--only ta|qcom|extra|all`（默认 `all`）：`ta` 只拉 fpcenu.* 并校验 SHA256、同步缓存；`qcom` 只拉 hexagonfs；`extra` 只探测可选固件与 `gfenu.*`。
- `-n, --dry-run`：只做 adb 设备检查、路径探测与打印计划，不写入文件。
- `-s, --serial` / `ANDROID_SERIAL`：指定设备；未指定时必须只有一台在线设备。
- `--dest`：仓库根目录（默认脚本所在仓库）。
- `--cache-dir`：kupfer 缓存目录（默认 `~/.cache/kupfer`）；`--no-cache-sync` 可关闭 TA 缓存同步。
- `--allow-ta-mismatch`：`fpcenu.*` 的 SHA256 与 PKGBUILD 不一致时仅警告（默认会失败退出，需你更新 PKGBUILD 的 `sha256sums`）。
- 设备检查：验证 `adb get-state == device`、`ro.product.device == elish`（或 `ro.product.vendor.device == elish`）、`sys.boot_completed == 1`；若活动槽是 `_b` 会警告。
- 拉取映射：
  - TA：`/vendor/firmware_mnt/image/fpcenu.*` → `pkgbuilds/firmware/sm8250-xiaomi-elish/`，并同步到 `~/.cache/kupfer/pkgbuilds/firmware/sm8250-xiaomi-elish/`（仅当该缓存目录已存在）。
  - hexagonfs：`/vendor/etc/acdbdata` → `acdb/`；`/vendor/dsp` → `dsp/`；`/vendor/etc/sensors/config` → `sensors/config/`；`/vendor/etc/sensors/sns_reg_config` → `sensors/sns_reg.conf`；persist `/mnt/vendor/persist/sensors/registry/registry` → `sensors/registry/`（备用 `/persist/sensors` 等）；persist `sensors_list.txt`、`cit_sensors_list.txt`、`sensors_settings`、`sns_reg_version` → `sensors/`；`/sys/devices/soc0/{hw_platform,platform_subtype,platform_subtype_id,platform_version,revision,soc_id}` → `socinfo/`。
  - 目标目录会用本次设备内容整体替换，避免旧设备文件残留。
  - 结束时输出文件数、字节数、TA 各文件 SHA256 与 hexagonfs 树内容摘要。
- 脚本**不**下载字体，也**不**执行 `git add/commit/push`。

手动提取参考（脚本失败时排查用）：

```sh
adb shell 'ls -l /vendor/firmware_mnt/image/fpcenu.*'
adb pull /vendor/firmware_mnt/image/fpcenu.mdt pkgbuilds/firmware/sm8250-xiaomi-elish/
adb pull /vendor/etc/acdbdata/. /tmp/acdb/          # 不同 adb 版本行为可能不同，推荐直接跑脚本
adb shell 'ls -l /mnt/vendor/persist/sensors/registry/registry | head'
```

### 字体（可选但推荐）

从 JetBrains Maple Mono 上游发行包下载 5 个字重放到：

```text
rootfs/usr/share/fonts/jetbrains-maple-mono/
  JetBrainsMapleMono-Regular.ttf
  JetBrainsMapleMono-Bold.ttf
  JetBrainsMapleMono-Italic.ttf
  JetBrainsMapleMono-SemiBold.ttf
  JetBrainsMapleMono-Medium.ttf
```

约 92 MB，已在 `.gitignore` 中排除。系统同时安装 `noto-fonts noto-fonts-cjk noto-fonts-emoji ttf-dejavu` 作为回退；不要为了省空间删掉这些回退字体，否则中文/emoji 可能变方块或文字消失（见 [troubleshooting.md](troubleshooting.md)）。

## 镜像构建（主机）

先确认私有文件已到位：

```sh
test -s pkgbuilds/firmware/sm8250-xiaomi-elish/fpcenu.mdt
test -s rootfs/usr/share/qcom/sm8250/Xiaomi/elish/socinfo/soc_id
test -d rootfs/usr/share/qcom/sm8250/Xiaomi/elish/sensors/registry
test -f rootfs/usr/share/qcom/sm8250/Xiaomi/elish/sensors/sns_reg.conf
# 字体可选
ls rootfs/usr/share/fonts/jetbrains-maple-mono/ 2>/dev/null
```

然后构建（`sudo -E` 保留 PATH，使 sudo 能找到 `~/.local/bin/kupferbootstrap`；`sudo -v` 先缓存密码避免中途询问）：

```sh
echo '<sudo-pass>' | sudo -S -v
sudo -E env "PATH=$PATH" kupferbootstrap image build
# 产物: ~/.cache/kupfer/images/
#   sm8250-xiaomi-elish-csot-fpc-denial-root.img
#   sm8250-xiaomi-elish-csot-fpc-denial-esp.img
#   sm8250-xiaomi-elish-csot-fpc-denial-uefi.img
#   elish-uefi-boot-magisk-v1.0.0.zip
#   elish-uefi-boot-ksu-v1.0.0.zip
#   SHA256SUMS
```

- 不带 Plymouth 开机动画：`sudo -E env "PATH=$PATH" kupferbootstrap image build nosplash`（产物同名，注意先备份或改名旧镜像）。
- 设备变体名会体现在产物文件名里（如 `...-csot-goodix-...`、`...-boe-fpc-...`）；以下示例以 `csot-fpc` 为准。
- 可用参数：`--esp-size-mb N`（默认 320，允许 260–476）、`--module-dir DIR`（模块 zip 所在目录，默认按 `ELISH_MODULE_DIR` → `KSHIM_ROOT/out/module` → 仓库内 `kShimC4elish/out/module` → 相邻 `../kShimC4elish/out/module` → `~/.cache/kupfer/images/module` 查找；Docker wrapper 会把仓库外目录只读挂载到 `/elish-module`）、`--rootfs-overlay DIR`（仓库根或 `rootfs/` 目录，默认自动探测）。
- 构建过程：kupferbootstrap 在 Docker chroot 内用 pacman 安装 `device-sm8250-xiaomi-elish-csot-fpc`、`flavour-denial` 及依赖包，并自动叠加仓库 `rootfs/`，生成：
  - `...-root.img`：ext4 文件系统，LABEL=`kupfer_root`，约 7.62 GiB，直接 `fastboot flash linux`；不含 `/boot` 启动文件（首启 initramfs 的 `rootfsresize` 自动扩到整个 `linux` 分区）；
  - `...-esp.img`：FAT32（4096 B 逻辑扇区，label `ESP`，默认 320 MiB），直接 `fastboot flash esp`；包含 `EFI/BOOT/BOOTAA64.EFI`（GRUB）、按设备变体生成的 `EFI/BOOT/grub.cfg`、`Image`（未压缩内核）、`elish-<变体>.dtb`（CSOT/BOE/FPC/Goodix 对应设备包 DTB）、`initramfs-linux.img`；
  - `...-uefi.img`：固定版本的 `boot-elish.img`（UEFI BootShim + FD，约 1.1 MB），用于 Linux 单系统（刷 `boot_b`）或需要独立 UEFI 启动镜像的场景；Android 双系统模块流程不需要单独刷它；
  - `elish-uefi-boot-{magisk,ksu}-v*.zip`：从 `kShimC4elish` 仓库复制过来的 Magisk / KernelSU 模块包，安装后在设备上把当前活动槽原厂 boot 修补为「Android + kShim + UEFI」合体镜像；
  - `SHA256SUMS`：上述全部产物的校验和。
- `full.img` 与旧 `boot.img` 不再默认产出；`image flash` / `image boot` 子命令已移除，kupferbootstrap 只负责构建。
- 首次构建耗时较长（要编译内核、libfprint-goodixqsee、qsee-supplicant、三个本地音频插件包等）；后续有 ccache/本地仓库会快很多。
- 构建依赖 Docker 镜像内的 `dosfstools` 与 `mtools`（`kupferbootstrap/Dockerfile` 已加入）；ESP 通过 mtools 在容器内以 root 填充，不依赖主机 loop mount。

### UEFI / ESP 素材来源与校验

`image build` 需要的两个上游素材固定自 `lgs3137/xiaomi-elish-linux` commit `84a638e0b5a347f4a8eff34820e2f1871f7f3412`，首次构建自动下载并校验 SHA256，缓存到 `~/.cache/kupfer/images/uefi-src/`（可用 `ELISH_UEFI_DIR` 覆盖；不入库）：

| 文件 | 上游路径 | SHA256 |
|---|---|---|
| `boot-elish.img` | `edk2/boot-elish.img` | `cea42343d841527272d913356fe6ba709a9df591e2741e49faf5f044f0dfef1c` |
| `esp/EFI/BOOT/BOOTAA64.EFI` | `esp/EFI/BOOT/BOOTAA64.EFI` | `1a528994733e1fe64ea09519c3e8f7b4c07288a773e98c04d95d523a30b0f5f4` |

也可先手动执行 `tools/fetch-uefi-assets.sh` 下载（支持 `GHPROXY` 与 `gh api` 回退）。`boot-elish.img` 内嵌的 DTB 是 Mu-Silicium 参考 DTB（CSOT 面板）；lgs3137 对 CSOT/BOE 均使用同一 UEFI 镜像，面板差异由 ESP 中 GRUB 加载的 `elish-<变体>.dtb` 决定。**BOE 复用同一 UEFI DTB 尚未在 BOE 实机验证**，首次使用需单独测试。

合体 BOOT 的设备端工具与模块源码位于仓库内 `kShimC4elish/`（fork 自 `lgs3137/kShimC4elish` commit `9511ff5`；也兼容相邻 `../kShimC4elish`）。修改模块后执行 `kShimC4elish/scripts/build_module.sh` 生成 `kShimC4elish/out/module/elish-uefi-boot-{magisk,ksu}-*.zip`，再重新 `image build` 或复制到 `~/.cache/kupfer/images/`。该脚本可独立运行：触摸固件按 `--firmware-dir` / `ELISH_FIRMWARE_DIR` → 本地 kupfer 固件缓存 → 固定 commit 的公开 tarball（自动下载并校验 SHA256 到 `build/firmware/`）顺序获取。

### 单包构建与缓存

```sh
# 同步本地 PKGBUILD 后构建单个包
rsync -a --exclude='.git' ./pkgbuilds/ ~/.cache/kupfer/pkgbuilds/
kupferbootstrap packages build --arch aarch64 --force linux/sm8250
# 产物: ~/.cache/kupfer/packages/aarch64/linux/linux-sm8250-<ver>-aarch64.pkg.tar.xz
```

构建好的包会自动进入本地仓库 `kupfer_local`/对应 repo，下一次 `image build` 会复用。给设备做内核增量更新时，直接把 `linux-sm8250-*.pkg.tar.xz` 推到设备 `pacman -U` 即可（见下文刷机一节）。

### `rootfs/` 覆盖已自动注入

`image build` 会自动查找仓库根目录的 `rootfs/`（当前目录、`/arch4elish` 或 `--rootfs-overlay`），以 `root:root`、保留 xattr/acl 的方式叠加进 `root.img`。因此正常情况下**不需要再手动 loop 挂载注入**。

如只对已有镜像做临时修补，仍可在主机上手动注入（需要 sudo loop mount）：

```sh
IMG_DIR="$HOME/.cache/kupfer/images"
ROOT_IMG="$IMG_DIR/sm8250-xiaomi-elish-csot-fpc-denial-root.img"

sudo mkdir -p /mnt/elish-root
sudo mount -o loop "$ROOT_IMG" /mnt/elish-root
sudo tar --owner=0 --group=0 --numeric-owner --xattrs --acls \
    -C rootfs -cf - . | sudo tar --same-owner --xattrs --acls -xpf - -C /mnt/elish-root
sudo umount /mnt/elish-root
```

说明：

- 覆盖是叠加式的：会新增/替换文件，但不会删除 root.img 里已有的旧文件；需要干净结果时先重新 `image build` 再注入。
- 用 `--owner=0 --group=0 --numeric-owner` 是因为仓库文件属主是普通用户；直接 `cp -a` 会让镜像里出现 uid 1000 的 rootfs 文件，导致服务权限异常。运行时 `elish-qcom-rootfs` 会把 `/var/lib/qcom/...` chown 给 `fastrpc`，不需要在仓库里预置属主。
- 也可以用 `sudo -E env "PATH=$PATH" kupferbootstrap image inspect -s` 进入镜像 chroot 手动检查。
- 仅做快速迭代时，也可以只把 `rootfs/` 打成 tar 推到设备、在设备 Linux 运行时解包；但正式从零构建请走主机自动注入。

<a id="flash"></a>

## 刷机（双系统，不破坏 Android）

UEFI 双系统不再向 `boot_b` 刷 Linux 启动镜像，也不擦 `dtbo_b`。刷机只涉及：

- `...-esp.img`（FAT32，label `ESP`）→ `fastboot flash esp ...-esp.img`
- `...-root.img`（ext4，LABEL=`kupfer_root`）→ `fastboot flash linux ...-root.img`
- `elish-uefi-boot-{magisk,ksu}-v*.zip` → 在 Android 的 Magisk / KernelSU 中安装，由模块在设备上修补当前活动槽的 boot 分区（无需 fastboot 写 `boot_a`/`boot_b`）

> **验证状态（2026-12-26）**：在 CSOT + FPC 设备（内核 `7.3.8-NekoMake-ysarch-20261226`）上实机验证了模块修补当前活动槽 boot、默认 Android 启动、UEFI → GRUB → Linux 启动、Android ↔ UEFI 请求页双向切换、模块卸载逐字节还原，以及设备端 `update-bootimg` 幂等更新。**BOE、Goodix 与 Linux 单系统（`uefi.img` 刷 `boot_b`）未在对应实机验证。**

**不要刷 `full.img` 或 `userdata`**：本仓库不再默认产出 `full.img`，`image flash` 子命令也已移除。双系统只需要 `esp.img` + `root.img` + Android 模块。

### 分区约定

| 分区 | 设备节点（本机示例） | 内容 / 文件系统 | 要求 |
|---|---|---|---|
| `userdata` | `/dev/block/sda34` | Android 数据（原厂分区） | 分区阶段可缩小并清空；刷 Linux 时绝不再碰 |
| `esp` | `/dev/block/sda35` | label `ESP`，FAT32（4096 B 逻辑扇区），挂载到 `/boot` | 至少 260 MiB（FAT32+4K 扇区下限），建议 **320–476 MiB**；`esp.img` 默认 320 MiB，`--esp-size-mb` 最大 476 |
| `linux` | `/dev/block/sda36` | label `kupfer_root`，ext4，根文件系统 | 至少 8 GiB（`root.img` 为 7.62 GiB），建议把剩余空间全给它 |
| 活动槽 `boot_a`/`boot_b` | fastboot 分区名 | 原厂 Android boot + kShim + UEFI 合体镜像（由 Android 模块写入） | 模块安装时自动备份原厂 boot 并修补；不要用 fastboot 手工覆盖 |

`boot_a`/`boot_b` 由 Android 模块管理；正常使用中**不要切换槽位**。**全程只写 `esp`、`linux`，并让模块写当前活动槽 boot；绝不碰 `userdata`（分区完成后）、`super`、`modem`、`persist`、`dtbo_a`、`dtbo_b` 等分区。** 已解锁 bootloader 是前提：模块改写 boot 后 AVB hash 会失配，不要刷 `vbmeta` 或重新锁 bootloader。

> 本机现有布局：`sda34 userdata`（160G）/ `sda35 esp`（476 MiB）/ `sda36 linux`（82G）。如果 `parted -s /dev/block/sda unit GiB print` 已经能看到名为 `esp` 和 `linux` 的分区且容量足够，**直接跳过下面的分区步骤**，从「fastboot 刷入」开始。旧的 A/B 设备已有 `esp`/`linux`，无需重新分区。

### 0. 准备镜像与工具

主机安装 `adb` / `fastboot` / `zstd`：

```sh
sudo pacman -S --needed android-tools zstd
```

从 Release 或本地 `~/.cache/kupfer/images/` 取得全部产物（以 `csot-fpc` 为例，其他面板/指纹变体替换文件名）：

```sh
# 若发布为 zstd 分卷，先合并解压 root.img
cat sm8250-xiaomi-elish-csot-fpc-denial-root.img.zst.part-* \
  | zstd -d > sm8250-xiaomi-elish-csot-fpc-denial-root.img

# 校验全部产物（root.img、esp.img、uefi.img、模块 zip）
sha256sum -c SHA256SUMS
```

确认设备已进入 fastboot 并能被识别：

```sh
fastboot devices
# 应输出序列号 + fastboot
```

### 1. 首次安装：在 recovery 中分区（已有 esp/linux 可跳过）

> **高危操作，先备份全部 Android 数据！** 缩小 `userdata` 会截断其文件系统并**清空 Android 用户数据**，之后必须在 recovery 里执行 **Wipe → Format Data** 重建。只调整 `userdata` 并在尾部空闲空间创建 `esp` + `linux`，不要碰 `boot_a`、`boot_b`、`dtbo_a`、`super`、`modem`、`persist`、`efs` 等 Android 分区。以下流程参考 [Magma-71453/xiaomi-mipad5pro-archlinuxarm](https://github.com/Magma-71453/xiaomi-mipad5pro-archlinuxarm) 的 recovery 分区教程并适配本项目的 FAT32 ESP + ext4 布局。

#### 1.1 临时启动 TWRP / OFRP recovery

推荐用 `fastboot boot` 临时启动 recovery（不刷 recovery 分区）。需要先准备一个适用于 elish 的 TWRP/OFRP 镜像：

```sh
fastboot boot <你的-elish-recovery>.img
```

进入 recovery 后启用 ADB（若已装 recovery 也可在 Android 里开 USB 调试后 `adb reboot recovery`）：

```sh
adb devices
# 应显示 <serial>  recovery
```

#### 1.2 推送静态 aarch64 `parted`

recovery 里通常没有可用的 `parted`，使用 Magma 仓库提供的静态 aarch64 GNU Parted 3.8：

```sh
curl -fsSLO https://raw.githubusercontent.com/Magma-71453/xiaomi-mipad5pro-archlinuxarm/main/parted-arm64
sha256sum parted-arm64
# 必须为：01f78cae475222fd96cf556eaf38b8c4fc7016138cabd2bbd6cf1cf6fca54609
adb push parted-arm64 /tmp/parted
adb shell chmod 755 /tmp/parted
adb shell /tmp/parted --version
# 应显示 parted (GNU parted) 3.8
```

哈希不一致就不要继续。

#### 1.3 查看现有分区表

```sh
adb shell
/tmp/parted -s /dev/block/sda unit GiB print
```

确认 `/dev/block/sda` 是平板内置存储，找到 `userdata` 那一行的**分区号、起点、终点**（本机示例是 34 号，起点 11.0GiB 左右；以下命令里的 `34`、`64.0GiB` 只是示例，必须按你自己的 `print` 结果计算）。如果 recovery 自动挂载了 `data`，先在 recovery 里卸载它；`parted` 报分区正在使用时不要强行继续。

#### 1.4 缩小 userdata 并创建 esp / linux

建议把原 `userdata` 的区间对半分：`new_end = start + (end - start) / 2`，给 Android 留至少一半空间；在腾出的尾部先建 **476 MiB** 的 `esp`（设备实际 `esp` 为 476 MiB；至少 320 MiB 以容纳默认 `esp.img`，且 FAT32 4K 扇区要求 ≥260 MiB），剩余全部给 `linux`（至少 8 GiB）。端点用整 MiB/GiB 对齐（parted 默认 1 MiB 对齐）。

以示例 `userdata` 34 号（11.0GiB–117.0GiB）缩到 `64.0GiB` 为例：

```sh
# 缩小 userdata（会提示确认，按提示输入 Yes；不要加 -s）
/tmp/parted /dev/block/sda unit GiB resizepart 34 64.0GiB

# 创建 esp（476 MiB，类型提示用 fat32）和 linux（剩余全部空间，ext4 类型提示）
/tmp/parted -s /dev/block/sda unit GiB mkpart esp fat32 64.0GiB 64.465GiB
/tmp/parted -s /dev/block/sda unit GiB mkpart linux ext4 64.465GiB 100%
```

`mkpart` 只创建 GPT 分区表项，不格式化分区；真正的 FAT32 `ESP` 和 ext4 `kupfer_root` 文件系统由后面的 `fastboot flash` 直接写入镜像。

#### 1.5 设置 ESP 标记、核对名称与大小

从 `print` 输出确认新建分区号（通常 `esp`=35、`linux`=36，按你实际输出修改）：

```sh
/tmp/parted -s /dev/block/sda unit GiB print
/tmp/parted -s /dev/block/sda set 35 esp on
/tmp/parted -s /dev/block/sda name 35 esp
/tmp/parted -s /dev/block/sda name 36 linux
/tmp/parted -s /dev/block/sda align-check optimal 35
/tmp/parted -s /dev/block/sda align-check optimal 36
/tmp/parted -s /dev/block/sda unit GiB print
```

核对：

- `userdata` 变小了，且剩余空间足够 Android 使用
- 新分区名字严格为 `esp`、`linux`，`esp` 带 `esp` 标记
- `esp` ≥ 260 MiB（建议 320–476 MiB），`linux` ≥ 8 GiB
- 起点/终点都是整 MiB/GiB，`align-check optimal` 通过
- `boot_a`、`dtbo_a`、`super`、`modem`、`persist` 等分区完全没动

#### 1.6 格式化 data 并重启到 fastboot

因为缩小 `userdata` 已经破坏了原文件系统，必须在 recovery 界面执行 **Wipe → Format Data**（输入 `yes` 确认），重建 Android 的 userdata（会清空 Android 数据）。完成后退出 adb shell 并重启到 bootloader：

```sh
exit
adb reboot bootloader
```

### 2. fastboot 刷入 ESP 与 rootfs（Android 双系统）

设备在 fastboot 模式下执行（文件名按你下载的变体替换）：

```sh
# 可选：确认分区容量足够
fastboot getvar partition-size:esp
fastboot getvar partition-size:linux

# 1) 刷 FAT32 ESP（GRUB + Linux Image + 变体 DTB + initramfs）
fastboot flash esp sm8250-xiaomi-elish-csot-fpc-denial-esp.img

# 2) 刷 rootfs（ext4 文件系统镜像）到 linux
fastboot flash linux sm8250-xiaomi-elish-csot-fpc-denial-root.img

fastboot reboot
```

说明：

- 双系统**不向 `boot_a`/`boot_b` 刷任何镜像，也不擦 `dtbo_b`**。活动槽保持原厂 Android（通常是 A 槽）；重启回到 Android 后，再在 Magisk / KernelSU 中安装模块 zip。模块会自动备份当前槽原厂 boot 到 `/data/adb/elish-uefi-boot/boot${SLOT}.img`（附 `.sha256`），重打包为「Android + kShim + UEFI」合体镜像并写回当前槽，回读校验。默认启动 Android，开机菜单 5 秒内可用触摸点击或音量键临时改选。
- `fastboot flash linux root.img` 会把约 7.62 GiB 的 ext4 镜像写入 `linux` 分区，耗时约 2–4 分钟，属正常现象（日志里的 `Invalid sparse file format at header magic` 是 fastboot 对 raw 镜像的正常提示，不是错误）。
- 首次开机 initramfs 会自动检测 `LABEL=kupfer_root`，执行 `e2fsck -fy` 和 `resize2fs` 把根文件系统扩到整个 `linux` 分区（例如 82G），然后启动 systemd/GDM；`/etc/fstab` 通过 `LABEL=ESP` 把 FAT32 ESP 挂到 `/boot`。
- 如果 fastboot 报分区太小，说明 `esp` 小于 260 MiB（FAT32 + 4K 逻辑扇区下限）或 `linux` 小于 7.62 GiB，需要回到第 1 节重新分区；`esp.img` 默认 320 MiB，最大 476 MiB。
- **绝对不要**执行 `fastboot flash userdata ...`、`fastboot flash full ...` 或 `kupferbootstrap image flash full userdata`；本仓库不再产出 `full.img`，`image flash` 子命令也已移除。
- 设备无 RTC，首次进 Linux 后时间可能不对；仓库自带时钟恢复服务，联网后也可 `timedatectl`/NTP 校正。

#### Linux 单系统（可选，未实机验证）

不需要 Android 双系统时，可沿用上游 `lgs3137/xiaomi-elish-linux` 的 B 槽方式：把 `...-uefi.img` 刷到 `boot_b`、`...-esp.img` 刷到 `esp`、`...-root.img` 刷到 `linux`，再 `fastboot set_active b`。此时不使用 Android 模块与请求页。**本仓库的实机验证只覆盖上面的 Android 活动槽模块流程，Linux 单系统路径尚未在设备验证。**

### 3. 旧 A/B 方案原地迁移（保留 `/home/user`）

从旧方案（`boot_b` 放 `aboot.img`、`esp` 为 ext2 `kupfer_boot`、A 槽 Android）迁移到 kShim + UEFI 时，**不需要重刷 `linux` 分区**，已有 `/home/user`、桌面配置和已装包都保留。本机 2026-12-26 的实际迁移顺序如下，建议按同样顺序操作：

1. **备份**：保存当前 `boot_a`、`boot_b` 与原 `esp` 分区（或旧 `boot.img`），并保留新构建的 `esp.img` 作为回滚镜像。
2. **先更新旧 Linux rootfs**（此时设备仍在 Android A 槽，无需先切槽）：旧 rootfs 必须把 `/etc/fstab` 从 `LABEL=kupfer_boot /boot ext2` 改为 `LABEL=ESP /boot vfat rw,noatime 0 0`；部署新的 `/usr/local/bin/elish-next-boot`、新的 `/usr/bin/update-bootimg` 和去掉 `deviceinfo_flash_kernel_on_update` 的 `/etc/kupfer/deviceinfo`。可以在旧 B 槽 Linux 中用新构建的 `base-kupfer`、`boot-android-bootimg-updater`、`device-sm8250-xiaomi-elish-<variant>` 包更新，也可以在 Android root 下离线挂载 `linux` 分区替换这些文件（本机实际采用离线挂载；旧文件备份在 `/tmp/opencode/elish-backup/old-rootfs/`）。
3. **回到 Android 活动槽 A**，执行 `fastboot flash esp ...-esp.img`（只刷 ESP，不碰 `linux`、`boot_a`、`boot_b`）。
4. **安装 Android 模块**：在 Magisk / KernelSU 中安装 `elish-uefi-boot-{magisk,ksu}-v*.zip`。先保持默认 Android 启动，重启确认原厂 Android 正常。
5. **请求 UEFI 测试**：用模块操作按钮 / KernelSU WebUI 写入 `uefi` 请求并重启，确认 UEFI → GRUB → Linux 能启动，SSH/桌面正常；之后可切回 Android。
6. **回滚**：请求 `android` 或卸载模块即可逐字节还原原厂 boot；若 ESP 需要回退，刷回迁移前备份的旧 `esp`。模块备份位于 `/data/adb/elish-uefi-boot/boot${SLOT}.img`，不要删除。

旧 `boot_b` 中的 `aboot.img` 不再使用，正常流程也**不要切换活动槽**；`qbootctl.service` 仅保留为槽位成功标记，不再用于切换系统。

### 4. 后续更新

- **老系统接入签名包仓库**：若已有 Linux 系统还没有 `[elish]`、`elish-keyring`、`elish-update`，在设备上获取 `elish-migrate.sh`（随最新 Release 上传，或从主机 `scp tools/repo/elish-migrate.sh`）后运行 `bash elish-migrate.sh --dry-run` 与 `sudo bash elish-migrate.sh`；脚本会写入 keyring、备份并插入 `[elish]`、降级旧同名音频覆盖包、让组件包接管未跟踪的 rootfs 文件并完成一次完整事务，之后用 `sudo elish-update` 更新。详见 [tools/repo/README.md](../tools/repo/README.md)。
- **只更新内核 / initramfs / dtb（推荐，不丢数据）**：把 `linux-sm8250-*-aarch64.pkg.tar.xz` 推到设备执行 `pacman -U`，pacman hook 会自动 `mkinitcpio` 并运行 `/usr/bin/update-bootimg`，更新 ESP（`/boot`）中的 `Image`、变体 DTB、外部 `EFI/BOOT/grub.cfg`，同时等长修补 `EFI/BOOT/BOOTAA64.EFI` 内嵌的 GRUB 配置；不再重打 `aboot.img` 或刷写 `boot_b`。设备上 `uname -r` 验证版本。该 hook 已在 2026-12-26 实机验证幂等。
- **重刷整个 rootfs**：直接重新执行 `fastboot flash linux ...root.img`（会覆盖整个 Linux 分区，`/home/user` 数据会丢失，先备份）。如只更新 `rootfs/` 覆盖层，可在设备 Linux 运行时用 tar 解包到 `/`（不要覆盖正在运行的关键库后不重启）：

  ```sh
  tar --owner=0 --group=0 --numeric-owner --xattrs --acls -C rootfs -cf /tmp/rootfs-overlay.tar .
  adb push /tmp/rootfs-overlay.tar /tmp/rootfs-overlay.tar
  adb shell 'sudo tar --numeric-owner --xattrs --acls -xpf /tmp/rootfs-overlay.tar -C / && sudo reboot'
  ```

  设备默认 shell 是 fish，复杂远程命令建议 `adb shell 'bash -c "..."'` 或通过 ssh `bash -s`；设备 sudo 密码见你的配置。
- **Android OTA / 系统升级**：OTA 会覆盖活动槽 boot，合体启动失效。升级后重新 root，再重装 `elish-uefi-boot` 模块；ESP 与 `linux` 分区不受影响。模块改写 boot 后 AVB hash 会失配，保持 bootloader 解锁，不要刷 `vbmeta` 或重新锁 bootloader。
- **模块更新 / 卸载**：重新安装模块会保留已有原厂备份并重新生成合体 boot；卸载时若当前槽仍是合体镜像，`uninstall.sh` 调用 `elish-boot-repack restore` 逐字节还原备份，否则跳过并清理旧备份。

`flash.sh` 是早期「整镜像刷 userdata」的脚本，会清空 userdata，**不要**用于双系统方案；`refresh-dualboot.sh` 是旧 A/B 流程的提示脚本，同样不要用于当前流程。

## 双系统切换

双系统通过合体 boot 内的请求页选择下次启动目标，**不切换 A/B 活动槽**。kShim 在 manifest 中预留 2 × 4 KiB 请求页（magic `ELISHREQ` + version + target + generation + flags + CRC32），读取两页并取最高有效 generation；某一页损坏时回退到另一页。Android 与 Linux 都只写其中一页（4 KiB），不重写整个 boot 分区。

优先级：**有效请求页 > 开机菜单触摸/音量键临时选择 > SDAM 上次选择 > manifest 默认项**（首次安装默认 Android）。有效请求页（`android` 或 `uefi`）会**跳过开机菜单**直接启动对应目标；请求写入 `auto` 表示不覆盖默认项，此时才显示菜单。充电启动优先于请求页，跳过菜单直接启动 Android 基镜像以显示 Android 自带充电页面。检测到 recovery 启动时，Recovery 同样优先于请求页、SDAM 路线和菜单：kShim 直接交还原厂内核入口，由 boot ramdisk 依 misc BCB 进入 recovery（本机为 TWRP）。判据为 `/chosen/bootargs` 中的 `bootmonitor.bootmode=recovery` / `androidboot.mode=recovery` / `androidboot.force_normal_boot=0`，以及 elish 实测规则：存在 `androidboot.slot_suffix=` 但没有 `androidboot.force_normal_boot=1`。请求页不会被消费，下次普通启动仍按已保存目标执行。

Android 侧：

- **Magisk**：模块操作按钮显示当前状态，并在 `android` 与 `uefi` 之间切换下次启动目标。
- **KernelSU**：模块自带原生 WebUI（`webroot/index.html`）可查看状态并选择「下次启动 Android / 下次启动 UEFI / Linux / 自动」。
- 开机时 kShim 菜单默认 Android、倒计时 5 秒；倒计时结束前可用触摸点击菜单项直接确认，或音量键选择、电源键确认。模块同时携带 CSOT / BOE 两份 NT36523 触摸固件，运行时按 bootargs 面板选择。关机插电的充电启动会跳过菜单直接启动 Android 基镜像，显示 Android 自带充电页面。

Linux 侧（需 root）：

```sh
sudo elish-next-boot status                  # 查看活动槽、合体镜像与请求页
sudo elish-next-boot request android         # 下次启动 Android
sudo elish-next-boot request uefi            # 下次启动 UEFI / Linux
sudo elish-next-boot request auto            # 取消覆盖，回退菜单默认项
sudo elish-next-boot request uefi --reboot   # 写入后重启
```

- 请求页在重启后仍保留，直到被下一次请求覆盖；设置有效请求页后下次开机会跳过菜单直接进入对应系统，需要菜单时请先 `request auto`。切到 Android 前确保没有未保存数据。
- `elish-next-boot` 访问活动槽 boot 分区需要 root；不带 `--boot` 且以普通用户运行时会直接报错并提示使用 `sudo`，不会误报找不到合体 boot。
- **2026-12-26 晚间实机验证（CSOT+FPC，内核 `7.3.8-NekoMake-ysarch-20261226`）**：默认/无请求与 `auto` 启动 `kshim,diag` 为 `gui=0`（Android 约 43 秒）；Android 模块 CLI 写 `uefi` 后重启约 30 秒 Linux SSH 可用；Linux 端普通用户运行 `elish-next-boot status` 输出 sudo 提示，`sudo elish-next-boot request android --reboot` 后 Android 约 31 秒启动且 `kshim,diag` 为 `gui=-1`（菜单被跳过）。
- `qbootctl set_active a|b` 不再用于切换系统；`qbootctl.service` 仅用于标记当前槽启动成功。
- 设备无 RTC，每次开机时间可能跳回 1972；Linux 侧有 `elish-clock-restore` 自动恢复，进入 Android 后如遇证书/网络异常可手动校时。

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

## 常见构建 / 刷机坑

- **改了 `pkgbuilds/` 不生效**：kupferbootstrap 读 `~/.cache/kupfer/pkgbuilds/`，不是仓库 `pkgbuilds/`；每次改完执行 `rsync -a --exclude='.git' ./pkgbuilds/ ~/.cache/kupfer/pkgbuilds/`，必要时 bump `pkgrel` 或 `packages build --force`。
- **`rootfs/` 没进镜像**：当前 `image build` 会自动探测仓库 `rootfs/` 并叠加进 `root.img`；若在仓库外构建或看到 `rootfs/ overlay not found` 警告，用 `--rootfs-overlay <仓库根目录>` 或 `KUPFER_ARCH4ELISH_ROOT` 指定。旧流程的 `full.img` 已不再产出。
- **`sudo: kupferbootstrap: command not found`**：`sudo` 会重置 PATH；用 `sudo -E env "PATH=$PATH" kupferbootstrap ...`。主机 sudo 密码是主机自己的密码，不是设备用户密码。
- **设备无 RTC**：开机时间回到 1972 会导致 pacman TLS/证书错误；先 `sudo date -s "<UTC 时间>"` 再安装包，Linux 侧有自动时钟恢复服务兜底。
- **sudo faillock 锁死**：SSH 里一条命令串多个 `echo pw | sudo -S` 会让第一个 sudo 吞掉 stdin，后续失败并计入 faillock；每条 ssh 只放一个 sudo，锁了用 `faillock --user user --reset`。
- **Docker 刷新 iptables**：docker 启动/重启会清掉自定义 `FORWARD` 规则，导致 USB 网络共享断流；重新加规则，或改用自定义 chain。
- **libdisplay-info 版本遮蔽**：本地缓存若残留旧 `main/libdisplay-info` 0.2.0（`.so.2`），会遮蔽 ALARM extra 的 0.3.0（`.so.3`），GDM 黑屏崩溃循环；从缓存删除旧目录并用 `repo-remove` 从本地仓库移除（详见 [troubleshooting.md](troubleshooting.md)）。
- **不要刷错镜像/分区**：`esp.img` 刷 `esp`，`root.img` 刷 `linux`；双系统不要向 `boot_a`/`boot_b` 手工刷镜像，活动槽 boot 由 Android 模块维护。`root.img` 可直接 `fastboot flash linux`，首启会自动扩容；`full.img` 已移除，也不要刷 `userdata`。
- **`/boot` 空间不足 / Plymouth 字体膨胀**：现在 `/boot` 是 320 MiB FAT32 ESP，但 `elish-boot-splash` 仍固定 DejaVu 小字体，避免 initramfs 塞入 CJK 大字体（旧 A/B 的 85 MiB `/boot` 与 `aboot.img` 已不再使用），详见 [BOOT-SPLASH.md](../BOOT-SPLASH.md)。
- **设备默认 shell 是 fish**：SSH 远程执行多行脚本用 `ssh user@172.16.42.1 bash -s`，避免 fish 语法差异。
- **rootfs 覆盖文件属主**：仓库文件属主是普通用户，注入镜像/设备时必须 `--owner=0 --group=0 --numeric-owner` 或作为 root 解包；否则 `elish-firstboot`/systemd 服务权限异常。
- **GRUB standalone 忽略外部 `grub.cfg`**：上游 `BOOTAA64.EFI` 是 `grub-mkstandalone` 生成的，内嵌固定大小的 `boot/grub/grub.cfg`；只改 `EFI/BOOT/grub.cfg` 不会生效，启动会报 `/elish-<variant>.dtb not found` 或加载旧配置。`image build` 与设备端 `update-bootimg` 会等长原地替换内嵌 tar 条目（新配置用换行填充），两侧必须保持一致。
- **模块修改 boot 与 AVB / OTA**：安装模块后活动槽 boot 不再是原厂签名镜像，AVB hash 失配属于预期；必须保持 bootloader 解锁，不要刷 `vbmeta` 或重新锁 bootloader。Android OTA 会恢复原厂 boot，之后需重新 root 并重装模块。
- **请求页只写 4 KiB**：不要用 `dd` 整分区覆盖 boot 来切换系统；Android 用模块按钮 / KernelSU WebUI，Linux 用 `elish-next-boot`，它们只更新 manifest 中的一页请求页。若读不到合体镜像，先确认模块已安装且当前槽 boot 未被 OTA 覆盖。有效请求页会跳过菜单直接启动目标，需要菜单时写 `request auto`；`elish-next-boot` 默认路径需要 root（`sudo`），非 root 运行会直接提示而不会误报找不到 boot。
- **ESP 大小与扇区**：ESP 镜像使用 FAT32 + 4096 B 逻辑扇区，下限 260 MiB、上限 476 MiB（设备 `esp` 分区大小），默认 320 MiB；分区小于 260 MiB 时 `mkfs.vfat`/刷机都会失败，需回到分区步骤重建。
- **BOE 面板的 UEFI DTB**：`uefi.img` 内嵌的是 Mu-Silicium 参考 DTB（CSOT），BOE 仍复用该 UEFI DTB、由 GRUB 加载 ESP 中的 BOE 设备 DTB；该组合尚未在 BOE 实机验证，首次使用请先备份并准备回滚。
- **字体/固件缺失不影响能否开机**，但会导致桌面字体回退、传感器/指纹不可用；按“获取设备私有文件”补齐后再构建。

## 致谢与上游依赖

| 项目 | 用途 | 来源 |
|---|---|---|
| [kupferbootstrap](https://gitlab.com/kupfer/kupferbootstrap) | 镜像/包构建框架（本仓 `kupferbootstrap/` 为带 download_file 重试加固的 fork） | kupfer 项目 |
| [postmarketOS sm8250 内核 fork](https://gitlab.postmarketos.org/soc/qualcomm-sm8250/linux) | 内核 7.3.8 基线（叠加本仓库硬件/音频/充电补丁） | postmarketOS SOC |
| [kShimC4elish](https://github.com/lgs3137/kShimC4elish) | kShim 启动菜单与 boot 重打包基础（本仓库使用 [NekoMake/kShimC4elish](https://github.com/NekoMake/kShimC4elish) fork，新增请求页、NT36523 触摸与模块） | lgs3137 / tc1911 |
| [xiaomi-elish-linux](https://github.com/lgs3137/xiaomi-elish-linux) | UEFI BootShim/FD（`boot-elish.img`）与 GRUB `BOOTAA64.EFI` | lgs3137 |
| [xiaomi-elish-firmware](https://github.com/lujianhua/xiaomi-elish-firmware) | NT36523 触摸固件（`nt36523-csot.bin` / `nt36523-boe.bin`）与 hexagonfs 参考 | lujianhua |
| Magma-71453 参考仓库 | 7.3.8 内核源码与 `pmos-sm8250-fork.config` 起点、设备经验（本仓库在其基础上做设备补丁与打包） | [Magma-71453/xiaomi-mipad5pro-archlinuxarm](https://github.com/Magma-71453/xiaomi-mipad5pro-archlinuxarm) |
| [Denial](https://denialwm.github.io)（denialwm/phonewave） | 手机桌面 shell（官方 aarch64 二进制仓库）；震动服务 hapticd 亦出自该组织 | Denial 团队 |
| [qsee-supplicant](https://github.com/wrobelda/qsee-supplicant) | QSEE TEE TA 加载器/listener（wrobelda 的 Goodix 指纹栈组件，本机 FPC 变体复用） | wrobelda |
| [linux-qcom-qseecom-tee](https://github.com/erecz/lin-qcom-qseecom-tee)（0011 补丁参考） | QSEECOM TEE 内核驱动补丁 | 社区（wrobelda/erecz 系） |
| AW8695 haptics 内核驱动 | 主线 `drivers/input/misc/aw8695-haptics.c`，0013 DT 节点直接用其 `awinic,aw8697` compatible | 主线内核 |
| ALARM (Arch Linux ARM) | 用户态包（GNOME/GDM 等） | alarm 项目 |

参考仓库：[Magma-71453/xiaomi-mipad5pro-archlinuxarm](https://github.com/Magma-71453/xiaomi-mipad5pro-archlinuxarm)；UEFI 启动素材上游：[lgs3137/xiaomi-elish-linux](https://github.com/lgs3137/xiaomi-elish-linux)；合体启动上游：[lgs3137/kShimC4elish](https://github.com/lgs3137/kShimC4elish)。
