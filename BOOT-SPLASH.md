# 开机画面方案（Plymouth 动画 / 安静启动）

> 2026-12-12 调研留档。当前设备 **未做任何改动**，以下为实施手册。
> 结论先行：**可以做，标准方案就是 Plymouth**，且这台设备条件齐备——
> ALARM extra 源直接有 plymouth 包（26.134.222-3, aarch64），GDM 自带 plymouth 联动。

## 现状与根因

开机满屏刷"代码"（内核日志 + systemd 绿色 OK 行）的根因：

- `/etc/kupfer/deviceinfo` 里**没有 `deviceinfo_kernel_cmdline` 行**，
  update-bootimg.sh 拼出的 cmdline 是 `kupfer earlymodules= console=tty0`
  （`/proc/cmdline` 实测确认）——**连 `quiet` 都没有**，printk 全量上屏。
- mkinitcpio HOOKS 无 `kms`，`MODULES=()` 空，`earlymodules` 空
  → initramfs 阶段无显示驱动，DRM（msm=y 内建 + panel-nt36523=y 内建）要等内核
  挂上 rootfs 后才点亮面板。

关键事实（已核实）：

| 项 | 状态 |
|---|---|
| plymouth 包 | ALARM extra 有，`pacman -S plymouth` 即可 |
| gdm.service | 自带 `Conflicts=plymouth-quit.service` + `After=plymouth-start.service` + `OnFailure=plymouth-quit.service`，注释明确"quits plymouth on its own" → 动画可持续到 GDM 登录界面，无需任何额外配置 |
| 显示驱动 | `CONFIG_DRM_MSM=y`、`CONFIG_DRM_MSM_DSI_7NM_PHY=y`、`CONFIG_DRM_PANEL_NOVATEK_NT36523=y` 全部**内建**（不是模块），initramfs 无需放模块，`plymouth` hook 上了 DRM 就能直接画 |
| 面板 | 原生竖屏 1600x2560，plymouth 顺势竖屏渲染（和 Android 开机动画同方向，自然） |
| boot 流程 | ABL 小米 logo → aboot.img（kernel+dtb+initramfs）→ rootfs → GDM |
| initramfs | `/boot/initramfs-linux.img`，update-bootimg.sh 会自动重打 aboot.img 并 dd 到 boot 分区 |

## 方案 A：Plymouth 动画（推荐，spinner 主题）

### 设备上先试装（ssh user@172.16.42.1，每条 ssh 只放一个 sudo）

```sh
# 1. 装包
echo <device-sudo-password> | sudo -S pacman -S plymouth

# 2. mkinitcpio 挂 hook（新增 conf.d 文件，不动主 conf）
#    /etc/mkinitcpio.conf.d/plymouth.conf 内容:
HOOKS=(base firmwaresearchpath udev plymouth autodetect modconf block rootfsdetect filesystems keyboard rootfsresize fsck)

# 3. 设默认主题 + 重生成 initramfs
plymouth-set-default-theme -R spinner

# 4. cmdline 加 splash/quiet：在 /etc/kupfer/deviceinfo 末尾加一行
deviceinfo_kernel_cmdline="quiet splash vt.global_cursor_default=0"

# 5. 重打 aboot.img（pacman hook 在装内核时自动跑，平时手动跑 update-bootimg）
update-bootimg
# 注意: 脚本检测到当前 aboot.img 是 kupfer 的（permanent）才会自动 dd 到 boot_b；
# 若输出 "temporary aboot.img / Skip flashing"，加 -f 强刷

# 6. 重启验证
reboot
```

预期效果链：ABL 小米 logo →（initramfs 起 plymouthd，DRM 内建直接点亮）spinner
动画 → GDM 登录界面接管（gdm 自己 quit plymouth，衔接处 `--retain-splash` 无黑屏跳变）。

### 验收点

- `plymouth --ping`（ssh 到设备时 splash 正在跑应返回 0）? 实际验证看现象即可
- 动画竖屏正立（面板原生竖屏，应无问题；若倒立说明 plymouth 读 panel orientation，
  届时用 plymouth.conf.d 的 device scale/rotation 选项，先不动）
- GDM 出现时无残留 plymouth 画面、无长时间黑屏

### 回滚

```sh
# 删 deviceinfo 里那行 cmdline → update-bootimg → 重启；
# plymouth hook 那份 conf.d 删掉后 initramfs 里没有 plymouth，splash 参数无副作用
pacman -R plymouth
```

## 固化（试装成功后做）

1. **rootfs 覆盖**（真相源 `rootfs/`，镜像重刷不丢）：
   - `rootfs/etc/mkinitcpio.conf.d/plymouth.conf`（HOOKS 带 plymouth）
   - cmdline 行写入 rootfs 的 deviceinfo 覆盖没法直接放——deviceinfo 属于
     `device-sm8250-xiaomi-elish` 包的产物。两个选择：
     a. PKGBUILD 里 `package_device-csot()` 时追加一行
        `deviceinfo_kernel_cmdline="quiet splash vt.global_cursor_default=0"`（推荐，
        改 `pkgbuilds/device/device-sm8250-xiaomi-elish/PKGBUILD` 的 heredoc，
        该处已在追加 `deviceinfo_partitions_data`，同一位置再加即可）
     b. 或做成设备首启脚本 sed 写入 /etc/kupfer/deviceinfo（不如 a 干净）
   - `flavour-denial` PKGBUILD 的 depends 加 `plymouth`
2. **验证一轮镜像构建 + 重刷**（和 TODO 里"带补丁内核重刷"同一轮做即可）
3. README「目录结构」和踩坑记录补一条

## 方案 B：只要安静启动（零新包，5 分钟）

不动任何包，只改 cmdline——在 `/etc/kupfer/deviceinfo` 末尾加：

```
deviceinfo_kernel_cmdline="quiet loglevel=3 vt.global_cursor_default=0"
```

然后 `update-bootimg`（同上加 -f 的问题注意）+ 重启。

效果：systemd 会被内核 cmdline 的 `quiet` 压住（不再刷绿色 OK 行），
内核日志压到 loglevel=3 → 小米 logo 后黑屏直到 GDM 出现。
没有动画，但所有"代码"消失。`quiet` 本身对现有 GDM/调试无影响，
排障时可随时临时去掉（改 deviceinfo → update-bootimg → 重启）。

## 风险与备忘

- **update-bootimg 的 permanent 判定**：脚本解包当前 boot 分区里的 aboot.img，
  cmdline 含 `kupfer` 才视为 permanent 自动刷写；不符合时需要 `-f`。刷坏有 fastboot
  兜底（boot_b 可重刷，Android 在 A 槽不受影响）。
- **initramfs 体积**：plymouth 进 initramfs 后约增 2~6MB；boot_b 上限 192MiB，
  当前 Image.gz+initramfs 远未到，无压力。保持 gzip 压缩（kupfer 默认已是）。
- **无 RTC 时间跳 1972 与本方案无关**，但试装当天记得先 `date -s` 再跑 pacman。
- **plymouth 主题包**：`spinner` 需要 label 插件（plymouth 包自带，无额外依赖）。
- 未来若想把动画做得更 Android（逐帧序列图 bootanimation 式），可自写 plymouth
  theme（`/usr/share/plymouth/themes/<name>/<name>.plymouth` + 脚本插件），
  spinner 先跑通再说。
