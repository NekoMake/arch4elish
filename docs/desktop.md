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
