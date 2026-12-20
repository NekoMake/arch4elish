# 构建、刷机与双系统切换

本文档是 **从零构建并刷入** arch4elish 的完整教程：主机依赖、kupferbootstrap 安装与配置、PKGBUILD 缓存同步、设备私有文件提取、镜像构建、rootfs 覆盖注入、刷机与双系统切换。日常使用请看 [README](../README.md)。

## 目录结构

```
pkgbuilds/            本地 PKGBUILD（kupferbootstrap 用，共 100+ 个）
  linux/sm8250/       内核: postmarketOS sm8250 fork 7.2.0（含 SMB2/SMB5 充电 + SC8551 双泵/PPS + 双 BQ27Z561 电量计）
                      关键: pmos-sm8250-fork.config (来自 Magma-71453 参考仓库)
  main/libdisplay-info/  旧 0.2.0 已移除/禁用（会遮蔽 ALARM 的 0.3.0，见 troubleshooting）
  device/device-sm8250-xiaomi-elish/   设备包（deviceinfo、cmdline、CSOT/BOE × FPC/Goodix 变体）
  device/device-sm8250-common/         公共设备包（UCM、扬声器、传感器等）
  device/elish-boot-splash/            Plymouth 开机动画包
  firmware/sm8250-xiaomi-elish/        elish 固件包（fpcenu.* 需本地放入，其余从 GitHub 下载）
  gnome_mobile/flavour-denial/         桌面 flavour 元包
rootfs/               设备根文件系统覆盖（真相源，改动同时更新这里和设备）
  etc/gdm/custom.conf               AutomaticLoginEnable=False（勿开自动登录！）
  etc/systemd/system/display-manager.service -> gdm.service
  usr/share/wayland-sessions/denial.desktop
  usr/local/bin/elish-*             充电控制 / 时钟 / MAC 地址 / 传感器等本机脚本
  usr/share/qcom/...                Qualcomm hexagonfs 树（不入库，由脚本拉取）
  usr/share/fonts/...               字体（不入库，自行下载）
tools/pull-android-files.sh          从 Android 槽 adb 拉取私有文件到本仓库
setup-greeter.sh.legacy-greetd       旧 greetd+sway+gtkgreet 方案（已废弃，留档）
kupferbootstrap/      kupferbootstrap 源（本仓自带 fork，download_file 有重试加固）
BOOT-SPLASH.md        开机画面（Plymouth elish-splash）构建参数与实现
```

注意：`kupferbootstrap` 实际读取的是 `~/.cache/kupfer/pkgbuilds/`，**不是**本仓库的 `pkgbuilds/`。本地改完 `pkgbuilds/` 后必须手动同步过去（见下文）。

## 从零构建

### 0. 前置条件

- 设备：Xiaomi Pad 5 Pro 12.4（`elish`，Snapdragon 870 / sm8250），已解锁 bootloader，已准备好 A/B 双系统分区（本仓库约定 A 槽 Android，B 槽 Linux；典型布局 `sda34 userdata`、`sda35 esp`、`sda36 linux`）。**分区操作有风险，先备份；刷 Linux 全程不要动 `userdata`、`super`、`modem`、`persist` 等 Android 分区。**
- 构建主机：Linux（推荐 Arch Linux；其他发行版需要 Docker）。至少预留 ~30 GB 磁盘（chroot、ccache、8 GB 级镜像）与足够内存。
- 一台能通过 USB 连接设备的电脑，安装 `adb` / `fastboot`，设备已开启 USB 调试并授权本机。
- 如果设备当前在 Linux 槽，先切回 Android（`qbootctl set_active a` 或从设备内重启），因为私有文件脚本要求设备处于 Android 模式。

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
pkgs_include = ["elish-boot-splash"]
pkgs_exclude = []
hostname = "kupfer"
username = "user"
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
- `password` 是镜像里 `user` 用户的密码（同时供 SSH/sudo 使用）；首次构建请改成你自己的密码，不要沿用示例/公开值。
- `pkgs_include = ["elish-boot-splash"]` 让默认构建带 Plymouth 开机动画；`nosplash` profile 继承 default 但排除该包。详见 [BOOT-SPLASH.md](../BOOT-SPLASH.md)。

可用 `kupferbootstrap config get profiles.default.device` 之类命令确认配置已被解析。

### 4. 初始化 PKGBUILD 缓存并同步本仓库改动

```sh
# 1) 克隆上游 PKGBUILDs 到 ~/.cache/kupfer/pkgbuilds/，并填充 SRCINFO 缓存
kupferbootstrap packages init

# 2) 用本仓库的 pkgbuilds/ 覆盖（同步本地修改/新增包，不删除上游其余包）
rsync -a --exclude='.git' ./pkgbuilds/ ~/.cache/kupfer/pkgbuilds/
```

为什么需要第 2 步：kupferbootstrap 的所有包查找、SRCINFO 解析和 `makepkg` 都在 `~/.cache/kupfer/pkgbuilds/` 中进行；只改仓库里的 `pkgbuilds/` 不会生效。每次修改 `pkgbuilds/`（PKGBUILD、补丁、install 文件等）后都要重新执行 rsync。

- `kupferbootstrap packages update` 会 `git pull` 上游并可能覆盖/冲突本地改动；执行后要重新 rsync 本仓库 `pkgbuilds/`。
- 如果本仓库**删除或改名**了某个包（例如 `main/libdisplay-info` 旧 0.2.0），仅 rsync 不会删除缓存里的旧目录；请手动从 `~/.cache/kupfer/pkgbuilds/` 删除旧 PKGBUILD/包，并用 `repo-remove` 从本地仓库移除旧包，否则旧包会遮蔽 ALARM 版本（GDM 黑屏，见 [troubleshooting.md](troubleshooting.md)）。
- 首次 `image build` 会自动构建缺失/过期的本地包；单独构建某个包用：

  ```sh
  kupferbootstrap packages build --arch aarch64 --force linux/sm8250
  kupferbootstrap packages build --arch aarch64 --force device/elish-boot-splash
  kupferbootstrap packages build --arch aarch64 --force device/device-sm8250-xiaomi-elish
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
tools/pull-android-files.sh --serial 570bfecd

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
# 产物: ~/.cache/kupfer/images/sm8250-xiaomi-elish-csot-fpc-denial-{boot,root,full}.img
```

- 不带 Plymouth 开机动画：`sudo -E env "PATH=$PATH" kupferbootstrap image build nosplash`（产物同名，注意先备份或改名旧镜像）。
- 设备变体名会体现在产物文件名里（如 `...-csot-goodix-...`、`...-boe-fpc-...`）；以下示例以 `csot-fpc` 为准。
- 构建过程：kupferbootstrap 在 Docker chroot 内用 pacman 安装 `device-sm8250-xiaomi-elish-csot-fpc`、`flavour-denial` 及依赖包，生成：
  - `...-boot.img`：ext2 文件系统，LABEL=`kupfer_boot`，根目录含 `Image.gz`、`dtbs/`、`initramfs-linux.img`、`aboot.img`；
  - `...-root.img`：ext4 文件系统，LABEL=`kupfer_root`，约 8 GB（设备端 `mkfs` 会按 82 GB 分区重新建文件系统并扩容）；
  - `...-full.img`：带分区表的整盘镜像（p1=boot，起始 1 MiB；p2=root，起始 100 MiB，设备逻辑扇区 4096）。
- 首次构建耗时较长（要编译内核、libfprint-goodixqsee、qsee-supplicant、本地重打包的 pipewire-pulse/wireplumber/libpulse 等）；后续有 ccache/本地仓库会快很多。

### 单包构建与缓存

```sh
# 同步本地 PKGBUILD 后构建单个包
rsync -a --exclude='.git' ./pkgbuilds/ ~/.cache/kupfer/pkgbuilds/
kupferbootstrap packages build --arch aarch64 --force linux/sm8250
# 产物: ~/.cache/kupfer/packages/aarch64/linux/linux-sm8250-<ver>-aarch64.pkg.tar.xz
```

构建好的包会自动进入本地仓库 `kupfer_local`/对应 repo，下一次 `image build` 会复用。给设备做内核增量更新时，直接把 `linux-sm8250-*.pkg.tar.xz` 推到设备 `pacman -U` 即可（见下文刷机一节）。

### 把 `rootfs/` 覆盖注入镜像（必须手动做）

`rootfs/` 是本仓库的设备根文件系统覆盖真相源，但 **kupferbootstrap 的 `image build` 不会自动把仓库里的 `rootfs/` 拷进镜像**。构建完镜像后必须把 `rootfs/` 注入 `root.img`（以及同步到 `full.img`，如果你要使用整盘镜像），否则镜像里没有 `elish-*` 脚本、GDM 配置、hexagonfs 固件、字体等，桌面/传感器/指纹不会按预期工作。

推荐在主机上注入 `root.img`（需要 sudo 挂载 loop）：

```sh
IMG_DIR="$HOME/.cache/kupfer/images"
ROOT_IMG="$IMG_DIR/sm8250-xiaomi-elish-csot-fpc-denial-root.img"
FULL_IMG="$IMG_DIR/sm8250-xiaomi-elish-csot-fpc-denial-full.img"

sudo mkdir -p /mnt/elish-root
sudo mount -o loop "$ROOT_IMG" /mnt/elish-root
# 以 root:root 身份覆盖写入，保留权限/软链/xattr
sudo tar --owner=0 --group=0 --numeric-owner --xattrs --acls \
    -C rootfs -cf - . | sudo tar --same-owner --xattrs --acls -xpf - -C /mnt/elish-root
sudo umount /mnt/elish-root

# 如果你要使用 full.img（例如 kupferbootstrap image flash / 整盘刷写），把 root.img 同步回 p2（100 MiB 偏移）
sudo dd if="$ROOT_IMG" of="$FULL_IMG" bs=1M seek=100 conv=notrunc status=progress
```

说明：

- 覆盖是叠加式的：会新增/替换文件，但不会删除 root.img 里已有的旧文件；需要干净结果时先重新 `image build` 再注入。
- 用 `--owner=0 --group=0 --numeric-owner` 是因为仓库文件属主是普通用户；直接 `cp -a` 会让镜像里出现 uid 1000 的 rootfs 文件，导致服务权限异常。运行时 `elish-qcom-rootfs` 会把 `/var/lib/qcom/...` chown 给 `fastrpc`，不需要在仓库里预置属主。
- 也可以用 `sudo -E env "PATH=$PATH" kupferbootstrap image inspect -s` 进入镜像 chroot 手动检查，但注入仍以上面的 loop 挂载最直接。
- 仅做快速迭代时，也可以只把 `rootfs/` 打成 tar 推到设备、在 recovery/挂载后的 `linux` 分区里解包（见刷机一节）；但正式从零构建请走主机注入。

<a id="flash"></a>

## 刷机（双系统，不破坏 Android）

> **内核增量更新捷径（2026-12-12 实测）**：把 `linux-sm8250-*-aarch64.pkg.tar.xz` 推到设备
> `pacman -U`，pacman hook 会自动 `mkinitcpio` + **重打 `aboot.img` 并刷写 `boot_b`**，
> 不用走完整 `image build` + fastboot 流程。设备上 `uname -r` 验证新内核版本；内核配置/设备树/initramfs 变化都走这条路。

分区约定（本机已就绪）：`sda34 userdata`（Android 数据，160G）/ `sda35 esp`（`kupfer_boot`，放 `/boot`）/ `sda36 linux`（`kupfer_root`，82G）。`boot_b`、`dtbo_b` 在 A/B 槽所在的另一组 LUN 上，只能通过 fastboot 分区名访问。**全程只写 `boot_b`、`linux`、`esp`，并擦一次 `dtbo_b`；绝不碰 `userdata`、`super`、`modem`、`persist`、`dtbo_a`、`boot_a`。**

### 首次/完整刷写 B 槽 Linux

1. **擦除 `dtbo_b`（必需）**：Android 留在 B 槽的 dtbo overlay 会与主线内核 dtb 冲突，不擦会黑屏/开不了机。只擦 B 槽，不影响 Android A 槽。

   ```sh
   fastboot erase dtbo_b
   ```

2. **刷 `boot_b` 并切到 B 槽**：从构建出的 `boot.img` 里取出 `aboot.img`（它是包含 kernel+dtb+initramfs 的 Android boot image），或使用设备上已有的 `/boot/aboot.img`：

   ```sh
   BOOT_IMG="$HOME/.cache/kupfer/images/sm8250-xiaomi-elish-csot-fpc-denial-boot.img"
   debugfs -R 'dump /aboot.img /tmp/aboot.img' "$BOOT_IMG"
   fastboot flash boot_b /tmp/aboot.img
   fastboot set_active b
   ```

   若 `debugfs` 不可用，也可 `sudo mount -o loop,ro "$BOOT_IMG" /mnt/elish-boot && cp /mnt/elish-boot/aboot.img /tmp/aboot.img && sudo umount /mnt/elish-boot`。

3. **写入 `linux` 根文件系统（不要直接 dd raw 镜像）**：不要直接把 `root.img` dd 到分区——主机 e2fsprogs 1.47 的 `orphan_file` 等特性设备端旧工具不识别，而且分区 82G 比镜像大。正确做法是设备端重新 `mke2fs`，再用 tar 解包 rootfs 内容：

   ```sh
   # 主机：从已注入 rootfs/ 覆盖的 root.img 打包（root.img 是 ext4 文件系统镜像，不是分区表）
   ROOT_IMG="$HOME/.cache/kupfer/images/sm8250-xiaomi-elish-csot-fpc-denial-root.img"
   sudo mkdir -p /mnt/elish-root
   sudo mount -o loop,ro "$ROOT_IMG" /mnt/elish-root
   sudo tar --numeric-owner --xattrs --acls -C /mnt/elish-root -cpf /tmp/rootfs.tar .
   sudo umount /mnt/elish-root

   # 主机：把 tar 推到设备（recovery 下 adb 可用；若设备在 Android 则不能直接写 linux 分区）
   adb push /tmp/rootfs.tar /tmp/rootfs.tar
   ```

   在设备 recovery 的 root shell 中执行：

   ```sh
   # 确认分区节点（不同批次可能不同，先看 ls -l /dev/block/by-name）
   ls -l /dev/block/by-name/linux /dev/block/by-name/esp
   mke2fs -t ext4 -L kupfer_root /dev/block/by-name/linux
   mkdir -p /mnt/linux
   mount /dev/block/by-name/linux /mnt/linux
   tar --numeric-owner --xattrs --acls -xpf /tmp/rootfs.tar -C /mnt/linux
   umount /mnt/linux
   ```

   > 若设备端 recovery 没有 tar，可先在主机把 tar 解到临时目录后用 `adb push` 逐文件推送，或使用设备端 busybox；关键是保留 `--numeric-owner`/root 属主与软链。不要把 `rootfs/` 里的普通用户属主带进设备。

4. **写入 `esp`（`kupfer_boot` 分区，sda35）**：initramfs 会通过 `LABEL=kupfer_root` 找根分区；`kupfer_boot` 分区里放 `boot.img` 的内容（`aboot.img`、`initramfs-linux.img`、`Image.gz`、`dtbs/`）。由于 `boot.img` 是 90 MiB 文件系统而设备 `/boot` 分区约 85 MiB（实际占用约 62 MiB），同样建议 `mke2fs` + tar 解包而不是 dd 整个 boot.img：

   ```sh
   # 主机：把 boot.img 内容打成 tar
   sudo mkdir -p /mnt/elish-boot
   sudo mount -o loop,ro "$BOOT_IMG" /mnt/elish-boot
   sudo tar --numeric-owner -C /mnt/elish-boot -cpf /tmp/boot.tar .
   sudo umount /mnt/elish-boot
   adb push /tmp/boot.tar /tmp/boot.tar
   ```

   设备 recovery 中：

   ```sh
   # esp 分区在部分设备上没有 by-name 别名，使用实际节点（如 /dev/block/sda35）
   ESP_DEV=/dev/block/by-name/esp
   [ -e "$ESP_DEV" ] || ESP_DEV=/dev/block/sda35
   mke2fs -t ext2 -L kupfer_boot "$ESP_DEV"
   mkdir -p /mnt/esp
   mount "$ESP_DEV" /mnt/esp
   tar --numeric-owner -xpf /tmp/boot.tar -C /mnt/esp
   umount /mnt/esp
   ```

   注意：`aboot.img` 同时在 `boot_b` 分区（fastboot 刷入）和 `kupfer_boot` 的 `/boot/aboot.img` 中；内核更新时设备端 `update-bootimg` 会重写 `/boot/aboot.img` 并自动刷 `boot_b`，两者保持一致。

5. **重启进入 Linux**：`fastboot set_active b` 后重启（或 recovery 中 `reboot`）。ABL → `boot_b` → initramfs 通过 `LABEL=kupfer_root` 挂载 `linux` 分区，`kupfer_boot` 分区挂到 `/boot`。

### 仅更新 rootfs 覆盖（设备已能启动时）

如果只是改了 `rootfs/` 里的脚本/配置/字体/固件，不想重刷整个 rootfs：

- 推荐在主机上按上面“把 `rootfs/` 覆盖注入镜像”重新注入 `root.img` 后走完整 rootfs tar 重刷；或
- 在设备 Linux 运行状态下，把 `rootfs/` 打成 root:root 的 tar 推到设备解包到 `/`（覆盖运行中的库/服务可能导致异常，建议解包后重启；不要在 Android 槽解包）：

  ```sh
  tar --owner=0 --group=0 --numeric-owner --xattrs --acls -C rootfs -cf /tmp/rootfs-overlay.tar .
  adb push /tmp/rootfs-overlay.tar /tmp/rootfs-overlay.tar
  adb shell 'sudo tar --numeric-owner --xattrs --acls -xpf /tmp/rootfs-overlay.tar -C / && sudo reboot'
  ```

  设备默认 shell 是 fish，复杂远程命令建议 `adb shell 'bash -c "..."'` 或通过 ssh `bash -s`；设备 sudo 密码见你的配置。更安全的方式是进 recovery 挂载 `linux` 分区后解包。

辅助脚本：`refresh-dualboot.sh`（分步交互式重刷 B 槽的提示清单）。
`flash.sh` 是早期「整镜像刷 userdata」的脚本，会清空 userdata，**不要**用于双系统方案。`kupferbootstrap image flash full userdata` 同理只适合单系统整盘刷写，双系统不要用。

## 双系统切换

```sh
qbootctl set_active a   # → Android（Linux 内执行，下次重启进 A 槽）
qbootctl set_active b   # → Linux
```

- 切到 Android 前确保没有未保存数据；A 槽 Android 系统/数据完全未被修改。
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
- **`rootfs/` 没进镜像**：`image build` 不会自动复制 `rootfs/`，必须按“把 `rootfs/` 覆盖注入镜像”挂载 `root.img` 注入，并把 `root.img` 同步到 `full.img`（若用 full.img）。
- **`sudo: kupferbootstrap: command not found`**：`sudo` 会重置 PATH；用 `sudo -E env "PATH=$PATH" kupferbootstrap ...`。主机 sudo 密码不是 `123456`（那是设备端默认/配置密码，按你实际配置）。
- **设备无 RTC**：开机时间回到 1972 会导致 pacman TLS/证书错误；先 `sudo date -s "<UTC 时间>"` 再安装包，Linux 侧有自动时钟恢复服务兜底。
- **sudo faillock 锁死**：SSH 里一条命令串多个 `echo pw | sudo -S` 会让第一个 sudo 吞掉 stdin，后续失败并计入 faillock；每条 ssh 只放一个 sudo，锁了用 `faillock --user user --reset`。
- **Docker 刷新 iptables**：docker 启动/重启会清掉自定义 `FORWARD` 规则，导致 USB 网络共享断流；重新加规则，或改用自定义 chain。
- **libdisplay-info 版本遮蔽**：本地缓存若残留旧 `main/libdisplay-info` 0.2.0（`.so.2`），会遮蔽 ALARM extra 的 0.3.0（`.so.3`），GDM 黑屏崩溃循环；从缓存删除旧目录并用 `repo-remove` 从本地仓库移除（详见 [troubleshooting.md](troubleshooting.md)）。
- **不要直接 dd `root.img` 到 `linux` 分区**：主机 e2fsprogs 1.47 的 `orphan_file` 等特性设备端旧工具不识别；设备端 `mke2fs -t ext4 -L kupfer_root` 后 tar 解包。
- **`/boot` 空间不足**：initramfs 会因字体变大；本仓库 `elish-boot-splash` 已固定 DejaVu 小字体（默认 splash 的 aboot ~31.6 MB、initramfs ~18 MB），不要改回未指定字体的主题，详见 [BOOT-SPLASH.md](../BOOT-SPLASH.md)。
- **设备默认 shell 是 fish**：SSH 远程执行多行脚本用 `ssh user@172.16.42.1 bash -s`，避免 fish 语法差异。
- **rootfs 覆盖文件属主**：仓库文件属主是普通用户，注入镜像/设备时必须 `--owner=0 --group=0 --numeric-owner` 或作为 root 解包；否则 `elish-firstboot`/systemd 服务权限异常。
- **字体/固件缺失不影响能否开机**，但会导致桌面字体回退、传感器/指纹不可用；按“获取设备私有文件”补齐后再构建。

## 致谢与上游依赖

| 项目 | 用途 | 来源 |
|---|---|---|
| [kupferbootstrap](https://gitlab.com/kupfer/kupferbootstrap) | 镜像/包构建框架（本仓 `kupferbootstrap/` 为带 download_file 重试加固的 fork） | kupfer 项目 |
| [postmarketOS sm8250 内核 fork](https://gitlab.postmarketos.org/soc/qualcomm-sm8250/linux) | 内核 7.2.0 基线（叠加本仓库硬件/音频/充电补丁） | postmarketOS SOC |
| Magma-71453 参考仓库 | `pmos-sm8250-fork.config` 内核配置起点 | 社区 |
| [Denial](https://denialwm.github.io)（denialwm/phonewave） | 手机桌面 shell（官方 aarch64 二进制仓库）；震动服务 hapticd 亦出自该组织 | Denial 团队 |
| [qsee-supplicant](https://github.com/wrobelda/qsee-supplicant) | QSEE TEE TA 加载器/listener（wrobelda 的 Goodix 指纹栈组件，本机 FPC 变体复用） | wrobelda |
| [linux-qcom-qseecom-tee](https://github.com/erecz/lin-qcom-qseecom-tee)（0011 补丁参考） | QSEECOM TEE 内核驱动补丁 | 社区（wrobelda/erecz 系） |
| AW8695 haptics 内核驱动 | 主线 `drivers/input/misc/aw8695-haptics.c`，0013 DT 节点直接用其 `awinic,aw8697` compatible | 主线内核 |
| ALARM (Arch Linux ARM) | 用户态包（GNOME/GDM 等） | alarm 项目 |

参考仓库：[Magma-71453/xiaomi-mipad5pro-archlinuxarm](https://github.com/Magma-71453/xiaomi-mipad5pro-archlinuxarm)
（本地克隆: `~/elish-reference`，AGENTS.md 是高质量操作手册，bug.md 记录了全部设备坑）
