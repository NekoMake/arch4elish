# 开机画面（Plymouth elish-splash，构建参数可选）

> 2026-12-19 状态：`nosplash` 与默认带 splash 镜像均已刷入 B 槽并成功启动。
> 默认 splash 镜像体积验证：initramfs 18.1MB / aboot 31.6MB，设备 `/boot` 占用
> 62M/85M（77%）；`plymouthd` 正常启动并在 GDM 前退出，系统服务全部正常。
> 方案：默认构建带开机动画；`kupferbootstrap image build nosplash` 不带。

## 构建参数（profile 继承，无需改 kupferbootstrap 源码）

`~/.config/kupfer/kupferbootstrap.toml`:

```toml
[profiles.default]
pkgs_include = ["elish-boot-splash"]

[profiles.nosplash]
parent = "default"
pkgs_exclude = ["elish-boot-splash"]
```

- 带动画: `kupferbootstrap image build`
- 不带动画: `kupferbootstrap image build nosplash`
- `nosplash` 仍保留 cmdline 的 `quiet splash`（`quiet` 安静启动；无 plymouth 包/hook 时
  `splash` 无副作用），只是不装 plymouth 与 hook。

## 本地包 `pkgbuilds/device/elish-boot-splash/`

| 文件 | 作用 |
|---|---|
| `PKGBUILD` | depends=(plymouth ttf-dejavu)；装 45-plymouth.conf + /usr/share/elish-boot-splash/plymouthd.conf + 主题 elish-splash |
| `45-plymouth.conf` | `/etc/kupfer/mkinitcpio.conf.d/45-plymouth.conf`：`HOOKS=(base firmwaresearchpath udev plymouth autodetect modconf block)`，排在 51-rootfs.conf 前，由 51 的 `+=` 追加 rootfs 段 |
| `plymouthd.conf` | `[Daemon] Theme=elish-splash ShowDelay=0 DeviceScale=2` |
| `elish-splash-theme.tar.gz` | 主题文件，解压到 `/usr/share/plymouth/themes/elish-splash/`；`.plymouth` 显式固定 `Font=DejaVu Sans 12` / `MonospaceFont=DejaVu Sans Mono 12` 避免 initramfs 塞入 CJK 大字体；script 中 logo 纵向位置为 `(H-h)*0.42`（略高于屏幕中心） |
| `elish-boot-splash.install` | post_install 把 plymouthd.conf 写到 `/etc/plymouth/plymouthd.conf`（该文件属于 plymouth 包且是 backup 文件，不能由本包直接拥有，否则 pacman 文件冲突） |

设备侧 cmdline（`pkgbuilds/device/device-sm8250-xiaomi-elish/PKGBUILD` heredoc，pkgrel=6）:
`deviceinfo_kernel_cmdline="cma=256M quiet splash vt.global_cursor_default=0"`

生效链（pacman 安装 `elish-boot-splash` 自动触发）:
50-mkinitcpio-overwrite.hook（重写 /etc/mkinitcpio.conf 含 plymouth hook）
→ 90-linux.hook（mkinitcpio -p linux）
→ 91-android-bootimg-updater.hook（重打 aboot.img 并刷 boot_b）

注意: 本地改完 `arch4elish-build/pkgbuilds/` 后要同步到 `~/.cache/kupfer/pkgbuilds/`（构建实际读这棵）。

## 构建与验证

```sh
# 同步包到构建缓存后构建
kupferbootstrap packages build --arch aarch64 --force device/elish-boot-splash

# 默认 profile（带 splash）
kupferbootstrap image build
# 无 splash profile
kupferbootstrap image build nosplash
```

`nosplash` 已实测：镜像中无 `plymouth` / `elish-boot-splash`，开机安静进入 GDM。

默认 profile 预期: ABL 小米 logo → Plymouth elish-splash（竖屏，msm/nt36523 内建驱动）→ GDM 登录界面（gdm.service 自带 plymouth quit 联动）。实机待验证。

回滚: 刷回 `/boot/aboot.img.no-splash` 到 boot_b（或重建 nosplash 镜像重刷 boot_b/linux）；卸包 `pacman -R elish-boot-splash plymouth`。

## initramfs/aboot 膨胀修复（2026-12-19）

- 根因：`/usr/lib/initcpio/install/plymouth` 会读取主题的 `Font` / `MonospaceFont`，并通过
  `plymouth-font-file` 把匹配到的字体塞进 initramfs。主题未设置时回退到 `Sans` / `monospace`，
  fontconfig 匹配到 `NotoSansCJK-Regular.ttc`（约 19MB）等大字体，initramfs 涨到约 65MB、
  aboot 涨到约 78MB，把设备 85MB 的 `/boot` 分区撑爆。
- 修复：主题 `elish-splash.plymouth` 显式固定 `Font=DejaVu Sans 12`、
  `MonospaceFont=DejaVu Sans Mono 12`；`PKGBUILD` pkgrel=10 并加 `depends=(plymouth ttf-dejavu)`。
  initramfs 只包含 3 个小字体：`Plymouth.ttf`、`Plymouth-monospace.ttf`、
  `Plymouth-monospace-bold.ttf`。
- 默认 splash 镜像构建验证（7.2.0-11）：`initramfs-linux.img` **18,061,955 B**、
  `aboot.img` **31,625,216 B**、`Image.gz` 13,369,985 B；对比 `nosplash` 基线
  `initramfs` 15,200,800 B / `aboot` 28,766,208 B。设备 `/boot`（85MB）可正常容纳。
- 当前主缓存镜像为默认 splash 构建（已注入 rootfs overlay v3，`root.img` 已同步进
  `full.img`）；已刷入设备 B 槽（`boot_b`、`esp`、`linux`，`erase dtbo_b`），启动后
  `/boot` 62M/85M、`plymouth` 26.134.222-3 + `elish-boot-splash` 1.0-11 在位、
  `plymouthd` 正常启动/退出，`systemctl --failed` 为空。旧 nosplash 镜像备份在
  `~/.cache/kupfer/images/backup-20261219-7.2.0-11-nosplash/`。

## 关键事实备忘

- plymouth 在 ALARM extra 源（26.134.222-3 aarch64）
- `CONFIG_DRM_MSM=y` / `DSI_7NM_PHY=y` / `PANEL_NOVATEK_NT36523=y` 内建，initramfs 无需模块
- gdm.service 自带 `Conflicts=plymouth-quit.service` + `After=plymouth-start.service`，自己负责 quit plymouth
- 面板原生竖屏 1600x2560；DeviceScale=2 适配高分屏；主题为 `elish-splash`（不是 spinner）
- 不要放 `/etc/mkinitcpio.conf.d/`：kupfer 用 `/etc/kupfer/mkinitcpio.conf.d/`，且 45 前缀控制顺序
- 设备曾出现 deviceinfo 行被 shell 吃引号成 `x27deviceinfo_kernel_cmdline=...x27` 的坑，写文件用 install/scp 别用 echo 嵌套引号
