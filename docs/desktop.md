# 桌面：GDM + Denial、终端栈、字体、传感器

本文档承接原 README 中桌面环境相关的技术细节。日常使用请看 [README](../README.md)。

## 登录器（GDM，2026-12-12 起为正式方案）

**GDM 51.2 (stock)** + stock `mutter` / `gnome-shell`（ALARM extra，gjs 1.90 / g-i 2.0 ABI 匹配）。
greeter 会话 gnome-shell；登录后启动 `denial-session`（denial.desktop）。
`/etc/gdm/custom.conf` 必须保持 `AutomaticLoginEnable=False`（自动登录会跳过登录页直接进桌面）。

相关踩坑（cage / libseat / mobile 包 ABI / 旋转 / Vulkan）见 [troubleshooting.md](troubleshooting.md)。

### 首启 OOBE（`denial-oobe`）

镜像不再预创建 `user` 账号（`skip_create_user = true`）；`display-manager.service` 由
`/usr/local/bin/elish-display-manager` 包装：检测不到普通用户时启动 `greetd`，由
`elish-greeter-session` 在 `sway -c /etc/sway/oobe.conf` 里运行 `/usr/bin/denial-oobe`。
OOBE 通过 root D-Bus 服务 `org.denialwm.Oobe1`（`denial-oobe-service`）创建首个用户、
设置 locale/时区并配置 Wi-Fi；`[finish] command` 指向 `/usr/local/bin/elish-oobe-finish`，
后者调用 `/usr/local/bin/elish-provision-user` 部署 dotfiles 与 Denial 默认设置后退出，
不直接启动桌面会话。

创建普通用户后，`elish-display-manager` 在交给 GDM 前调用
`/usr/local/bin/elish-oobe-cleanup`：卸载 `elish-oobe`、`denial-oobe`、
`denial-oobe-service`、`greetd`、`sway`，
删除 `greeter` 用户/家目录、`/etc/greetd`、`/etc/denial-oobe`、`/etc/sway/oobe.conf`、
OOBE 专用 polkit/sysusers/tmpfiles 与 helper 脚本，然后 `exec /usr/bin/gdm`。
GDM 会话列表不再出现 Sway；`/etc/tmpfiles.d/elish-wayland-sessions.conf` 额外保留
`sway.desktop` 隐藏兜底（即使卸载失败也不会在 GDM 中显示）。OOBE 栈由
`pkgbuilds/gnome_mobile/elish-oobe` 元包承载，不列入 `flavour-denial` 依赖；
`denial-oobe` 与 `denial-oobe-service` 是作者个人仓库
[minecraft1024a/denial-apps-gpui](https://github.com/minecraft1024a/denial-apps-gpui)
在 GitHub Actions 中构建的预编译包，**不再在 arch4elish 本地编译**。镜像与设备
通过 `/etc/pacman.conf` 的未签名 `[denial-apps-gpui]` 仓库直接安装/更新：

```ini
[denial-apps-gpui]
SigLevel = Optional TrustAll
Server = https://github.com/minecraft1024a/denial-apps-gpui/releases/download/pacman-$arch
```

`pkgbuilds/repos.yml` 中该仓库标记为 `remote_only: true`，kupferbootstrap 在
构建 chroot/镜像时直接使用远程 URL，不要求本地先编译或缓存这三个包；旧的本地
`pkgbuilds/gnome_mobile/denial-oobe` 与 `[elish]` 白名单条目已删除。
当前 `/etc/denial-oobe/config.toml` 保持 `steps.updates = false`（暂不启用更新步骤）。

**已知限制**：OOBE 仍在快速迭代（账号名/显示名说明、密码明文切换等 UI 才刚补齐），
偶有界面卡顿或首帧前触摸短时无响应；账号密码等关键步骤偶发需要重试，属已知不稳定项。
`sway` 启动时会报 `failed to execute 'swaybg'`（镜像未装 `swaybg`），非致命。

桌面用户相关 polkit 规则（传感器、colord、指纹）已改为匹配 `wheel` 组，不再写死
`user` 用户名。

## Denial Panel 扩展

（2026-12-31 主机验证；2027-01-01 实机部署与验证：CSOT+FPC，内核 `7.3.8-NekoMake-ysarch-20261231`）

`elish-panel-extensions`（`elish-meta` 依赖）安装四个 QuickJS 扩展：

| 扩展 ID | 面板名称 | 实现 |
| --- | --- | --- |
| `org.elish.charge-control` | 充电控制 | 通过 `busctl --json=short` 调用现有 `org.elish.ChargeControl1` 的 `GetStatus` / `Apply(bbu)` / `ApplyTuning(a{sv})` / `ResetTuning`；启用、暂停、50/80/90% 上限，并展示有效 FCC/FV、限制来源与 JEITA 温区；充电曲线段可调 `charge_fcc`（0.3–12.4 A）、`fv_uv`/`fv_ffc_uv`（3.60–4.79 V，10 mV 步进）、`step_enable`、`thermal_auto`、`thermal_level`（0–15）、`recharge_delta`（1–100%），服务端校验范围并持久化到 `/etc/elish-charge-control.conf` 的 `tune.*` 键 |
| `org.elish.display-color` | 屏幕色彩 | 调用 `/usr/local/bin/elish-display-color` 的 `status` / `mode` / `hdr` / `eyecare` / `cabc` / `paper` / `reset`；`reset` 为新增单进程子命令，依次恢复 original sRGB、关闭护眼/HDR，并按需关闭 CABC 与纸质模式 |
| `org.elish.speaker-tuning` | 扬声器音质 | 10 段 `curve` 均衡（31 Hz–16 kHz，`-12..+6 dB`、`step=0.5`，按最大提升自动预衰减 `-6 dB - peak`）、内置曲线 `system`（系统默认：立即删除用户 WirePlumber 片段、重启用户 WirePlumber 并恢复平坦曲线 + `standard` 压缩器）/`flat`/`warm`/`vocal`/`bass`/`clarity`、命名保存曲线（`panel.storage.eqPresets`，按名称无限保存，同名覆盖）与压缩器预设 `standard`/`music`/`movie`/`voice`/`night`/`custom`；页面顺序为当前状态 → 预设与应用 → 均衡器 → 压缩器，扬声器检测用 `wpctl status -n` 匹配节点名；写入 `$XDG_CONFIG_HOME/wireplumber/wireplumber.conf.d/99-elish-speaker-profile.conf`（`override.node.filter-graph.rules`）并 `systemctl --user restart wireplumber`；压缩器始终保持 `Makeup=0 dB`、`Ceiling=-2 dB`，不提高 `PLAYBACK_DIGITAL_VOLUME=800`，无需 root |
| `org.elish.next-boot` | 双系统启动 | 通过 `busctl --json=short` 调用系统服务 `org.elish.BootControl1` 的 `GetStatus` / `SetRequest(sb)`；只写 4 KiB 请求页，不切 A/B 槽、不刷分区；仅当显式打开“写入后立即重启”并执行动作时传 `--reboot` |

启动控制服务：`/usr/local/bin/elish-boot-control`（Python + PyGObject）由
`elish-boot-control.service`（`multi-user.target.wants` 已启用）在系统总线提供
`org.elish.BootControl`；D-Bus 策略 `/etc/dbus-1/system.d/org.elish.BootControl.conf`，
polkit 动作 `org.elish.boot-control.set-request` 由
`/etc/polkit-1/rules.d/50-elish-boot-control.rules` 对 `wheel` 组直接放行（`GetStatus`
只读无需鉴权，`SetRequest` 走 polkit 并调用 `elish-next-boot request ... [--reboot]`）。
服务只封装 `elish-next-boot`，不修改分区表或活动槽。

面板脚本每次请求默认 5 秒（`scripts.timeout_seconds`，见上游 `denial-panel` 配置）；
`panel.run` 的 `timeoutMs` 会被截断到剩余脚本超时。扩展运行在 QuickJS helper 中，无
跨调用内存；扬声器预设选择持久化在 `panel.storage`。`curve`、`text` 控件与动作返回
`values` 后刷新只在 `denial-panel 0.1.0.r24.gb92a27d-1` 起支持（manifest 的
`schema_version` 仍为 1）。原 GTK 应用 `elish-charge-control-app` 与
`elish-display-color-app` 及其 desktop 文件已删除，功能统一由面板扩展提供。

扬声器链路使用两个独立 LADSPA filter graph：`elish-speaker-eq`（`device-sm8250-common`
编译安装到 `/usr/lib/ladspa/elish-speaker-eq.so`，10 段 RBJ peaking biquad、`Q=1.41`，
端口 `g` + `b31..b16k`）和 `elish-speaker-compressor`。原因是 PipeWire 的 ALSA 插件把
`audioconvert.filter-graph.N` 值限制在 511 字节内，合并后 EQ + 压缩器实测约 577 字节会被
跳过；拆分后压缩器约 348 字节、EQ 约 266–277 字节。PipeWire 1.6.12 实测按索引降序处理
filter graph（索引 1 先于索引 0），所以配置数组固定写成 `[压缩器, EQ]`，让 EQ 先处理、
限幅器最后处理。EQ 关闭或曲线全 0 时只写压缩器 graph。

主机校验：`python3 tools/rootfs/sync-package.py --check`、
`python3 tools/rootfs/check-panel-extensions.py`（manifest、Node 语法检查与
`tools/rootfs/test-panel-extensions.cjs` 模拟宿主测试）、`bash -n` 与 `py_compile`
通过；`busctl --json=short` 的 `a{sv}` 形状已用本机 D-Bus 验证。

实机部署与验证（2027-01-01）：设备已安装 `denial-panel 0.1.0.r25.g6295bd4-1`、
`elish-panel-extensions 1.0-4`、`elish-boot 1.0-5`、`elish-charge-control 1.0-2`、
`elish-display-color 1.0-3`，`elish-boot-control.service` 与
`elish-charge-control.service` 均 active，`systemctl --failed` 为空；
`org.elish.BootControl1.GetStatus` 返回 `RequestTarget='uefi'`，`SetRequest uefi false`
在 polkit 鉴权后写入请求页（generation 递增）且不重启。**仍未在设备验证**：扬声器扩展
新布局与系统预设、屏幕色彩页面首次进入视觉效果、EQ 听感、用户 WirePlumber 片段生效、
充电曲线写入与恢复默认。

### Denial compositor 本地补丁（上游 denialwm/denial#598）

`denial-0.7.15-2-aarch64` 是基于上游 `0.7.15-1` 的本地重打包，仅替换
`/usr/bin/deniald`（文件清单与 `NEEDED` 与原包一致）。修复内容：`set_mobile_presentation(false)`
且窗口没有 `mobile_restore` 快照时，按 `window_identity` 查询已保存的桌面 placement，
clamp 后恢复窗口几何与状态；无保存记录才回退 `initial_desktop_geometry`，避免 mobile
呈现下映射的浮动窗口切回 desktop 后保持全屏、标题栏被推到输出范围之外。

2027-01-01 实机验证（CSOT+FPC）：设备安装 `denial 0.7.15-2`（原版备份
`~/deniald-0.7.15-1.bak`），在 mobile 呈现下从 Flutter 桌面启动
`denial-panel`，再经 HDR/显示色彩变化触发 Flutter 重启回 desktop；`deniald` 日志
依次出现 `changed native window presentation mobile=true`、
`launched application ... executable="denial-panel"`、
`changed native window presentation mobile=false`；`denialctl --json windows` 显示
`org.denialwm.Panel` `fullscreen:false`、`focused:true`，placement 为
`(350,180,900,648)`、`maximized:false`、`fullscreen:false`，用户目视确认恢复带标题栏
和关闭按钮的浮动小窗口。

维护约定：这是本地 distro delta。上游发新版但未合并 #598 时，需要重放 `insets.rs`
补丁、交叉编译 aarch64 `deniald` 并基于官方新包重打包、提升 `pkgrel`，否则
`elish-update` 会用官方新版覆盖修复；待上游合并后删除本地补丁并升级官方包。当前
补丁与重打包脚本尚未纳入仓库构建/发布流程（见 `TODO.md`）。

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
  - `hexagonfs` 固件树 28MB → `/usr/share/qcom/sm8250/Xiaomi/elish`（从本机 Android 槽由 `tools/pull-android-files.sh` 按 `hexagonrpcd(1)` 映射拉取；persist registry 为每机校准数据；GitHub `lujianhua/xiaomi-elish-firmware @ 51e9ac8c` 仅作上游参考/离线兜底）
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
