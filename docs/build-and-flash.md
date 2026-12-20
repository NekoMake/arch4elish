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

- 设备：Xiaomi Pad 5 Pro 12.4（`elish`，Snapdragon 870 / sm8250），已解锁 bootloader，已解锁 bootloader。首次安装需在 recovery 中缩小 `userdata` 并创建 `esp`/`linux` 分区（见[刷机 › 分区教程](#flash)）；已有 `esp`/`linux` 可直接 fastboot 刷入。**分区操作有风险，先备份；刷 Linux 全程不要动 `userdata`、`super`、`modem`、`persist` 等 Android 分区。**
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
  - `...-root.img`：ext4 文件系统，LABEL=`kupfer_root`，约 7.62 GiB，可直接 `fastboot flash linux`（首启 initramfs 的 `rootfsresize` 自动扩到整个 `linux` 分区）；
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
- 仅做快速迭代时，也可以只把 `rootfs/` 打成 tar 推到设备、在设备 Linux 运行时解包（见刷机一节）；但正式从零构建请走主机注入。

<a id="flash"></a>

## 刷机（双系统，不破坏 Android）

Release 提供的 `boot.img` 和 `root.img` 都是可直接 fastboot 写入的**文件系统镜像**：

- `boot.img`（ext2，LABEL=`kupfer_boot`）→ `fastboot flash esp boot.img`
- `root.img`（ext4，LABEL=`kupfer_root`）→ `fastboot flash linux root.img`
- `aboot.img`（从 `boot.img` 中取出，含 kernel + dtb + initramfs）→ `fastboot flash boot_b aboot.img`
- `dtbo_b` 只需擦除一次：`fastboot erase dtbo_b`

> **已在实机验证**：2026-12-19/20 两次完整刷写均直接使用 `fastboot flash esp boot.img`、`fastboot flash linux root.img`、`fastboot flash boot_b aboot.img`、`fastboot erase dtbo_b`，一次启动成功。首次开机时 initramfs 的 `rootfsresize` hook 会执行 `e2fsck -fy` + `resize2fs`，把 7.62 GiB 的 `root.img` 文件系统自动扩到整个 `linux` 分区。

**不要刷 `full.img`**：整盘 `full.img` 是单系统用途，刷到 `userdata` 会清空 Android 数据。双系统只需要 `boot.img` + `root.img`。

### 分区约定

| 分区 | 设备节点（本机示例） | 内容 / 文件系统 | 要求 |
|---|---|---|---|
| `userdata` | `/dev/block/sda34` | Android 数据（原厂分区） | 分区阶段可缩小并清空；刷 Linux 时绝不再碰 |
| `esp` | `/dev/block/sda35` | `kupfer_boot`，ext2，挂载到 `/boot` | 至少 90 MiB（`boot.img` 大小），建议 **512 MiB** |
| `linux` | `/dev/block/sda36` | `kupfer_root`，ext4，根文件系统 | 至少 8 GiB（`root.img` 为 7.62 GiB），建议把剩余空间全给它 |
| `boot_b` | fastboot 分区名 | Linux 启动镜像 `aboot.img` | 只写 B 槽 |
| `dtbo_b` | fastboot 分区名 | Android 残留 dtbo overlay | 必须擦除，只擦 B 槽 |

`boot_b`、`dtbo_b` 在 A/B 槽所在的另一组 LUN 上，只能通过 fastboot 分区名访问。**全程只写 `boot_b`、`esp`、`linux`，并擦一次 `dtbo_b`；绝不碰 `userdata`（分区完成后）、`super`、`modem`、`persist`、`dtbo_a`、`boot_a`。**

> 本机现有布局：`sda34 userdata`（160G）/ `sda35 esp` / `sda36 linux`（82G）。如果 `parted -s /dev/block/sda unit GiB print` 已经能看到名为 `esp` 和 `linux` 的分区且容量足够，**直接跳过下面的分区步骤**，从「fastboot 刷入」开始。

### 0. 准备镜像与工具

主机安装 `adb` / `fastboot` / `zstd` / `debugfs`（`e2fsprogs`）：

```sh
sudo pacman -S --needed android-tools zstd e2fsprogs
```

从 Release 下载资源后校验并解压 rootfs（以 `csot-fpc` 为例，其他面板/指纹变体替换文件名）：

```sh
# 合并 zstd 分卷并解压出 root.img
cat sm8250-xiaomi-elish-csot-fpc-denial-root.img.zst.part-* \
  | zstd -d > sm8250-xiaomi-elish-csot-fpc-denial-root.img

# 校验 root.img、分卷、boot.img
sha256sum -c SHA256SUMS

# 从 boot.img 中取出 aboot.img（debugfs 直接读镜像文件，不需要 root）
debugfs -R 'dump /aboot.img /tmp/aboot.img' \
  sm8250-xiaomi-elish-csot-fpc-denial-boot.img
ls -lh /tmp/aboot.img
```

确认设备已进入 fastboot 并能被识别：

```sh
fastboot devices
# 应输出序列号 + fastboot
```

### 1. 首次安装：在 recovery 中分区（已有 esp/linux 可跳过）

> **高危操作，先备份全部 Android 数据！** 缩小 `userdata` 会截断其文件系统并**清空 Android 用户数据**，之后必须在 recovery 里执行 **Wipe → Format Data** 重建。只调整 `userdata` 并在尾部空闲空间创建 `esp` + `linux`，不要碰 `boot_a`、`dtbo_a`、`super`、`modem`、`persist`、`efs` 等 Android 分区。以下流程参考 [Magma-71453/xiaomi-mipad5pro-archlinuxarm](https://github.com/Magma-71453/xiaomi-mipad5pro-archlinuxarm) 的 recovery 分区教程并适配本项目的 ext2/ext4 布局。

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

建议把原 `userdata` 的区间对半分：`new_end = start + (end - start) / 2`，给 Android 留至少一半空间；在腾出的尾部先建 512 MiB 的 `esp`，剩余全部给 `linux`（至少 8 GiB）。端点用整 MiB/GiB 对齐（parted 默认 1 MiB 对齐）。

以示例 `userdata` 34 号（11.0GiB–117.0GiB）缩到 `64.0GiB` 为例：

```sh
# 缩小 userdata（会提示确认，按提示输入 Yes；不要加 -s）
/tmp/parted /dev/block/sda unit GiB resizepart 34 64.0GiB

# 创建 esp（512 MiB，ext2 类型提示）和 linux（剩余全部空间，ext4 类型提示）
/tmp/parted -s /dev/block/sda unit GiB mkpart esp ext2 64.0GiB 64.5GiB
/tmp/parted -s /dev/block/sda unit GiB mkpart linux ext4 64.5GiB 100%
```

`mkpart` 只创建 GPT 分区表项，不格式化分区；真正的 ext2 `kupfer_boot` 和 ext4 `kupfer_root` 文件系统由后面的 `fastboot flash` 直接写入镜像。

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
- `esp` ≥ 90 MiB（建议 512 MiB），`linux` ≥ 8 GiB
- 起点/终点都是整 MiB/GiB，`align-check optimal` 通过
- `boot_a`、`dtbo_a`、`super`、`modem`、`persist` 等分区完全没动

#### 1.6 格式化 data 并重启到 fastboot

因为缩小 `userdata` 已经破坏了原文件系统，必须在 recovery 界面执行 **Wipe → Format Data**（输入 `yes` 确认），重建 Android 的 userdata（会清空 Android 数据）。完成后退出 adb shell 并重启到 bootloader：

```sh
exit
adb reboot bootloader
```

### 2. fastboot 刷入（直接写镜像）

设备在 fastboot 模式下执行（文件名按你下载的变体替换）：

```sh
# 可选：确认分区容量足够
fastboot getvar partition-size:esp
fastboot getvar partition-size:linux

# 1) 擦除 B 槽 dtbo（必须；只擦 B 槽，不影响 Android A 槽）
fastboot erase dtbo_b

# 2) 刷 Linux 启动镜像到 boot_b
fastboot flash boot_b /tmp/aboot.img

# 3) 刷 boot 分区（ext2 文件系统镜像）到 esp
fastboot flash esp sm8250-xiaomi-elish-csot-fpc-denial-boot.img

# 4) 刷 rootfs（ext4 文件系统镜像）到 linux
fastboot flash linux sm8250-xiaomi-elish-csot-fpc-denial-root.img

# 5) 切到 B 槽并重启
fastboot set_active b
fastboot reboot
```

说明：

- `fastboot flash linux root.img` 会把约 7.62 GiB 的 ext4 镜像写入 `linux` 分区，耗时约 2–4 分钟，属正常现象（日志里的 `Invalid sparse file format at header magic` 是 fastboot 对 raw 镜像的正常提示，不是错误）。
- 首次开机 initramfs 会自动检测 `LABEL=kupfer_root`，执行 `e2fsck -fy` 和 `resize2fs` 把根文件系统扩到整个 `linux` 分区（例如 82G），然后启动 systemd/GDM。
- 如果 fastboot 报分区太小，说明 `esp` 小于 90 MiB 或 `linux` 小于 7.62 GiB，需要回到第 1 节重新分区。
- **绝对不要**执行 `fastboot flash userdata ...`、`fastboot flash full ...` 或 `kupferbootstrap image flash full userdata`；`full.img` 是单系统整盘镜像，会清空 Android。
- 设备无 RTC，首次进 Linux 后时间可能不对；仓库自带时钟恢复服务，联网后也可 `timedatectl`/NTP 校正。

### 3. 后续更新

- **只更新内核 / initramfs / dtb（推荐，不丢数据）**：把 `linux-sm8250-*-aarch64.pkg.tar.xz` 推到设备执行 `pacman -U`，pacman hook 会自动 `mkinitcpio` + 重打 `aboot.img` 并刷写 `boot_b`。设备上 `uname -r` 验证版本。
- **重刷整个 rootfs**：直接重新执行 `fastboot flash linux ...root.img`（会覆盖整个 Linux 分区，`/home/user` 数据会丢失，先备份）。如只更新 `rootfs/` 覆盖层，可在设备 Linux 运行时用 tar 解包到 `/`（不要覆盖正在运行的关键库后不重启）：

  ```sh
  tar --owner=0 --group=0 --numeric-owner --xattrs --acls -C rootfs -cf /tmp/rootfs-overlay.tar .
  adb push /tmp/rootfs-overlay.tar /tmp/rootfs-overlay.tar
  adb shell 'sudo tar --numeric-owner --xattrs --acls -xpf /tmp/rootfs-overlay.tar -C / && sudo reboot'
  ```

  设备默认 shell 是 fish，复杂远程命令建议 `adb shell 'bash -c "..."'` 或通过 ssh `bash -s`；设备 sudo 密码见你的配置。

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
- **不要刷错镜像/分区**：`boot.img` 刷 `esp`，`root.img` 刷 `linux`，`aboot.img` 刷 `boot_b`；`full.img` 是单系统整盘镜像，双系统不要刷 `userdata`。`root.img` 可直接 `fastboot flash linux`，首启会自动扩容。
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
