# AGENTS.md — arch4elish 操作手册

## 1. 项目定位与架构

`arch4elish` 让 **Xiaomi Pad 5 Pro 12.4（`elish`，Snapdragon 870 / SM8250）**
在不动 Android 的前提下运行 **Arch Linux ARM aarch64 + Denial 桌面**。
设备使用 A/B 双系统：**A 槽保持原厂 Android，B 槽运行 Arch Linux**。

- 构建框架：仓库自带 `kupferbootstrap/` fork（上游为
  `gitlab.com/kupfer/kupferbootstrap`），配合 `pkgbuilds/` 中的本地 PKGBUILD。
- 内核：postmarketOS `sm8250` fork（`pkgbuilds/linux/sm8250/`，当前 PKGBUILD 基线
  **7.3.8**，补丁 `0001`–`0038`）。README/TODO 中 `7.2.0-*` 与旧补丁编号是历史
  实机记录，判断当前状态以 `git status`、PKGBUILD 和 `rootfs/` 为准。
- 桌面：**GDM（Wayland）+ Denial**，`flavour-denial` 使用 stock
  `gnome-shell` / `mutter` 51.x 与 Denial；登录后进入 `denial.desktop`。
- 设备变体：屏幕 **CSOT / BOE** × 指纹 **FPC / Goodix**，共四种设备包组合；
  选错面板会黑屏，选错指纹会不可用。

启动链：

```text
boot_b      aboot.img（kernel Image.gz + dtb + initramfs；fastboot flash boot_b）
   │        deviceinfo_flash_kernel_on_update=true；内核包安装 hook 会自动重打并刷写
   ▼
esp         ext2，LABEL=kupfer_boot，挂载 /boot（boot.img；建议 ≥512 MiB）
   │        Image.gz / dtbs/qcom/*.dtb / initramfs-linux.img / aboot.img
   ▼
mkinitcpio  firmwaresearchpath → udev → rootfsdetect → rootfsresize → fsck → switch_root
   │        按 LABEL=kupfer_root 找根分区；首启 e2fsck -fy + resize2fs 扩到整个 linux 分区
   ▼
linux       ext4，LABEL=kupfer_root（root.img，约 7.62 GiB 起）
   │        systemd → GDM（Wayland，AutomaticLoginEnable=False）→ Denial 会话
```

已实机验收的能力与未完成项见 [README.md](README.md) 与 [TODO.md](TODO.md)；
硬件/桌面细节见 `docs/hardware.md`、`docs/desktop.md`、`BOOT-SPLASH.md`。
**历史记录不等于当前构建的验收**：涉及新镜像、新内核或新变体时必须重新实测。

## 2. 硬性约束

1. **只写 B 槽的 `boot_b`、`esp`、`linux`，`dtbo_b` 只擦一次。** 首次安装的
   recovery 分区会缩小并清空 `userdata`，必须先备份并由用户明确确认；分区完成后
   刷 Linux 绝不再碰 `userdata`、`super`、`modem`、`persist`、`efs`、`boot_a`、
   `dtbo_a` 等 Android 分区。**禁止** `fastboot flash userdata`、刷整盘 `full.img`
   或 `kupferbootstrap image flash full userdata`；仓库根目录的 `flash.sh` 是早期
   清空 `userdata` 的旧脚本，不得用于双系统方案。
2. **`dtbo_b` 必须擦除，但必须显式确认。** 只在用户授权后执行
   `fastboot erase dtbo_b`；只擦 B 槽。不要写 `dtbo_a`。
3. **未经授权不得接触设备、切换活动槽或重启。** 不猜设备地址；需要设备时使用
   用户提供的连接方式（`DEV_HOST` 或已配置的 adb/USB 网络），并先说明要执行的
   命令。`qbootctl set_active a|b` 和 `fastboot set_active` 都需要单独授权。
4. **绝不为了维护已有设备而重刷整个 rootfs。** 仓库是真相源；获批后只同步受影响的
   文件/包（`pacman -U`、rootfs tar 覆盖、或 `rootfs/` 注入新镜像），核对内容、
   权限、属主和实际运行版本，再重启相关服务。完整刷 `root.img` 会清空 `/home/user`，
   只用于首次安装或用户明确要求。内核/initramfs 更新优先 `pacman -U
   linux-sm8250-*.pkg.tar.xz`，由 hook 自动重建 initramfs 并刷新 `boot_b`。
5. **`rootfs/` 是设备根文件系统的真相源，设备上的 `/etc` 是副本。**
   `kupferbootstrap image build` 不会自动注入 `rootfs/`，必须手动注入 `root.img`
   （以及同步到 `full.img`，如果使用整盘镜像）或在设备端解包。改配置时同时覆盖
   仓库源和实际部署路径；只改设备不算完成。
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
   不要随意替换；新增/升级二进制必须先与用户确认来源并记录在文档中。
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

## 3. 目录、真相源与私有文件

| 路径 | 用途 |
|---|---|
| `pkgbuilds/` | 本地 PKGBUILD（内核、设备包、固件包、flavour、本地重打包的 pipewire/wireplumber/libpulse 等） |
| `pkgbuilds/linux/sm8250/` | 内核 PKGBUILD、`pmos-sm8250-fork.config`、`extra_config`、补丁 `0001`–`0038`、mkinitcpio hooks/preset |
| `pkgbuilds/device/device-sm8250-xiaomi-elish/` | 四种设备变体包（`csot/boe` × `fpc/goodix`）、deviceinfo、udev 规则、cmdline |
| `pkgbuilds/device/device-sm8250-common/` | UCM、`elish-speaker` 校准服务、LADSPA 压缩器、公共 mkinitcpio 配置 |
| `pkgbuilds/device/elish-boot-splash/` | Plymouth `elish-splash` 主题与 hook |
| `pkgbuilds/firmware/sm8250-xiaomi-elish/` | 固件包；`fpcenu.*` 不随仓库分发，需从本机 Android 槽提取 |
| `pkgbuilds/gnome_mobile/flavour-denial/` | Denial 桌面 flavour（GDM/stock gnome-shell/mutter、vulkan-freedreno、终端栈、libcamera） |
| `rootfs/` | 设备根文件系统覆盖真相源（脚本、systemd、UCM、polkit、udev、dotfiles、ICC/LUT 等） |
| `tools/pull-android-files.sh` | 从 Android 槽拉取私有文件（`fpcenu` TA、hexagonfs 树、可选固件探测） |
| `tools/audio/` | 音频包同步与实机验证脚本（`sync-package.py`、`verify-playback.sh` 等） |
| `tools/fingerprint/` | FPC QSEE 探针、客户端与 mock 测试 |
| `kupferbootstrap/` | 本仓库自带的 kupferbootstrap fork（`download_file` 重试加固） |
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

## 4. 构建链

主机需 Docker、Python、`adb`/`fastboot`、`rsync`、`sudo`（loop 挂载与 `mkfs`）。
本仓库默认 `[wrapper] type = "docker"`。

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

### 常用命令

```sh
# 单包构建（先 rsync 缓存）
kupferbootstrap packages build --arch aarch64 --force linux/sm8250
kupferbootstrap packages build --arch aarch64 --force device/device-sm8250-common
kupferbootstrap packages build --arch aarch64 --force device/device-sm8250-xiaomi-elish
kupferbootstrap packages build --arch aarch64 --force device/elish-boot-splash

# 完整镜像（sudo -E 保留 PATH）
sudo -E env "PATH=$PATH" kupferbootstrap image build
sudo -E env "PATH=$PATH" kupferbootstrap image build nosplash
```

产物在 `~/.cache/kupfer/images/`：
`sm8250-xiaomi-elish-<variant>-denial-{boot,root,full}.img`。
- `boot.img`：ext2，`LABEL=kupfer_boot`，含 `Image.gz`、`dtbs/`、`initramfs-linux.img`、`aboot.img`。
- `root.img`：ext4，`LABEL=kupfer_root`，首启由 `rootfsresize` hook 扩容。
- `full.img`：带分区表的单系统整盘镜像（p1=boot @1MiB，p2=root @100MiB）；
  **双系统不要刷 `full.img`**。

### 注入 `rootfs/` 覆盖（必须手动）

```sh
IMG_DIR="$HOME/.cache/kupfer/images"
ROOT_IMG="$IMG_DIR/sm8250-xiaomi-elish-csot-fpc-denial-root.img"
FULL_IMG="$IMG_DIR/sm8250-xiaomi-elish-csot-fpc-denial-full.img"

sudo mkdir -p /mnt/elish-root
sudo mount -o loop "$ROOT_IMG" /mnt/elish-root
sudo tar --owner=0 --group=0 --numeric-owner --xattrs --acls \
    -C rootfs -cf - . | sudo tar --same-owner --xattrs --acls -xpf - -C /mnt/elish-root
sudo umount /mnt/elish-root

# 仅当需要 full.img 时同步 p2（100 MiB 偏移）
sudo dd if="$ROOT_IMG" of="$FULL_IMG" bs=1M seek=100 conv=notrunc status=progress
```

覆盖是叠加式，不会删除镜像里已有旧文件；需要干净结果时重新 `image build`。
也可以把 `rootfs/` 打成 tar 在设备 Linux 上以 root 解包（保留属主/xattr/acl），
但正式构建以主机注入为准。

### 刷机（仅在授权后执行）

```sh
debugfs -R 'dump /aboot.img /tmp/aboot.img' <...-boot.img>
fastboot erase dtbo_b
fastboot flash boot_b /tmp/aboot.img
fastboot flash esp <...-boot.img>
fastboot flash linux <...-root.img>
fastboot set_active b
fastboot reboot
```

详细分区教程与注意事项见 [docs/build-and-flash.md](docs/build-and-flash.md)。
Release 资源通常为 `root.img.zst.part-*`、`boot.img`、`SHA256SUMS`；先校验再刷。

## 5. 桌面、音频与硬件约定

| 区域 | 约定与真相源 |
|---|---|
| GDM | `rootfs/etc/gdm/custom.conf` 必须保持 `AutomaticLoginEnable=False`（自动登录会跳过登录页）；`display-manager.service -> gdm.service`；`denial.desktop` 在 `/usr/share/wayland-sessions/` |
| Denial | `rootfs/etc/denial/outputs.conf` 固定 `transform=DSI-1,270`（90 方向相反）；`flavour-denial` 必须依赖 `vulkan-freedreno`，缺它时 Stagecraft 回退 GLES 会丢文字/图标；首启默认设置由 `elish-firstboot` 从 `rootfs/usr/share/kupfer-firstboot/denial-settings.json` 播种（电源键只熄屏等），不要直接改用户 home 作为真相源 |
| 终端/字体 | kitty + fish（默认 shell）、starship/zoxide/eza/bat；dotfiles 真相源 `rootfs/usr/share/elish/dotfiles/`，由 `elish-firstboot` 按文件部署；回退字体 `noto-fonts*`/`ttf-dejavu` 不可删；JetBrains Maple Mono 为私有文件 |
| 传感器/旋转 | SLPI DSP → `hexagonrpcd`（FastRPC）→ `libssc` → `iio-sensor-proxy` → `deniald`；`elish-qcom-rootfs` 先从 `/persist` 覆盖本机校准 registry 再启动 `hexagonrpcd-sdsp`；Denial 0.7.4+ 原生消费 `net.hadess.SensorProxy`，不要再部署旧的 `denial-iio-bridge` |
| 音频 | UCM 与内核 `0001`/`0020`/`0021` 补丁是一个契约；8 颗 CS35L41 由 `elish-speaker` 服务加载出厂校准；LADSPA 压缩器只挂真实 Speaker sink；`PLAYBACK_DIGITAL_VOLUME=800` 与分段音量映射已实机验证，`815` 风险高，不要随意提高增益/移除压缩器（B-036 保护）；麦克风强制 S16LE 的 WirePlumber 规则只作用于 Mic source；听音/录音验收必须重新做，历史声学数据不继承 |
| 充电 | 内核 `0013`–`0016`（SMB5/SC8551、安全限制、debugfs 控制、旁路、双 BQ27Z561 瞬时电流）配合 `rootfs/usr/local/bin/elish-charge-control` 后端 + D-Bus `org.elish.ChargeControl` + GTK 应用；禁止用户态直写充电寄存器；旧 `elish-fastcharge` 已移除；插着充电器启动可能停在非 PD 5V，需重插，不是缺陷 |
| 时钟 | 设备无 RTC：`elish-clock-restore.service` + `elish-clock-save.timer`（每 10min + 关机保存）+ `timesyncd` NTP；设备时间回到 1972 会导致 pacman TLS 失败，先校时再装包 |
| Wi-Fi / 蓝牙 | QCA6390 报全零 MAC：`elish-mac-address` 从设备身份派生本机管理地址，`wlp-mac.service` 在 NetworkManager 前写 WLAN MAC，`elish-bt-mac.service` 在 bluetooth 后写 mgmt 地址；地址绝不硬编码，只装 service 不装脚本会导致 203/EXEC |
| 指纹 | FPC（Truly，本机已验证录入/识别）与 Goodix（待对应实机验收）共用 `libfprint-goodixqsee`/`qsee-supplicant`，但设备包与 DTB 互斥；FPC 用 `...-{csot,boe}-fpc` 变体、L4C 1.8V、`fpcenu` TA；Goodix 用原节点与 `gfenu`；`gdm-fingerprint` PAM 栈单独存在，不得合并进 `gdm-password`；`tools/fingerprint` 的数据库导出/回灌预检门禁不得绕过 |
| 显示色彩/HDR/CABC | `rootfs/usr/local/bin/elish-display-color`（+ GTK 应用与 user service）、`elish-hdr`、`rootfs/usr/share/color/icc/elish/`；内核补丁 `0005`–`0007`、`0028`–`0030`、`0033` 与 `rootfs/etc/udev/rules.d/82-elish-panel-cabc.rules`、`50-elish-colord.rules` 配套；改面板补丁/ICC 后必须按 CSOT/BOE 分别验证 |
| 开机画面 | `pkgbuilds/device/elish-boot-splash/` + `profiles.default`；主题必须固定 `DejaVu Sans 12` / `DejaVu Sans Mono 12`，否则 initramfs 塞入 CJK 大字体会撑爆 85 MiB 的 `/boot`；`/etc/mkinitcpio.conf.d/` 不是 kupfer 路径，正确位置是 `/etc/kupfer/mkinitcpio.conf.d/` |
| 震动 | 本机没有物理震动马达，PM8150B haptics 软件链路已结案，不再继续适配 |

## 6. 验证与交付

**主机侧最低检查：**

```sh
# 音频包与 rootfs 同步
python3 tools/audio/sync-package.py --check

# 修改过的 shell / Python 脚本
bash -n <script.sh>
shellcheck <script.sh>          # 若主机已安装
python3 -m py_compile <script.py>

# PKGBUILD 校验和与构建（先 rsync 缓存）
rsync -a --exclude='.git' ./pkgbuilds/ ~/.cache/kupfer/pkgbuilds/
kupferbootstrap packages build --arch aarch64 --force <repo>/<pkg>

# 镜像校验和（发布资源）
sha256sum -c SHA256SUMS
```

- 修改内核补丁后必须实际应用并编译通过；`prepare()` 使用
  `patch -Np1 --forward --batch --fuzz=0`，补丁顺序/编号以 PKGBUILD `source`
  列表为准。内核 `UTS_RELEASE` 上限 64 字节，`_localversion` 由
  `_localversion_prefix` + 短主机名 + UTC 日期生成，不要制造超长版本号。
- 修改 `pkgbuilds/` 必须同步缓存并重建对应包；修改 `rootfs/` 必须注入镜像或在
  设备上解包后验证实际生效；修改 `device-sm8250-common` 音频文件必须走
  `tools/audio/sync-package.py` 并 bump `pkgrel`。
- 涉及启动、显示、音频、输入、电源、网络、指纹、充电的改动，主机验证不能替代
  实机验证。实机验证需记录日期、`uname -r`、设备变体、命令与结果；没有设备照片/
  听音/录音记录时，明确写“未在设备验证”。

**设备侧常用核对（需授权连接）：**

```sh
uname -a; pacman -Q linux-sm8250
systemctl --failed
systemctl status gdm NetworkManager bluetooth elish-charge-control elish-speaker \
  iio-sensor-proxy hexagonrpcd-sdsp wlp-mac elish-bt-mac --no-pager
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

- 发布资源由本地 `image build` + `rootfs/` 注入后手工整理；`root.img` 可 zstd 分卷，
  附 `SHA256SUMS`。发布前确认镜像内包含预期的 `linux-sm8250`、
  `flavour-denial`、`elish-boot-splash` 等版本，并在文档/发布稿中写明变体与校验方式。
- `artifacts/`、`diagnostics/`、`kbs-venv/`、镜像和下载缓存都不提交。
- 交付说明需列出：改动范围、Markdown 围栏/链接、是否含真实地址/凭据、命令与
  `--help` 是否与实现一致、产物名与校验和、以及“未在设备验证”标记。

## 7. 常见坑与经验

- **改了 `pkgbuilds/` 不生效**：kupferbootstrap 读 `~/.cache/kupfer/pkgbuilds/`；
  每次 rsync，必要时 bump `pkgrel` 或 `--force`。
- **`rootfs/` 没进镜像**：`image build` 不自动复制 `rootfs/`；必须 loop 挂载注入
  `root.img`，并同步 `full.img`（若使用）。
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
- **Plymouth 体积**：主题字体未固定会匹配 NotoSansCJK，initramfs/aboot 膨胀到撑爆
  `/boot`；`elish-boot-splash` 必须固定 DejaVu 小字体。
- **mkinitcpio 配置路径**：kupfer 用 `/etc/kupfer/mkinitcpio.conf.d/`，不是
  `/etc/mkinitcpio.conf.d/`；`45-plymouth.conf` 要排在 `51-rootfs.conf` 前。
- **设备端时间/包管理**：`rootfs/etc/pacman.conf` 已用 aliyun ALARM + denial +
  kupfer 源；主机 `pkgbuilds/repos.yml` x86_64 用 TUNA、aarch64 用 aliyun。
  不要把官方仓库或其他移植源混进来。
- **内核补丁编号会随基线重排**：README/TODO/docs 中的旧编号（如 `0018`/`0019`
  音频、`0020`–`0024` 充电）与当前 PKGBUILD 的 `0001`–`0038` 不同；改文档时先
  对照当前 `source` 列表和补丁标题，不要盲改或制造重复编号。
- **`kupferbootstrap/` 是 fork**：不要随意用上游覆盖；若需改动（如下载重试），
  记录原因并做最小验证。
- **文档漂移**：README/TODO/hardware.md 仍保留 7.2.0 时代记录，而 PKGBUILD 已到
  7.3.8 且工作树含未提交的显示色彩/相机/充电等改动；修改前先 `git status` 与
  查看实际文件，更新文档时同步当前状态，不要把未提交改动当成已完成验收。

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
