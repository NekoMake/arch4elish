# TODO — arch4elish

> 更新: 2027-01-01。设备当前已迁移到 **kShim + UEFI 双系统**（Android 活动槽 A 合体 boot，Linux 内核 `7.3.8-NekoMake-ysarch-20261231`，Denial + GDM 51.2）；当前默认通过请求页在 Android 与 UEFI/Linux 间切换。旧 B 槽 `aboot.img` 方案已被替换。

## 2027-01-01 CPU hard lockup 与 ramoops 跨重启排查（实机复现；修复待验证）

- [x] **复现与排除 GPU fault（CSOT+FPC，内核 `7.3.8-NekoMake-ysarch-20261231`，`linux-sm8250 7.3.8-6`，Mesa/vulkan-freedreno `1:26.3.3-1`）**：纯 CPU、纯 GPU、一般 CPU/内存组合未触发；高内存压测（多进程分配/逐页触碰 + CPU + Vulkan/GLES 视频负载）复现 KMS presentation 超时、CPU hard lockup / RCU stall 和设备失联。已见调用栈集中在 `vmstat_update`、`refresh_cpu_vm_stats`、`lru_add_drain_per_cpu` 与相关等待路径；多次启动中没有 `msm/adreno` GPU fault/hang/reset。暂不升级 GPU 驱动，根因仍未最终拆分确认。
- [x] **pstoreculate 问题记录**：当前 DT ramoops 区域为 `0xb0000000..0xb03fffff`（512 × 4 KiB dmesg + 2 MiB console），每次启动都有 `uncorrectable error in header`、`error in header`，正常重启与失联后 `/sys/fs/pstore` 都为空，没能取到失联时 panic dump。`no-map` 节点未设置 `mem-type`，ramoops 已默认用 `pgprot_writecombine`（不是普通可缓存映射）；不能简单归结为缺 `mem-type=1`。
- [x] **排除已知显示/启动组件直接覆盖**：EFI map 把 `0xb0000000` 列为 Conventional；kShim 正常路径发现/回退的显示预留为 `0x9c000000` / ABL `cont_splash`（不是 `0xb0000000`），Linux simpledrm 来自 UEFI GOP，未见 `/chosen` simple-framebuffer 或 kShim framebuffer 注入节点；当前 kShim `CONFIG_KSHIM_UI_SCRATCH_SIZE=0` 且无 display reservation 时不会启用 scratch。残留 4 MiB 中存在疑似 DDR 训练/位图图案，但具体来源仍未确认。
- [ ] **暂停未验证的换地址方案**：`pkgbuilds/linux/sm8250/0044-arm64-dts-qcom-elish-move-ramoops-to-high-memory.patch` 仅是未跟踪实验草稿，未加入 PKGBUILD、未构建、未部署。`0x200000000` 属于 EFI Conventional；EFI stub 的 KASLR/initrd 分配不按 DT `reserved-memory` 避开该区，不能宣称安全。下一步优先用 Android 原厂 ramoops/pstore 跨重启作为 DDR 是否保留、启动链是否破坏的对照，再选安全预留方案；期间不得再以 `/dev/mem` 读取 reserved/MMIO 验证（一次探测已导致 CPU hard lockup/重启）。
- [x] **改用 netconsole 保留崩溃日志（2027-01-01 实机验证）**：平板 `usb0` 的 USB gadget 与 `wlp1s0` 的 ath11k 均未实现 `ndo_poll_controller`，不能保证所有 CPU 完全锁死后继续发包，但普通 netpoll/netconsole 发送可用。电脑 UDP:6666 接收器持续写 `/tmp/opencode/elish-netconsole.log`；平板运行时加载 `netconsole`，设置 `kernel.printk="8 4 1 7"`，测试消息已实际接收。再次运行 60 秒组合压测后立即复现失联，电脑落盘获得 `watchdog: CPU3: Watchdog detected hard LOCKUP on cpu 4`、CPU4 对 NMI 10 秒无响应及 CPU3 backtrace 开头；多核锁死后 USB 网络停止，后续栈未发完。该通道不依赖 ramoops/重启后 RAM 保留，后续优先分析 netconsole 原始日志。
- **参考内核交叉对照（2027-01-01，用户提供结果）**：另一台设备刷参考 repo 内核后，运行同一份 60 秒脚本（8 CPU、7×512 MiB 逐页触碰、Vulkan 计算与 GL 显示提交）正常跑完，未复现锁死；本机 7.3.8 组合压测多次快速复现。该结果支持优先比较内核版本/config/补丁/DTB，而非继续增加 GPU 压力；尚未取得参考内核 repo commit、配置、DTB/cmdline 与原始测试日志，不能把差异缩小到单个补丁。
- 设备当前临时保留 `deviceinfo_kernel_cmdline` 的 `efi=debug`（用于读 EFI map，备份 `/etc/kupfer/deviceinfo.bak`）。`elish-network 1.0-2` 已安装并启用 `elish-netconsole.service`，hardlockup/softlockup/hung-task backtrace 已由包内 sysctl 持久化；实测主机 USB MAC 重枚举会变化，后续 1.0-3 改用广播 MAC，广播传输已实机收到测试消息。尚未做“第二次重启后自动加载”验收。

## 2027-01-01 扬声器声道分组与右声道 slot 修复（实机验证：CSOT+FPC，内核 `7.3.8-NekoMake-ysarch-20270101`）

- [x] **复核右声道无声与上方两个喇叭同时响的根因（设备实测，CSOT+FPC，内核 `7.3.8-NekoMake-ysarch-20261231` / `linux-sm8250 7.3.8-6` / `device-sm8250-common 0.1-16`）**：用 `pw-play --target alsa_output.platform-sound.HiFi__Speaker__sink` 播放 48 kHz 立体声 1 kHz 单声道测试音并临时写 `/sys/module/snd_soc_sm8250/parameters/{left,right}_slot`（测试后恢复）：
  - 仅左声道 + `left_slot=0`：有声；仅右声道 + `right_slot=2`（`elish-speaker` 启动覆盖值）：无声；仅右声道 + 全部功放 `slot=1`（`0x101`）：有声。
  - 仅右声道 + `left_slot=0, right_slot=1` + 旧 `name_prefix[1]` 分组：用户确认上方两个扬声器（`TRH`/`TRL`）有声。
  - 结论：本机当前 TDM 配置下 slot 0=左、slot 1=右（参考仓库的 `0x02=右` 不适用）；物理分组应为 `i2c3` 的 `T*` 左、`i2c1` 的 `B*` 右；旧补丁按 `name_prefix[1]` 把每排拆成左右各半，且 `elish-speaker` 写 `right_slot=2` 导致默认右声道无声。
- [x] **修复代码**：`0001-sm8250-per-codec-tdm-slots.patch` 改为 `j < 4 ? left_slot : right_slot`（DT `sound-dai` 顺序前 4 个 `T*`、后 4 个 `B*`），默认 `right_slot=1`，`linux-sm8250` bump `pkgrel=7`；`rootfs/usr/lib/elish-speaker` 启动写 `left_slot=0, right_slot=1`，`rootfs/etc/modprobe.d/50-snd-soc-sm8250.conf` 注释同步，`tools/audio/sync-package.py` 同步到 `device-sm8250-common` 并 bump `pkgrel=17`。
- [x] **主机验证**：`patch -Np1 --fuzz=0` 应用通过；交叉编译 `sound/soc/qcom/sm8250.o` 通过；`python3 -m py_compile rootfs/usr/lib/elish-speaker`、`python3 tools/audio/test-speaker.py`（9 项）、`tools/audio/sync-package.py --check`、`tools/rootfs/sync-package.py --check` 通过。
- [x] **实机验证（2027-01-01，CSOT+FPC）**：构建并安装 `linux-sm8250 7.3.8-7`（`7.3.8-NekoMake-ysarch-20270101`）与 `device-sm8250-common 0.1-17`，内核 hook 重建 initramfs 并更新 ESP，重启进入新内核。`left_slot=0`/`right_slot=1`，`elish-speaker` active 且日志 `8/8 factory resistances adopted by DSP; playback unmuted`。regmap `0x4820`：`i2c1` 的 `B*`（`1-0040..43`）全为 `0x101`，`i2c3` 的 `T*`（`3-0040..43`）全为 `0x100`。`pw-play` 播放仅左/仅右 1 kHz 测试音均成功；另以 150 Hz 低频脉冲仅播左/仅播右并触摸确认左侧/右侧扬声器对应正确，用户确认正常，整首立体声歌曲播放正常。Speaker sink 确认为 `s32le 2ch 48000Hz` / `front-left,front-right`；将《My Blue Sky Home》左右声道互换后播放，用户确认左右声像对调正常（`work!`），立体声分离与映射验证完成。

## 2027-01-01 Denial Panel 布局与启动切换修复（实机验证：CSOT+FPC，内核 `7.3.8-NekoMake-ysarch-20261231`）

- [x] **面板首次进入/缩放后卡片缩成半宽修复（上游 `denial-apps-gpui` 提交 `6295bd4`）**：根因是 GPUI `cull_offscreen` 在窗口缩放或切页时按旧缓存盒子尺寸重排重新进入视口的子元素；面板窗口默认 1000×720，被桌面最大化后视口外卡片保留旧宽度（668px 而非 948px），切换扩展页还会沿用上一页卡片高度。修复为移除 `sidebar-scroll`/`page-scroll`/`narrow-scroll` 的 `.cull_offscreen()`（面板页面较短，无需离屏裁剪）。主机 GPUI 布局探针在 1000×720→1280×800 及扩展页往返切换后确认所有 island 宽度 948px、高度与首开一致。已推送到 `minecraft1024a/denial-apps-gpui` `main`，GitHub Actions 构建并发布 `denial-panel-0.1.0.r25.g6295bd4-1-aarch64.pkg.tar.zst`（SHA256 `186e72d723ee8a73cfc1eaf36ba1cb943eca3d4184b9903b72eddc89210eb84b`）。
- [x] **双系统启动切换超时修复（`elish-boot 1.0-5`）**：`elish-boot-control` 的 polkit 鉴权改为 `GLib.Variant.new_tuple` 构造请求、使用调用者 `system-bus-name` subject（polkit 128 不支持 `unix-user`，会报 `Unknown subject of kind unix-user`），并按 `CheckAuthorization` 实际返回解包 `result.unpack()[0]`；异常兜底返回 D-Bus 错误不再无响应。主机 `python3 -m py_compile` 与 `tools/rootfs/sync-package.py --check` 通过。
- [x] **实机部署与验证（2027-01-01）**：设备已安装 `denial-panel 0.1.0.r25.g6295bd4-1`、`elish-boot 1.0-5`、`elish-panel-extensions 1.0-2`（此前已装 `device-sm8250-common 0.1-16`、`elish-charge-control 1.0-2`、`elish-display-color 1.0-3`、`elish-meta 1.0-2`）；`elish-boot-control.service` 与 `elish-charge-control.service` 均 active，`systemctl --failed` 为空。`gdbus call --system --dest org.elish.BootControl --object-path /org/elish/BootControl --method org.elish.BootControl1.GetStatus` 返回 `RequestTarget='uefi'`；`... SetRequest uefi false` 在 235 ms 内返回空元组，`RequestGeneration` 由 11 变为 12、目标保持 `uefi`（未重启设备、未改变下次启动目标）。
- [x] **扬声器扩展修复（`elish-panel-extensions 1.0-3`）**：`speakerSinkPresent()` 改用 `wpctl status -n` 匹配节点名 `alsa_output.platform-sound.HiFi__Speaker__sink`（默认 `wpctl status` 只显示描述“内置音频 Speaker playback”，此前会误报未检测到扬声器）；新增内置 EQ 预设 `system`（系统默认：立即删除用户 WirePlumber 片段、重启用户 WirePlumber 并恢复平坦曲线 + `standard` 压缩器），内置列表顺序为 `system`/`flat`/`warm`/`vocal`/`bass`/`clarity`，并移除重复的独立“恢复系统默认”动作；页面顺序调整为当前状态 → 预设与应用 → 均衡器 → 压缩器；`tools/rootfs/test-panel-extensions.cjs` 覆盖 `wpctl status -n`、系统预设恢复、预设区在均衡器之前且无重复 reset 动作，`check-panel-extensions.py` 通过；设备已安装 `elish-panel-extensions 1.0-4`。
- [x] **Denial compositor mobile→desktop 窗口恢复修复（本地 `denial 0.7.15-2`，上游 denialwm/denial#598）**：`set_mobile_presentation(false)` 且窗口没有 `mobile_restore` 快照时，按 `window_identity` 查询 `restored_placement_for_identity`，clamp 后调用 `apply_restored_window_state`；无保存记录才回退 `initial_desktop_geometry`。本地包基于官方 `denial-0.7.15-1-aarch64.pkg.tar.zst` 重打包（文件清单与 `NEEDED` 一致，仅替换 `/usr/bin/deniald`，包 sha256 `05822719…`、二进制 sha256 `8fe6f64f…`）；上游已创建 issue #598（正文不含本地补丁/PR 表述）。
  - 实机验证（2027-01-01，CSOT+FPC，内核 `7.3.8-NekoMake-ysarch-20261231`）：设备安装 `denial 0.7.15-2`，原版备份在 `~/deniald-0.7.15-1.bak`；`journalctl -b -t deniald` 记录 `15:42:05 changed native window presentation mobile=true` → `15:42:07 launched application pid=11225 executable="denial-panel"`（从 Flutter 桌面启动）→ `15:42:20 changed native window presentation mobile=false`（HDR/显示色彩变化触发 Flutter 重启回 desktop）。`denialctl --json windows` 显示 `org.denialwm.Panel` `fullscreen:false`、`focused:true`、`title:"面板"`；`~/.local/state/denial/window-placements.json` 为 `(350,180,900,648)`、`maximized:false`、`fullscreen:false`。用户目视确认恢复为带标题栏和关闭按钮的浮动小窗口。`systemctl --failed` 为空。
- [ ] **Denial compositor 本地补丁维护（上游 denialwm/denial#598）**：`denial-0.7.15-2-aarch64` 是基于上游 `0.7.15-1` 的本地重打包，仅替换 `/usr/bin/deniald`，修复 mobile 呈现下映射的浮动窗口切回 desktop 后全屏且标题栏出屏的问题；原版二进制备份在设备 `~/deniald-0.7.15-1.bak`。上游发新版但未合并 #598 时，必须先重放 `insets.rs` 补丁、交叉编译 aarch64 `deniald` 并重打包（否则 `elish-update` 会用官方新版覆盖修复）；后续应把补丁文件与重打包脚本纳入仓库，避免每次手工操作；上游合并修复后再删除本地补丁并升级官方包。
- [x] **发布 `[elish]` 仓库 `elish-repo-2027.01.01` 并重建镜像（2027-01-01）**：重新编译并清理了缓存中残留旧 GTK 应用文件的 `elish-charge-control 1.0-2`、`elish-display-color 1.0-3`；`tools/repo/release.sh --dry-run --no-build` 与正式发布通过，`gh release create elish-repo-2027.01.01` 上传 45 个包（含 `elish-panel-extensions 1.0-4`）、`.sig`、`elish.db`/`elish.files` 签名与 `elish-migrate.sh`，`sha256sum -c SHA256SUMS` 与 `gpg --verify elish.db.sig` 通过。为把已验证的 compositor 修复带入镜像，在主机 kupfer 本地 `denial` 镜像源加入 `denial 0.7.15-2` 与 `denial-flutter-engine 1:0.7.15-1` 并更新 `denial.db`（未发布到 `[elish]` 仓库）。`kupferbootstrap image build` 成功生成 `sm8250-xiaomi-elish-csot-fpc-denial-{root,esp,uefi}.img`、两个模块 zip 与 `SHA256SUMS`；`debugfs` 核对 `root.img` 内已装 `denial-0.7.15-2`、`denial-flutter-engine-1:0.7.15-1`、`denial-panel-0.1.0.r25.g6295bd4-1`、`device-sm8250-common-0.1-16`、`elish-boot-1.0-5`、`elish-panel-extensions-1.0-4`、`elish-charge-control-1.0-2`、`elish-display-color-1.0-3`、`elish-meta-1.0-2`，`/usr/bin/deniald` 与本地修复二进制 sha256 一致（`8fe6f64f…`），`/usr/lib/ladspa/elish-speaker-eq.so`、四个面板扩展与 `elish-boot-control` 均在且与仓库源码一致，旧 GTK 应用文件已不在镜像。桌面 udisks2 自动挂载新 `root.img` 导致初始 `SHA256SUMS` 失配，已卸载 loop0 后重算：`root.img` sha256 `893c265f…`、`esp.img` `f4d6010c…`、`uefi.img` `cea42343…`，`sha256sum -c` 全部通过，`dumpe2fs` 显示 `Filesystem state: clean`。
- 未验证/待确认：
  - 用户桌面会话现已运行（`denial-panel`/`wireplumber` 存在），扬声器扩展新布局与系统预设、屏幕色彩页面首次进入视觉效果待用户在设备上复测；EQ 听感、用户 WirePlumber 片段生效、充电曲线写入与恢复默认仍未实机验证。
  - 新镜像未刷入设备；`denial-0.7.15-2` 仍只通过本地 kupfer `denial` 镜像源进入镜像，未纳入 `[elish]` 仓库发布流程（见上方维护待办）。

## 2027-01-01 扬声器 10 段 EQ、新面板控件与删除 GTK 应用（主机验证；未在设备验证）

- [x] **新增 `elish-speaker-eq` LADSPA 插件**：`pkgbuilds/device/device-sm8250-common/elish-speaker-eq.c` 手写 10 段 RBJ peaking biquad（31/62/125/250/500/1k/2k/4k/8k/16k Hz，`Q=1.41`，端口 `g` + `b31..b16k` + 立体声 in/out），模块名 `elish-speaker-eq`、label `elish_speaker_eq`；`device-sm8250-common` 编译安装到 `/usr/lib/ladspa/elish-speaker-eq.so` 并 bump `pkgrel=16`。x86_64 与 aarch64 交叉编译 `-Wall -Wextra -Werror` 通过；ctypes 主机测试验证 1 kHz +6 dB 实际增益 6.0 dB、`g=-12` 时净增益 -6.0 dB、全 0 增益 0.0 dB。
- [x] **双 filter graph 规避 511 字节 ALSA 属性上限**：PipeWire ALSA 插件把 `audioconvert.filter-graph.N` 复制进 511 字节缓冲；EQ + 压缩器合并约 577 字节会被跳过，因此拆成压缩器（约 348 字节）与 EQ（约 266–277 字节）两个 graph。PipeWire 1.6.12 + WirePlumber + 真实插件隔离实测确认索引降序处理（索引 1 先于索引 0），配置数组固定为 `[压缩器, EQ]`，保证 EQ 先处理、限幅器最后处理。EQ 关闭或曲线全 0 时只写压缩器 graph。
- [x] **扬声器扩展重写**：四段页面（Current state / Equalizer / Presets and apply / Compressor）；`eqEnabled` toggle、10 点 `curve`（`-12..+6 dB`、`step=0.5`、`showRows`、自动预衰减 `-6 dB - peak`）、`profileName` `text`（最长 48）、`saveEq` 动作（`panel.storage.eqPresets` 按名称无限保存、同名覆盖）、内置曲线 `flat`/`warm`/`vocal`/`bass`/`clarity` 与已存曲线的 `load-*`/`savedN` 载入按钮、`apply` 写用户级 `99-elish-speaker-profile.conf` 并重启用户 `wireplumber`、`reset` 删除用户片段恢复系统默认；压缩器预设保持 `Makeup=0 dB`、`Ceiling=-2 dB`，不提高 `PLAYBACK_DIGITAL_VOLUME=800`。
- [x] **充电扩展接入常用充电曲线旋钮**：`elish-charge-control` 新增 `ApplyTuning(a{sv})` / `ResetTuning`，校验并持久化 `tune.charge_fcc`（0.3–12.4 A，10 mA 步进）、`tune.fv_uv` / `tune.fv_ffc_uv`（3.60–4.79 V，10 mV 步进）、`tune.step_enable`、`tune.thermal_auto`、`tune.thermal_level`（0–15）、`tune.recharge_delta`（1–100），写入 debugfs 并回读校验；`GetStatus` 增加上述字段及 `state` 的 `eff_fcc`/`eff_fv`/`fcc_source`/`jeita_zone`；`org.elish.charge-control` 增加状态信息与 Charge curve 段滑块/开关/应用/恢复默认动作，并用假 debugfs 主机测试持久化、范围校验与恢复默认；`step_*`、`taper_*`、`topoff_*`、`lowp_*`、JEITA 表与 16 档热表未接入面板（保留 debugfs 手动接口）。
- [x] **删除 GTK 应用**：移除 `rootfs/usr/local/bin/elish-charge-control-app`、`elish-display-color-app` 与 `org.elish.ChargingControl.desktop`、`org.elish.DisplayColor.desktop`，`tools/rootfs/sync-package.py` 归属表同步；功能统一由 Denial Panel 扩展提供。
- [x] **校验脚本更新**：`tools/rootfs/test-panel-extensions.cjs` 覆盖 `curve`/`slider-list`/`text` 字段校验、内置/已存预设载入、`apply` 双 graph 顺序与 ≤511 字节、EQ 关闭/全 0 只写压缩器、自定义压缩器安全钳制、`saveEq` 不限制数量且同名覆盖、`reset`；`check-panel-extensions.py` 调用通过。
- 主机验证：`python3 tools/rootfs/sync-package.py` 与 `--check`、`python3 tools/audio/sync-package.py --check`、`python3 tools/rootfs/check-panel-extensions.py`、`bash -n`、`py_compile` 通过；隔离 PipeWire 1.6.12 实测 `[压缩器, EQ]` 双 graph 加载与播放成功。
- 未验证/待确认：
  - **未在 elish 实机验证**：`denial-panel >= 0.1.0.r24.gb92a27d` 尚未安装到设备（当前设备无 `denial-panel`），未验证面板渲染 `curve`/`text`、动作后刷新、EQ 听感、用户 WirePlumber 片段生效与 `systemctl --failed`。
  - 未重新构建镜像、未发布 GitHub Release；`[elish]` 仓库发布需用户明确授权。
  - 旧 `2026-12-31` 记录中“只调压缩器、不新增 EQ”的结论已被本次需求取代。

## 2026-12-31 Denial Panel 扩展迁移、启动控制服务与扬声器预设（主机验证；未在设备验证）

- [x] **四个 QuickJS 面板扩展（`elish-panel-extensions` 组件包）**：`rootfs/usr/share/denial-panel/extensions/` 新增 `org.elish.charge-control`（充电暂停/上限，调用现有 `org.elish.ChargeControl1`）、`org.elish.display-color`（色彩模式/HDR/护眼/CABC/纸质模式，调用 `elish-display-color`）、`org.elish.speaker-tuning`（压缩器预设与自定义）与 `org.elish.next-boot`（双系统请求页）；新增 `pkgbuilds/main/elish-panel-extensions`（`_mode=cross`、`_nodeps=true`、`_arches=specific`，依赖 `denial-panel`、`elish-boot`、`elish-charge-control`、`elish-display-color`、`device-sm8250-common`、`systemd`、`wireplumber`），加入 `tools/repo/packages.txt`（白名单 39 → 40）与 `elish-meta` 依赖；`tools/rootfs/sync-package.py` 增加归属。
- [x] **启动控制系统服务**：新增 `rootfs/usr/local/bin/elish-boot-control`（PyGObject 系统 D-Bus 服务 `org.elish.BootControl1`：`GetStatus()` 只读、`SetRequest(s,b)` 经 polkit 后调用 `elish-next-boot request <target> [--reboot]`）、`elish-boot-control.service` 与 `multi-user.target.wants` 链接、D-Bus 策略 `org.elish.BootControl.conf`、polkit 动作 `org.elish.boot-control.set-request` 与 `50-elish-boot-control.rules`（`wheel` 组直接放行）；`elish-boot` 依赖增加 `python-gobject`/`polkit`/`dbus`/`systemd` 并 bump `pkgrel=2`。服务不切 A/B 槽、不刷分区，仅在显式 `reboot=true` 时重启。
- [x] **显示色彩 CLI 新增 `reset` 子命令**：`elish-display-color reset` 在单进程内恢复 original sRGB、关闭护眼/HDR、按需关闭 CABC 与纸质模式；扩展 reset 动作只调用一次，避免默认 5 秒脚本超时下连续启动 4–5 个 CLI 进程；修复 `cmd_mode`/`cmd_eyecare`/`cmd_paper` 在路径解析失败时继续执行的问题；`elish-display-color` bump `pkgrel=2`。
- [x] **扬声器音质预设只调现有 LADSPA 压缩器**：`standard`/`music`/`movie`/`voice`/`night`/`custom` 仅调整 Threshold/Ratio/Attack/Release/Knee/Limiter Release；所有预设保持 `Makeup=0 dB`、`Ceiling=-2 dB`，不提高 `PLAYBACK_DIGITAL_VOLUME=800`；写入用户级 `$XDG_CONFIG_HOME/wireplumber/wireplumber.conf.d/99-elish-speaker-profile.conf`（`override.node.filter-graph.rules`）并重启用户 `wireplumber`，无需 root。
- [x] **校验脚本与模拟测试**：新增 `tools/rootfs/check-panel-extensions.py`（manifest 校验、`qjs`/Node 语法检查、调用 `tools/rootfs/test-panel-extensions.cjs` 模拟宿主测试）与 `tools/rootfs/test-panel-extensions.cjs`（四扩展双语 `describe`、字段约束、动作冒烟、扬声器配置文件内容与长度、显示 reset 单次调用）。
- 主机验证（无设备操作）：`python3 tools/rootfs/sync-package.py` 与 `--check`、`python3 tools/audio/sync-package.py --check`、`python3 tools/rootfs/check-panel-extensions.py`（4 个 manifest + Node 语法 + 模拟测试 `all panel extension tests passed`）、`bash -n`、`py_compile` 通过；本机 `busctl --json=short call org.freedesktop.DBus ... GetConnectionCredentials` 验证 `a{sv}` JSON 形状（`{"type":"a{sv}","data":[{...:{type,data}}]}`）与扩展解析器一致；用假 `denialctl`/`colormgr`/`gdctl`/`gsettings` 验证 `elish-display-color reset` 在 Denial 与 GNOME 后端的调用顺序、缺失 ICC 时返回 1。主机无 `qjs`，QuickJS 实际宿主未测。
- 未验证/待确认：
  - **未在 elish 实机验证**：`elish-panel-extensions` 与 `elish-boot-control.service` 尚未构建/安装/发布到 `[elish]` 仓库；未验证 Denial 实际渲染、`denial-panel-js` 宿主、`org.elish.BootControl1` 的 D-Bus/polkit 鉴权、`busctl` 调用、用户 WirePlumber 片段重启生效、扬声器听感与 `systemctl --failed`。
  - 原有 GTK 充电/显示色彩应用与桌面入口当时按默认保留（2027-01-01 已按新需求删除并由扩展替代）；双系统页面保留“写入后立即重启”开关但仅在执行动作时重启；新增系统服务与 polkit 动作需用户确认是否接受；音频当时只允许调现有压缩器参数，2027-01-01 已按用户需求新增 10 段 EQ 插件。
  - 未重新构建包、未运行 `kupferbootstrap image build`、未发布 GitHub Release。

## 2026-12-31 自有包签名仓库、rootfs 组件包与音频插件（主机验证；旧系统迁移已实机验证）

- [x] **GPG 签名 `[elish]` 仓库（仅自有包，上游继续滚动）**：新增 `tools/repo/packages.txt`（45 个 pkgbase 的显式白名单，排除含设备提取 `fpcenu.*` 的 `firmware/sm8250-xiaomi-elish`、其他 SoC、实验 flavour、makedep/旧覆盖包）、`tools/repo/build-packages.sh`、`tools/repo/build-repo.py`（`check`/`build`/`publish`；每个包生成 `.sig`，`repo-add --sign --include-sigs` 签名 `elish.db`/`elish.files`，拒绝覆盖已存在 release；`upload/` 额外带 `elish-migrate.sh` 与 `SHA256SUMS`）与一键串联脚本 `tools/repo/release.sh`（同步检查 → 可选编译指定/全部白名单包 → 检查缓存 → 建库校验 → 发布；支持 `--tag`/`--no-build`/`--dry-run`，同名 Release 存在时在编译前退出）。发布标签不可变（`elish-repo-YYYY.MM.DD`）；`publish` 仅支持先 `--dry-run` 查看命令，本次未执行发布。设计/操作文档见 `tools/repo/README.md`。
- [x] **仓库签名密钥与设备信任根**：在主机 `~/.gnupg` 生成 `arch4elish Release Signing Key <release@arch4elish.local>`（指纹 `03B5395FDC850AAF3C25CF5B54A835F9B5078F19`，私钥不入库）；新增 `pkgbuilds/main/elish-keyring`（公钥 `elish.gpg`、`elish-trusted`、install 脚本用绝对路径初始化并 `pacman-key --populate elish`）。`rootfs/etc/pacman.conf` 新增 `[elish]`（`SigLevel = Required DatabaseRequired`），`rootfs/etc/pacman.d/elish-mirrorlist` 首次兜底 `releases/latest/download`。
- [x] **设备端更新器 `elish-update`**：`rootfs/usr/local/bin/elish-update` 通过 `releases/latest` 重定向解析最新标签（不走 GitHub API、拒绝非 `elish-repo-*`），校验 keyring 与 `/etc/pacman.conf` 含 `[elish]`，原子改写 `/etc/pacman.d/elish-mirrorlist` 为不可变标签 URL，`pacman -Sy` 验签数据库，旧同名音频覆盖包显式并入同一次 `pacman -Su --print` 预检与 `pacman -Su` 事务；首次迁移到组件包（未安装 `elish-meta`）时附加 `--overwrite '/etc/*' --overwrite '/usr/*'` 接管旧 rootfs 覆盖层文件；预检失败不升级任何包，日志写 `/var/log/elish-update.log`。
- [x] **`rootfs/` 拆分为组件包**：新增 `tools/rootfs/sync-package.py`（包归属表、`OVERLAY_ONLY` 与私有前缀、覆盖检查、`--check`）并生成 git 忽略的 `files/` 构建输入；新增 `pkgbuilds/main/elish-{base-config,boot,charge-control,display-color,sensors,fingerprint,network,clock,desktop,update,meta}`（`_mode=cross`、`_nodeps=true`），OOBE 专属 rootfs 文件归入现有 `elish-oobe`（`pkgrel=2`，依赖 `elish-desktop`），`elish-meta` 依赖全部组件包与三个音频插件（不含可卸载的 `elish-oobe`），`device-sm8250-xiaomi-elish-common`（`pkgrel=8`）依赖 `elish-meta`。`pacman`/`gdm`/`greetd`/`plymouth`/`denial`/`pipewire-alsa`/`iio-sensor-proxy`/`libssc` 等已归属上游包的文件与私有字体/`usr/share/qcom/`、历史预编译二进制保留为 overlay-only。音频真相源仍在 `rootfs/`，`tools/audio/sync-package.py` 增加 `sm8250.conf`、`61-elish-mic-format.conf`、`50-snd-soc-sm8250.conf` 并同步到 `device-sm8250-common`（`pkgrel=15`，含 `multi-user.target.wants/elish-speaker.service`）。
- [x] **音频百分比映射改为独立插件包**：删除 `pkgbuilds/main/{pipewire-pulse,wireplumber,libpulse}` 同名覆盖包（并清理 kupfer 缓存目录与本地仓库旧包），新增 `pipewire-elish-pulse`（补丁后的 `protocol-pulse`/`pulse-tunnel` 模块到 `/usr/lib/elish/pipewire-0.3/`，systemd user drop-in 设 `PIPEWIRE_MODULE_DIR`）、`wireplumber-elish-mixer`（`mixer-api` 到 `/usr/lib/elish/wireplumber-0.5/`，设 `WIREPLUMBER_MODULE_DIR`）、`libpulse-elish-preload`（版本化 `PULSE_0` 符号的 LD_PRELOAD shim，`environment.d/50-elish-libpulse-preload.conf`）；三者精确锁定上游版本（`pipewire`/`pipewire-pulse` `1:1.6.12-1`、`wireplumber` `0.5.21-1`、`libpulse 17.0+r134+g77d25a1e6-2`），上游 ABI 升级时由 pacman 依赖检查阻止整次事务。`README.md`、`docs/build-and-flash.md`、`docs/hardware.md`、`docs/speaker-volume-control.md` 已同步。
- 主机验证（迁移前；以下为构建/沙箱检查）：
  - `python3 tools/rootfs/sync-package.py --check`、`python3 tools/audio/sync-package.py --check` 通过；`bash -n rootfs/usr/local/bin/elish-update tools/repo/build-packages.sh tools/audio/test-volume-mapping.sh` 与 `python3 -m py_compile tools/repo/build-repo.py tools/rootfs/sync-package.py tools/audio/sync-package.py` 通过（主机未装 `shellcheck`）。
  - `kupferbootstrap packages build --arch aarch64 --force ...` 构建全部 18 个受影响包成功（`elish-keyring`/`elish-update` 在最后修改后已重建，产物内脚本与仓库源码 `cmp` 一致）；`tools/repo/build-repo.py check` 显示 45 个白名单包版本与 PKGBUILD 一致。
  - `tools/repo/build-repo.py build --tag elish-repo-2026.12.31 --force` 生成 `artifacts/elish-repo/`（45 个包 + 45 个 `.sig` + 数据库/签名 + `elish-migrate.sh` + `SHA256SUMS`，共 96 个上传文件、约 519 MiB）；`sha256sum -c SHA256SUMS` 全部成功（含 `elish-migrate.sh`，与源码 `cmp` 一致），`gpg --verify` 验证 `elish.db.tar.gz`、`elish.files.tar.gz` 与包签名均为指纹 `03B5395F…` 的完好签名。
  - 临时 pacman 根目录（`unshare -r`，aarch64 配置 + `pacman-key --populate --populate-from` 导入 `elish-keyring` 公钥/信任）执行 `pacman -Sy` 成功验签 `[elish]` 数据库，`-S --print elish-meta elish-base-config` 正确解析包元数据与缺失依赖；此前已用临时根验证 `pacman -Su --print`/`-Su` 显式目标可把高 pkgrel 同名包降级到仓库低版本，以及 `--overwrite '/usr/*'` 语法被接受。
  - `tools/repo/build-repo.py publish --tag elish-repo-2026.12.31 --dry-run` 通过（`SHA256SUMS` 全部成功，打印完整 `gh release create` 命令；未执行上传）；`tools/repo/release.sh --help`、非法选项（rc=2）、非法标签（rc=1）与 `--dry-run --no-build --tag elish-repo-2026.12.31` 全流程通过（本地重建签名仓库并打印发布命令，未上传）。
  - `kupferbootstrap image build`（`sm8250-xiaomi-elish-csot-fpc` + `denial`）成功生成 `root.img`（7.62 GiB）、`esp.img`（320 MiB）、`uefi.img`、两个模块 zip 与 `SHA256SUMS`；只读 `debugfs` 核对 `root.img` 内已安装 14 个 `elish-*` 包（含 `elish-keyring 2026.12.31-1`、`elish-meta 1.0-1`、`elish-update 1.0-1`、三个音频插件）、旧同名覆盖包已不存在、`/etc/pacman.conf` 含 `[elish]`、`/etc/pacman.d/gnupg/pubring.gpg` 含发布公钥指纹 `03B5395F…`、组件包文件与 `/usr/lib/elish/` 插件文件均在。构建后桌面 udisks2 曾自动挂载新 `root.img` 导致超级块变化、初始 `SHA256SUMS` 失配；已 `udisksctl unmount` 卸载 loop0 并重新生成 `SHA256SUMS`，`sha256sum -c` 全部通过，`dumpe2fs` 显示文件系统 clean。
  - 主机沙箱 `tools/audio/test-volume-mapping.sh`（独立 `XDG_RUNTIME_DIR`，使用主机 x86_64 测试模块）通过：`pactl` preload 与 `wpctl` mixer 在 10%/25%/50%/100% 映射一致（10%≈`0.01581`、25%=`0.0625`、50%=`0.25`、100%=`1.0`）；运行前后宿主机 PipeWire/WirePlumber PID 741/742/743 未变。
  - `rootfs/usr/local/bin/elish-update --help`、非法标签 `--tag bad-tag`（rc=1）、未知参数（rc=2）行为符合预期。
- [x] **旧系统迁移脚本 `tools/repo/elish-migrate.sh` 与实机迁移验证（2026-12-31）**：设备原为没有 `[elish]`、`elish-keyring`、`elish-update` 的老 Linux 系统（CSOT+FPC，Linux `7.3.8-NekoMake-ysarch-20261231`）。经用户授权通过 kShim 请求页写入 `uefi` 并从 Android 重启到 Linux，USB 网络为设备 `172.16.42.1` / 主机 `172.16.42.2`。脚本内嵌与 `pkgbuilds/main/elish-keyring/elish.gpg` 一致的公钥（`cmp` 通过），自动写入 keyring/信任文件、初始化并填充 pacman keyring、备份 `/etc/pacman.conf` 后插入 `[elish]`、写 mirrorlist、预检并执行完整事务（含旧同名音频覆盖包降级、首次 `--overwrite '/etc/*' --overwrite '/usr/*'`、显式目标 `elish-meta`），日志写 `/var/log/elish-migrate.log`；`--help`、`--dry-run`、非法参数（rc=2）、`--repo-url` 与 `--tag` 互斥（rc=1）均符合预期。
  - 实机命令：主机 `python3 -m http.server 8000 --bind 172.16.42.2 --directory artifacts/elish-repo/upload` 提供本地测试源（未发布 GitHub）；设备 `sudo bash /tmp/elish-migrate.sh --repo-url http://172.16.42.2:8000`。
  - 实机结果：`[elish]` 插入 `/etc/pacman.conf` 第 71 行（`SigLevel = Required DatabaseRequired` + Include），备份 `/etc/pacman.conf.elish-backup.20261231-185938`；`pacman-key --list-keys 03B5395F…` 可见发布密钥；旧 `pipewire-pulse`/`wireplumber`/`libpulse` 降级回 `1:1.6.12-1`/`0.5.21-1`/`17.0+r134+g77d25a1e6-2`；`elish-meta 1.0-1`、`elish-keyring 2026.12.31-1`、`elish-update 1.0-1`、三个音频插件、`device-sm8250-common 0.1-15`、`device-sm8250-xiaomi-elish-csot-fpc 0.1-8` 均已安装；rootfs 文件归属核对 `/usr/local/bin/elish-update`→`elish-update`、`/usr/local/bin/elish-charge-control`→`elish-charge-control`、`/usr/local/libexec/elish-qcom-rootfs`→`elish-sensors`、`/usr/share/kupfer-firstboot/denial-settings.json`→`elish-desktop`、`/usr/local/bin/elish-next-boot`→`elish-boot`；`elish-update --help` 正常；`systemctl --failed` 为空。
  - 发现并修复：迁移事务安装 `elish-update` 包时会用包内默认 `releases/latest/download` 覆盖刚写入的 mirrorlist；脚本已改为在事务后按 `--tag`/`--repo-url` 重写 mirrorlist，且 `build-repo.py build` 会把脚本一并放入 `upload/` 随 Release 分发。该 mirrorlist 保留修复与新增的 `elish.db` 可达预检仅通过静态检查，尚未二次迁移实机复测。
  - 本次未刷写新 `root.img`、未重启设备服务/桌面、未发布 GitHub Release。
- 未验证/遗留：
  - **尚未发布到 GitHub Releases**（未运行 `publish`）；**尚未在 elish 实机验证** 从真实 GitHub Release 运行 `elish-update`（`releases/latest` 重定向、签名数据库/包校验、完整 `pacman -Su` 更新）；新 `root.img` 已包含组件包与 keyring 初始化后的 `/etc/pacman.d/gnupg`，但尚未刷机验证首启、GDM/Denial、音频与指纹/传感器等实机行为。keyring 初始化、旧同名覆盖包降级、组件包接管 rootfs 文件已通过 `elish-migrate.sh` + 本地测试源实机验证（见上）。
  - 旧设备 `/etc/pacman.conf` 缺少 `[elish]` 时直接运行 `elish-update` 会拒绝；请先运行 `tools/repo/elish-migrate.sh`（或从最新 Release 下载），脚本会自动备份并插入该段。
  - `~/.cache/kupfer/pacman/aarch64/` 中仍残留 root 属主的旧同名覆盖包文件（已从本地仓库 DB 移除，未删除）；清理需 sudo。
  - BOE、Goodix、Linux 单系统（`uefi.img` 刷 `boot_b`）仍未在对应实机验证。

## 2026-12-31 首启 OOBE 改用上游预编译包（主机验证；未在设备验证）

- [x] **移除本地 `denial-oobe` 编译包**：删除 `pkgbuilds/gnome_mobile/denial-oobe/`（原固定提交 `506a3c5` 的 Rust 交叉编译 PKGBUILD），并从 `tools/repo/packages.txt` 白名单移除 `gnome_mobile/denial-oobe`（白名单 40 → 39 个 pkgbase）；清理 kupfer 缓存中的旧 PKGBUILD 与本地 `gnome_mobile` 仓库里的 `denial-oobe-0.1.0-*` 包，避免旧包遮蔽上游版本。
- [x] **接入上游 `[denial-apps-gpui]` 预编译仓库**：`pkgbuilds/repos.yml` 与 `rootfs/etc/pacman.conf` 新增 `[denial-apps-gpui]`（`SigLevel = Optional TrustAll`，`Server = https://github.com/minecraft1024a/denial-apps-gpui/releases/download/pacman-$arch`）。当前 aarch64 上游包为 `denial-oobe` / `denial-oobe-service` / `denial-panel` `0.1.0.r23.gc01adb3-1`（包内 `.PKGINFO` 的 `arch = aarch64`，`denial-oobe` 依赖 `denial-oobe-service`、`wayland`、`libxkbcommon`、`fontconfig`、`libxcb`、`libxkbcommon-x11`、`vulkan-icd-loader`；服务文件在 `denial-oobe-service` 包中）。
- [x] **kupferbootstrap 增加 `remote_only` 仓库**：`RepoConfig` 新增 `remote_only` 字段；`get_kupfer_distro(LOCAL)` 与 `get_kupfer_repo_names(local=True)` 跳过 `remote_only` 仓库（不创建/扫描本地空仓库），新增 `get_kupfer_repos()` 在构建 chroot 与设备 rootfs chroot 的 pacman 配置中把 `remote_only` 仓库映射为 HTTPS `Server`，因此镜像构建直接从 GitHub Release 下载上游包，无需本地预编译。
- [x] **`elish-oobe` 与清理脚本同步**：`elish-oobe` `pkgrel=3` 显式依赖 `denial-oobe-service`；`rootfs/usr/local/bin/elish-oobe-cleanup`（同步到 `elish-desktop` `pkgrel=2`）的检测与卸载循环加入 `denial-oobe-service`；`tools/rootfs/sync-package.py --check` 通过。
- 主机验证（无设备操作）：`kupferbootstrap` 配置解析后 `denial-apps-gpui` 仅出现在远程仓库列表，`get_kupfer_repos("aarch64")` 返回 `Server = https://github.com/minecraft1024a/denial-apps-gpui/releases/download/pacman-$arch`；下载 aarch64 上游包核对 SHA256 与数据库一致（`denial-oobe` `4e5cefa1…`、`denial-oobe-service` `e360b95d…`）；临时 pacman 配置（仅启用该仓库）`pacman -Sy` 与 `pacman -Si denial-oobe denial-oobe-service` 能解析版本、依赖与描述（缺失的 dbus/shadow/systemd 等由基础仓库提供）。
- [x] **`elish-update` / `elish-migrate.sh` 为旧设备补仓库块**：`elish-update`（`elish-update 1.0-2`）在检查 `[elish]` 后若 `/etc/pacman.conf` 缺少 `[denial-apps-gpui]`，先备份为 `/etc/pacman.conf.denial-apps-gpui-backup.<时间>`，再在 `[core]` 前插入同一仓库块（幂等；`--no-upgrade` 也会补齐）；`tools/repo/elish-migrate.sh` 同样处理并在 `--dry-run` 输出计划。主机用临时 pacman.conf 验证插入位置、备份与重复执行幂等性。
- [x] **发布新签名仓库 `elish-repo-2026.12.31.1` 并移除自有 `denial-oobe`**：`tools/repo/release.sh --no-build --tag elish-repo-2026.12.31.1` 发布成功，`releases/latest` 已解析到该标签；远端 `elish.db`/`elish.db.sig`/`elish-migrate.sh`/`elish-update-1.0-2` 校验和通过、GPG 签名验证通过，数据库与上传资产均不再包含 `denial-oobe-0.1.0-4`，`elish-oobe` 升级为 `1.0-3`、`elish-desktop` 为 `1.0-2`、`elish-update` 为 `1.0-2`。旧 Release `elish-repo-2026.12.31` 保留作为历史快照。
- 注意：设备端升级到该 Release 时，若设备仍运行旧版 `elish-update 1.0-1`，第一次执行只会把自身升级到 `1.0-2`；需要再执行一次 `elish-update`（或 `elish-update --no-upgrade`）才会补齐 `[denial-apps-gpui]` 仓库块。已安装本地 `denial-oobe 0.1.0-4` 的设备随后会在下一次完整更新中切换到上游 `0.1.0.r23.gc01adb3-1` 并拉入 `denial-oobe-service`。
- **实机验证（2026-12-31，CSOT+FPC，Linux `7.3.8-NekoMake-ysarch-20261231`）**：经授权从 Android 写入请求页 `uefi`（generation 9）重启到 Linux，SSH `yishan@172.16.42.1`；第一次 `sudo elish-update` 将 `elish-desktop 1.0-1→1.0-2`、`elish-update 1.0-1→1.0-2`（旧脚本尚未补仓库块）；第二次 `sudo elish-update --no-upgrade` 备份 `/etc/pacman.conf` 为 `/etc/pacman.conf.denial-apps-gpui-backup.20261231-204350` 并在 `[core]` 前插入 `[denial-apps-gpui]`（再次执行无新备份、块数仍为 1）；`sudo pacman -Sy` 成功拉取 `denial-apps-gpui` 数据库，`pacman -Si denial-oobe denial-oobe-service` 解析为 `0.1.0.r23.gc01adb3-1`（aarch64）。该设备 OOBE 已清理，当前未安装 `denial-oobe`/`denial-oobe-service`/`elish-oobe`，因此未复测旧 `denial-oobe 0.1.0-4` 的实际替换事务。

## 2026-12-31 构建加速：denial-oobe 改为 Rust 交叉编译

- [x] **kupfer `_mode=cross` 补齐 Rust 交叉编译环境**：`kupferbootstrap/src/kupferbootstrap/constants.py` 增加 `RUST_TARGETS`；`packages/build.py` 在 cross 模式导出 `PKG_CONFIG_SYSROOT_DIR`/`PKG_CONFIG_LIBDIR`/`PKG_CONFIG_ALLOW_CROSS`、`CARGO_BUILD_TARGET`、`CARGO_TARGET_<TRIPLE>_LINKER`/`RUSTFLAGS`（`--sysroot=/chroots/<target>`、目标库搜索与 `-rpath-link`）及 `CC/CXX/AR/CFLAGS/CXXFLAGS_<target>`，并从目标 chroot 同步 `usr/lib/rustlib/<triple>` 到原生 chroot（两边 `rust` 上游版本不一致时明确报错）。
- [x] **`denial-oobe` 改为 `_mode=cross`（`pkgrel=4`）**：`pkgbuilds/gnome_mobile/denial-oobe/PKGBUILD` 保持 `RUST_FONTCONFIG_DLOPEN=1`，按 `CARGO_BUILD_TARGET` 安装 `target/<triple>/release/{denial-oobe,denial-oobe-service}`。
- 验证（主机 x86_64，无设备操作；未在设备验证）：`rsync -a --exclude='.git' ./pkgbuilds/ ~/.cache/kupfer/pkgbuilds/` 后执行 `kupferbootstrap packages build --arch aarch64 --force gnome_mobile/denial-oobe`，`cargo build` 2m17s（总命令 7m25s，含 `clean_mode=true` 重置 chroot 与安装依赖），对比此前 qemu `_mode=host` 约 49 分钟；产物 `denial-oobe-0.1.0-4-aarch64.pkg.tar.xz`（SHA256 `430e7dcdd4df65ed97b483f64c545a1eeee9422a800419c382bf498727f38097`），aarch64 ELF、已 strip、动态依赖 `libxkbcommon.so.0`/`libgcc_s.so.1`/`libm.so.6`/`libc.so.6`/`ld-linux-aarch64.so.1`，最大 `GLIBC` 需求 `2.43`；在 `qemu-aarch64-static` + `QEMU_LD_PREFIX=build_aarch64` 下两个二进制 `--help` 正常。两个 chroot 的 `rust` 均为 `1:1.101.0-1`。`makepkg` 的 x86_64 `strip` 无法识别 aarch64 会打印警告，但二进制已由 rustc `strip=symbols` 去除符号。
- 注意：`clean_mode=true` 每次构建都会重置 chroot，频繁重建可在本机配置改 `build.clean_mode=false` 复用 chroot；并发运行多个 `kupferbootstrap packages build` 会互相重置共享 chroot。`denial-oobe 0.1.0-4` 已进入 2026-12-31 新构建的 `root.img`，但尚未替换设备上的 `0.1.0-3`（未在设备验证）。

## 2026-12-31 Linux 原厂快充曲线移植（内核 7.3.8-4，已实机验证 MiPPS/尾段）

- [x] **移植原厂 k81 充电曲线到 Linux 内核**：基于 Android 原厂 DTBO/FDT 与 `xiaomi-elish-kernel`（`elish-r-oss` `52a2f1808`）只读分析，新增 `0039-power-elish-smb5-fv-recharge-iterm.patch`（SMB5 非 FFC 4.45 V 浮充、4.40 V 复充、180 mA 截止、FCC 8 A 钳位、可写 FV/FCC 属性）与 `0040-power-elish-k81-charge-profile.patch`（SC8551 管理器 k81 电压阶梯、JEITA 温区与滞回、4.48 V FFC、CV taper 2.4 A 退出、双泵阈值、极端温度停充、双电量计低温取较冷电芯）；详见 `docs/hardware.md`。未移植原厂 16 档 PPS 热表；7.3.8 基线已含内核态 MiPPS 认证（`CONFIG_TYPEC_TCPM_XIAOMI_MIPPS=y`），`batterysecret` 默认不打包。
- [x] **主机验证**：`0001`–`0040` 在干净 `linux-elish-7.3.8` 基线按 `patch -Np1 --forward --batch --fuzz=0` 全部应用，结果与开发树逐字节一致；`kupferbootstrap packages build --arch aarch64 --force linux/sm8250` 构建成功，产物 `linux-sm8250 7.3.8-3` 与修复后的 `7.3.8-4`（均为 `7.3.8-NekoMake-ysarch-20261231`），`qcom_smbx`/`sc8551_cp_manager`/`dual_fuel_gauge_class` 无编译告警。
- [x] **实机验证（2026-12-31，CSOT+FPC，Linux `7.3.8-NekoMake-ysarch-20261231`）**：安装 `linux-sm8250 7.3.8-3` 后接原装 67 W 充电器发现 `sc8551_cp_manager` 的 `eff_fcc=0`、泵空转、仅约 8 W；根因是 `0040` 调用 `sc8551_cpm_limits_for_zone()` 时漏传 `&eff_fcc_ua`（未初始化）。修复并重建 `7.3.8-4` 后：`dmesg` 显示 `qcom,pmic-typec ... MiPPS authentication passed`；`sc8551-master online=1`、PPS 8.0–11.0 V/6.1 A 协商成功；debugfs `thermal` 显示 `jeita_zone=5 eff_fv=4480000 eff_fcc=10800000`。高 SOC（95%）下 `VBAT` 很快到 4.511 V，触发 `>= FV+20 mV` 保护交回 SMB5 做 CV/尾段，实测输入约 8.84 V/1.8 A（约 15.7 W）、电池约 4.429 V/2.4 A（约 10.6 W），随后电流递减；这是高电量尾段的预期行为。低 SOC 下的 67 W 峰值与电压阶梯切换尚未实测，需要将电量降到约 50% 以下再接原装充电器复测。
- [x] **充电曲线可调扩展（7.3.8-5，主机编译与实机验证均通过）**：新增 `0041-power-elish-charge-curve-knobs.patch`（电压阶梯/taper/topoff/recharge/lowp/FV/FCC 独立 debugfs 旋钮与 DT seed，只读 `state` 含 `fcc_source`）、`0042-arm64-dts-qcom-elish-board-thermistors.patch`（PM8150/PM8150B/PM8150L 9 个原厂 100 kΩ 热敏 ADC-TM5 thermal zone 与 `wifi_therm` GPIO5 bias-high-impedance，`cp-manager` 接 `ADC5_CHG_TEMP` 为 `chg_temp` IIO）、`0043-power-elish-jeita-thermal-table.patch`（JEITA 阈值/分区 FCC/FV 旋钮、16 档 `thermal_fcc_pps` 热表、`thermal_auto`/`thermal_level`/`thermal_temp_table`/`thermal_hyst`/`thermal_sensors` 多传感器取 max + 滞回自动档，`thermal` 输出扩展）。只提供 debugfs 原语与文档示例，不内置 profile 预设、不持久化，不改 `rootfs/` 充电控制脚本；默认 `thermal_auto=0` 保持 7.3.8-4 行为。主机验证：`0001`–`0043` 按序应用，`kupferbootstrap packages build --arch aarch64 --force linux/sm8250` 成功，产物 `linux-sm8250-7.3.8-5-aarch64.pkg.tar.xz`（SHA256 `987db75b700984c8536fdafa16d2cd874a6458a869a54215ead7bcbc9f0df8cc`），4 个 elish DTB 含全部新 thermal zone 名与 `chg_temp`，`sc8551_cp_manager.o` 无告警。实机验证（2026-12-31，CSOT+FPC，`uname -r 7.3.8-NekoMake-ysarch-20261231`，`linux-sm8250 7.3.8-5`）：9 个板级 thermal zone 全部注册（总 40 个），`skin_therm=30833`/`skin_msm_therm=25917`/`battery=25000`/`chg_temp=25873`（m°C）；`thermal` 默认 `auto=0 level=0 raw=0 hyst=20 max_temp=298 fcc=12400000`、`eff_fcc=10800000 fcc_source=step`；手动 `thermal_level=5` → `eff_fcc=6000000 fcc_source=thermal`；自动档临时阈值表触发 `level=7/fcc=5A`、降档 7→6、滞回保持 level 5（`raw=4`）；非法 15 值 `thermal_fcc_pps` 写入 `EINVAL` 保留旧表；`jeita_zone4_max=300` → `jeita_zone=4 limited=1 eff_fv=4450000`，非法 JEITA 顺序 `EINVAL`；测试后恢复默认，`systemctl --failed` 为空。待验证：真实温升下的自动档与 48 °C 温区、低 SOC 67 W 峰值/阶梯；Android vendor 热配置与阈值回填见下条 7.3.8-6。
- [x] **回 Android 只读采集 vendor 热配置并回填阈值表（7.3.8-6，主机编译与实机验证均通过）**：2026-12-31 通过 `sudo elish-next-boot request android --reboot` 切回 Android（内核 `4.19.157-perf-g0d29f5666bff`），只读采集 `/vendor/etc`、`/data/vendor/thermal/decrypt.txt`、运行态 sysfs 与 `mi_thermald` 二进制（未改动 Android 分区）。实际运行 `mi_thermald`；正常启动使用 `decrypt.txt` 的 `[MONITOR-BAT]`（sensor/device=`battery`，trig `39000 40000 41000 42000 43000 45000 47000 49000`，clr `37000 39000 40000 41000 42000 43000 45000 47000`，target `301 502 703 904 1105 1208 1210 1414`），`thermal-chg-only.conf` 仅在 `ro.bootmode=charger` 使用。反汇编确认 `generic_set_level` 按 `screen_state` 取 `target/100`（亮屏 3/5/7/9/11/12/12/14）或 `target%100`（熄屏 1/2/3/4/5/8/10/14），写入 battery cooling device → `charge_control_limit`/`system_temp_level` 0..16 → `thermal_fcc_pps_cp` 16 档表；Android 传感器映射为 `battery`↔`battery`、`charger_therm0`↔`wireless_therm`、`conn_therm`↔`conn_therm`、`cpu_therm`↔`skin_therm`、`quiet_therm`↔`pa_therm1`、`backlight_therm`↔`pa_therm2`、`flash_therm`↔`wifi_therm`。回填 `0043` 默认 `thermal_temp_table = 0 390 390 390 400 400 410 410 420 420 430 430 450 490 490 550`（保守亮屏档位；level 15 保留 55 °C / 0.3 A 兜底）、`thermal_sensors = battery`、`thermal_hyst = 20`，`thermal_fcc_pps` 不变，`pkgrel=6`。主机验证：`0001`–`0043` 按序应用，构建 `linux-sm8250-7.3.8-6-aarch64.pkg.tar.xz`（250,055,716 B，SHA256 `cf71bdea9cd99627d94ec91338521ae6b1ae7942f255eee2ba37d7aede509249`）成功。实机验证（CSOT+FPC，`uname -r 7.3.8-NekoMake-ysarch-20261231`，`linux-sm8250 7.3.8-6`）：默认表/传感器/`hyst=20`/`auto=0`/16 档 FCC 全部符合；`thermal` 输出 `sensors: battery=252 missing=none`，与 `battery` thermal zone `25200 m°C`、power_supply `temp=252` 一致；`thermal_auto=1`（25.2 °C）为 `raw_level=0 level=0 fcc=12400000`，临时将前 3 档阈值改 250 触发 `raw_level=3 level=3 fcc=8000000 eff_fcc=8000000`，恢复默认表后回到 `raw_level=0 level=0 eff_fcc=10800000`；测试后恢复 `thermal_auto=0` 与默认表，`systemctl --failed` 为空。待验证：真实电池升温 >39 °C 的自动降流与熄屏档位。
- [ ] **待实机复测**：真实充电/发热场景下自动档温升降档与 48–58 °C 温区行为；以及低电量（约 50% 以下）原装 67 W 充电器的峰值功率、3.35/4.20/4.45 V 阶梯切换、CV taper 与 180 mA 截止、JEITA 温区/停充行为。
- [x] **原厂 16 档 PPS 热表（7.3.8-6 默认值已实机验证，真实温升降档待测）**：原厂 `qcom,thermal-fcc-pps-bq` 16 档 PPS FCC 上限（`12.4/10/8.8/8/7/6/5.6/5/4/3/2.5/2/1.4/1/0.7/0.3 A`）已作为 `thermal_fcc_pps` debugfs 项与 DT `thermal-fcc-pps-microamp` 接入 `sc8551_cp_manager`，与 JEITA/电压阶梯取 `min()`；Linux 侧温度源默认按原厂 `MONITOR-BAT` 只取 `battery`（缺失回退电量计温度）+ 原厂亮屏档位阈值表 + 20 deci-°C 滞回，可选自动档 `thermal_auto`（默认关闭）。原厂 `mi_thermald` 正常配置 `MONITOR-BAT` 阈值/编码与传感器映射已采集并回填（见上条 7.3.8-6）；熄屏档位与真实电池升温 >39 °C 的自动降流待实测。
- [ ] **计划/备选：`batterysecret`（闭源，默认不带上）**：原厂 `/vendor/bin/batterysecret`（29,416 B，SHA256 `4e9b3d0ee2da85503c13f3e9ae99eb61a804a49be6bf69ba81e00ad676ff9895`）是 Android 用户态守护进程，负责 Mi-PD UVDM 挑战应答与电量计 `authentic` 验证；它只存在于设备 Android vendor 分区，不在标准 Arch/ALARM 仓库。**默认构建、rootfs、镜像和发布包都不要带上，也不要提交二进制**；7.3.8 基线内核已有 `CONFIG_TYPEC_TCPM_XIAOMI_MIPPS=y` 内核态 MiPPS 认证（`drivers/usb/typec/tcpm/tcpm-mipps.h`），2026-12-31 实机已确认原装 67 W 充电器 `MiPPS authentication passed`，因此 MiPPS 路径无需 `batterysecret`。只有确需其电量计 `authentic` 逻辑或内核认证回退时才按显式选项从 Android 槽临时提取并在设备侧部署，绝不默认启用。

## 2026-12-27 恢复模式直通（已实机验证）

- [x] **修复合体 boot 进入 Recovery 被拦在 kShim 菜单**：实测 elish 的 ABL 不提供任何 recovery bootmode 标记（recovery 与普通启动的 `/chosen/bootargs`、`pureason` 完全相同，只有 misc BCB 不同），recovery 请求只写在 misc BCB，kShim 无块设备驱动读不到。可用信号是 `androidboot.force_normal_boot=1` 只在普通 Android 启动时出现。kShim 现在识别到 recovery 启动后忽略请求页、SDAM 保存路线和菜单，直接交还原厂内核入口，由 boot ramdisk 依 BCB 进入 recovery；同时兼容 `bootmonitor.bootmode=recovery`、`androidboot.mode=recovery`、`androidboot.force_normal_boot=0` 这些显式写法，充电逻辑未改。
- 实机验证（CSOT+FPC，Android 13 / MIUI 14 `RKQ1.211001.001`，TWRP，内核不变）：`adb reboot recovery` 跳过菜单直接进 TWRP（`chosen/kshim,diag` 为 `gui=-1`，修复前为 `gui=0` 先显示 5 秒菜单）；保存 `uefi` 请求页（generation 1）后 `reboot recovery` 仍进 TWRP，请求页 `request_valid=yes/request_target=uefi` 未被消费，随后普通启动按请求页进入 Linux。
- 产物：4 MiB runtime SHA256 `82743138f93b3a867591acbdc008f0c7949c42976b45ec39979d9ba06c536f29`；模块 zip `elish-uefi-boot-{magisk,ksu}-v1.0.0.zip` SHA256 `71371444de15fd9e68501f10a20384da2fb037f486886345d7ef7bcdb3364950`（Magisk 版已实机安装验证）。
- 未验证项：冷启动插充电器的充电路径、KernelSU 版本模块、BOE/Goodix 变体。

## 2026-12-27 发布 v2026.12.27（内核 7.3.8 + OOBE 首启）

- [x] **镜像重建并发布**：以 `denial-oobe 0.1.0-3`（上游 `506a3c5`）、`elish-oobe 1.0-1`、`flavour-denial 1.0-9`、`linux-sm8250 7.3.8-2` 重建 CSOT+FPC 变体镜像；产物为 `root.img`（8 179 892 800 B，zstd `--long=27 -19` 分卷 1800 MiB）、`esp.img`（320 MiB FAT32 4K 扇区）、`uefi.img`、`elish-uefi-boot-{magisk,ksu}-v1.0.0.zip` 与 `SHA256SUMS`。
- [x] **发布前镜像内核对**（`debugfs` 只读导出，无需挂载）：`/var/lib/pacman/local` 含 `denial-oobe-0.1.0-3`、`elish-oobe-1.0-1`、`greetd-0.10.3-2`、`sway-1:1.12-4`、`flavour-denial-1.0-9`、`linux-sm8250-7.3.8-2`；`/usr/bin/denial-oobe` SHA256 `a9178f0d2bc85005a6fe774ad7a69da6648913840ccde7225490f5604a10215f`，`GLIBC` 需求上限 `2.43`，解释器 `/lib/ld-linux-aarch64.so.1`；`/etc/passwd` 无 uid ≥1000 的普通用户（首启走 OOBE）；`/etc/denial-oobe/config.toml` 为 `steps.updates = false`。ESP 内 `Image`（49 086 976 B）、`elish-csot-fpc.dtb`、`initramfs-linux.img`、`EFI/BOOT/{BOOTAA64.EFI,grub.cfg}` 齐全。
- [x] **构建链修复**：`pkgbuilds/boot/android-bootimg-updater/PKGBUILD` 中 `update-bootimg.sh` 的 `sha256sums` 自 12-26 起即为错误值（`f7a6ab5b…`），本次全量预检暴露后修正为 `d6692598bdd96ffec5484bc1ffc48db6493b8e43a4ee040c115f09754813d00e`。`denial-oobe` 源文件名改为带 commit（`denial-apps-gpui-$_commit.tar.gz`），避免 `pkgver` 不变时复用同名旧 tarball 导致 `Failed to setup sources`。
- 已知遗留：`pkgbuilds/linux/{msm8916,sdm670,sdm845}/extra_config` 三个软链接指向的 `common/linux/extra_config` 校验和与实际文件不符（`7703246944…` vs `8f0d3bce…`），这些 SoC 包不参与 sm8250 构建，暂未改动。
- 未验证项：`denial-oobe` 仍是主机交叉编译临时包（正式 `_mode=host` chroot 包待补）；BOE、Goodix、Linux 单系统（`uefi.img` 刷 `boot_b`）未在对应实机验证。

## 2026-12-27 首启 OOBE 接入（已实机验证）

- [x] **首启改为 `denial-oobe` 创建用户**：`kupferbootstrap` 增加 `profiles.default.skip_create_user`，镜像不再预创建 `user` 账号；`gdm.service` drop-in 用 `/usr/local/bin/elish-display-manager` 包装，检测不到普通用户时启动 greetd → `/usr/local/bin/elish-greeter-session` → `sway -c /etc/sway/oobe.conf` → `/usr/bin/denial-oobe`。`rootfs/etc/sway/oobe.conf` 已修正竖屏旋转与触摸映射（实机触摸/方向验证通过）；`rootfs/etc/denial-oobe/config.toml` 保持 `steps.updates = false`（暂不启用更新步骤）。
- [x] **OOBE finish 与用户初始化**：`rootfs/usr/local/bin/elish-oobe-finish` 调用共享 `/usr/local/bin/elish-provision-user` 部署 dotfiles、fish 与 Denial 默认设置后 `exit 0`，不再 `exec denial-session`，由 greetd/GDM 完成交接；`elish-firstboot` 也改为对首个普通用户调用同一脚本。传感器/colord/指纹 polkit 规则从 `subject.user == "user"` 改为 `subject.isInGroup("wheel")`。
- [x] **OOBE 完成后卸载 OOBE 栈（2026-12-27 实机验证）**：新增 `elish-oobe` 元包（依赖 `denial-oobe`、`greetd`、`sway`）并加入 `profiles.default.pkgs_include`；`flavour-denial` 升到 `pkgrel=9`，移除对 OOBE 栈的依赖。`elish-display-manager` 在检测到普通用户后先执行 `/usr/local/bin/elish-oobe-cleanup`：卸载 `elish-oobe`/`denial-oobe`/`greetd`/`sway`，删除 `greeter` 用户/家目录、`/etc/greetd`、`/etc/denial-oobe`、`/etc/sway/oobe.conf`、OOBE 专用 polkit/sysusers/tmpfiles 与 helper 脚本，再交给 GDM。`/etc/tmpfiles.d/elish-wayland-sessions.conf` 同时保留 `sway.desktop` 删除兜底，确保 GDM 不显示 Sway 会话；`sway` 二进制仅用于 OOBE 宿主，不再作为 GDM 会话暴露。实机（CSOT+FPC，内核 `7.3.8-NekoMake-ysarch-20261226`）走完 OOBE 后 `denial-oobe`/`elish-oobe`/`greetd`/`sway` 均已从 pacman 移除，`/usr/share/wayland-sessions` 只剩 `denial.desktop` 与 `gnome.desktop`，`/etc/sway`、`/etc/greetd`、`/home/greeter` 已删除，`display-manager.service` 指向 `gdm.service` 且 GDM 处于 `active`（`gnome-shell --mode=gdm` 停在登录页）。**发现并修复**：`userdel greeter` 原先在 greetd 重启出的 greeter 会话仍存活时执行，必然失败并残留 uid 963 用户；现已把删除逻辑移到包卸载之后，并先 `loginctl terminate-user greeter` + `pkill -u greeter` 再 `userdel`，设备上用新脚本复跑一次后 `id greeter` 报无此用户。
- [x] **实机观察（未构成缺陷）**：OOBE 首帧出现前触摸约有数秒无响应，界面出现后触摸与方向正常（`output DSI-1 transform 90` + `input "type:touch" map_to_output DSI-1` 生效），判断为首帧/着色器预热延迟；`sway` 启动时会打印 `failed to execute 'swaybg'`（镜像未装 `swaybg`），非致命。
- [x] **`denial-oobe` 改为源码构建**：`pkgbuilds/gnome_mobile/denial-oobe/PKGBUILD` 从固定 fork 提交的 GitHub tarball 构建 `denial-oobe` 与 `denial-oobe-service`，服务文件与许可直接取自源码树，不再打包本地预编译二进制。2026-12-27 已更新到 fork 提交 `506a3c5923e0ef3b9b7ffbe2e61c9b4a811fb58e`（tarball SHA256 `93a0dbc1ba6e28569fd165cdb5970cf93f4b1117122c197e361ccf973c834380`，`pkgrel=3`，含 `8a74951` 底部手势条 OSK、`74c9937` locale1 数组修复、`5771667` 手势条键盘、`506a3c5` 账号名/显示名说明与密码明文切换；`config.schema.json` 未变，与现有 `config.toml` 兼容）。ELF 仅动态依赖 `libxkbcommon.so.0`、`libgcc_s.so.1`、`libm.so.6`、`libc.so.6`（fontconfig/wayland 走 dlopen）。**注意**：发布镜像中的 `denial-oobe 0.1.0-3` 仍由主机交叉编译（glibc 2.43 库目录重链接，最大需求 `GLIBC_2.43`，二进制 `a9178f0d…`/`5764b0cb…`，包 SHA256 `dc6fad00…`）后临时打包，不是本地 aarch64 chroot `_mode=host` 原生产物；`f2e490f8` 曾在 chroot 中构建成功（`denial-oobe-0.1.0-1`，qemu 下约 49 分钟），正式替换包待后续补构建。首次交叉编译误链接宿主机 glibc 2.44 导致设备报 `GLIBC_2.44 not found`，已修正为 chroot glibc 2.43 目录。`elish-oobe-1.0-1`（SHA256 `e1565e96…`）与 `flavour-denial-1.0-9`（SHA256 `466ac50a…`）也已在本地构建成功。

## 2026-12-26 收尾（kShim + UEFI 双系统迁移与实机验证）

- [x] **启动链迁移到 kShim + UEFI**：合体 Android 活动槽 boot（原厂 Android kernel/ramdisk + kShim 选择器 + UEFI BootShim/FD）→ kShim FreeExec → UEFI → GRUB `BOOTAA64.EFI`（内嵌 `grub.cfg`）→ FAT32 ESP 中的 `Image` / `elish-<variant>.dtb` / `initramfs-linux.img` → `linux` 分区 rootfs（`LABEL=kupfer_root`）。UEFI 素材固定自 `lgs3137/xiaomi-elish-linux` commit `84a638e0b5a347f4a8eff34820e2f1871f7f3412`（`boot-elish.img` SHA256 `cea42343d841527272d913356fe6ba709a9df591e2741e49faf5f044f0dfef1c`，`BOOTAA64.EFI` `1a528994733e1fe64ea09519c3e8f7b4c07288a773e98c04d95d523a30b0f5f4`）；ESP 使用 FAT32 + 4096 B 逻辑扇区（默认 320 MiB，设备 476 MiB，下限 260 MiB）。
- [x] **请求页与切换**：合体 boot manifest 内预留 2 × 4 KiB 请求页（magic `ELISHREQ` + version + target + generation + flags + CRC32），两页取最高有效 generation，损坏回退另一页；优先级为有效请求页 > 菜单触摸/音量键临时选择 > SDAM 上次选择 > manifest 默认项（首次安装默认 Android），`auto` 不覆盖。Android 侧 Magisk 模块 `action.sh` / KernelSU 原生 WebUI 写请求页；Linux 侧 `/usr/local/bin/elish-next-boot`（`status`/`request android|uefi|auto`）写同一请求页，均只写 4 KiB 并 fsync。实机在 Android 写 `uefi` gen5 第 0 页进入 UEFI、Linux 写 `android` gen6 第 1 页重启约 20 秒进入 Android，并完成 3 轮 Linux ↔ Android 往返（`ANDROID_READY` 约 43s，`LINUX_SSH_BACK` 约 40–43s）。2026-12-26 晚间行为调整为：有效请求页（`android`/`uefi`）直接跳过菜单启动对应目标，`auto`/无效请求页才显示菜单；`elish-next-boot` 默认路径增加 root/sudo 检查（普通用户直接提示 sudo）。同日晚间实机验证（CSOT+FPC，内核 `7.3.8-NekoMake-ysarch-20261226`）：默认/无请求与 `auto` 启动 `kshim,diag` 为 `gui=0`（菜单正常显示，Android 约 43 秒）；Android 模块 CLI 写 `uefi` 后重启约 30 秒 Linux SSH 可用；Linux 端普通用户运行新版 `elish-next-boot status` 输出 sudo 提示，`sudo elish-next-boot status` 正常读取，`sudo elish-next-boot request android --reboot` 后 Android 约 31 秒启动且 `kshim,diag` 为 `gui=-1`（未进入菜单），`request auto` 后恢复 `gui=0`。
- [x] **Android 模块与还原**：`elish-uefi-boot-{magisk,ksu}-v1.0.0.zip` 安装时备份当前槽原厂 boot 到 `/data/adb/elish-uefi-boot/boot${SLOT}.img`（附 `.sha256`），生成合体 boot 写回当前槽并回读校验；默认 Android、菜单 5 秒。实机验证 Magisk 安装成功、默认 Android 正常启动、`elish-boot-repack restore` 逐字节还原原厂 `boot_a`（SHA256 与备份一致）后进入原厂 Android，随后重装模块恢复合体 boot。模块实际 `uninstall.sh` 触发路径尚未单独实机验证（还原工具路径已实测）。
- [x] **ESP / GRUB 修复**：`BOOTAA64.EFI` 是 `grub-mkstandalone` 生成、内嵌固定大小 `boot/grub/grub.cfg` 的镜像，外部 `EFI/BOOT/grub.cfg` 不生效；首次 UEFI 启动报 `/elish-csot.dtb not found`。已在 `kupferbootstrap` 的 `uefi.py` 增加 `patch_grub_standalone_config()`，构建时与设备端 `update-bootimg` 均等长原地替换内嵌 tar 中的 `grub.cfg`（换行填充）。重刷 `esp.img` 后 UEFI → GRUB → Linux 启动成功，SSH `user@172.16.42.1` 可用，`/boot` 挂载 `/dev/sda35 vfat rw,noatime`，`systemctl --failed` 为空；设备端 `update-bootimg` 幂等更新已实机验证（`BOOTAA64.EFI`、外部 `grub.cfg`、`Image`、DTB 哈希均保持不变）。
- [x] **旧 A/B 原地迁移**：保留 `linux` 分区与 `/home/user`，先在 Android 下离线更新旧 Linux rootfs（`/etc/fstab` 改为 `LABEL=ESP /boot vfat rw,noatime 0 0`、部署新 `elish-next-boot`/`update-bootimg`/去掉 `deviceinfo_flash_kernel_on_update` 的 `deviceinfo`），再 `fastboot flash esp` 刷入新 ESP，回 Android 安装模块；未重刷 `root.img`。
- [x] **软重启延迟/卡死修复（`iio-sensor-proxy` 关机超时）**：根因是 `iio-sensor-proxy` 开机后约 33 秒阻塞在同步传感器初始化（SDSP registry 未就绪，期间不处理 SIGTERM），且 `PartOf=hexagonrpcd-sdsp.service`/`After=hexagonrpcd-sdsp.service` 使关机需先等它退出，unit 默认 `TimeoutStopSec=90s` 导致刚启动就重启等待 28–30 秒甚至更久。`rootfs/etc/systemd/system/iio-sensor-proxy.service.d/10-hexagonrpcd.conf` 增加 `TimeoutStopSec=2s` 并已部署设备（`systemctl show` 确认 `TimeoutStopUSec=2s`）。修复后 5 轮「SSH 一上线立即请求重启」全部成功，`LINUX_SSH_BACK` 分别为 43s、44s、42s、49s、48s；`journalctl -b -1` 显示关机请求后约 2 秒 `iio-sensor-proxy.service: State 'stop-sigterm' timed out. Killing.` 后正常停止 `hexagonrpcd-sdsp`。
- [x] **kShim 菜单触摸（NT36523，2026-12-26 实机验证）**：修复 `CrQupResources` 结构体越界导致 GPIO10（SCLK）被误写成 `0x00c3`；QUP4 SE4 引脚映射改为 GPIO8 MISO / GPIO9 MOSI / GPIO10 SCLK / GPIO11 CS，TLMM 偏移按 SM8250 `pins_8250` 表（`0x908000`–`0x90B000`、GPIO39 `0x527000`）；实现 NT36523 固件下载（bootloader reset → hw CRC → 分块 SRAM 写入 → auto-copy → FW CRC → boot ready → 等待 `RESET_STATE_REK 0xA1`），成功到达 `fw_state=0xA3`。合体 boot 同时携带 CSOT / BOE 两份 192 KiB 固件（manifest `Blob`：`Firmware-csot` / `Firmware-boe`），kShim 运行时按 `/chosen/bootargs` 的 `msm_drm.dsi_display0=`（`k81_42_02_0a`→CSOT，`k81_35_02_0b`→BOE）选择，DT compatible/model 回退。触摸中断为短脉冲，菜单帧循环约 30 ms 会漏掉边沿，改为 `kshim_nvt_poll()` 每帧无条件读取事件缓冲；Atlas 行允许触摸点击直接 `KshimConfirmIndex()` 确认。实机（CSOT+FPC，内核 `7.3.8-NekoMake-ysarch-20261226`）：触摸点击菜单 **UEFI** 行约 20 秒进入 UEFI/Linux，随后已恢复默认 5 秒超时并重新写入最终 runtime/双固件合体 boot，Android 重启约 34 秒正常启动。当时模块 zip（`elish-uefi-boot-{magisk,ksu}-v1.0.0.zip`）SHA256 `bcca95f53d7795bc6c5a5ce2a22a4c218d9a7ec8887cdc495a985aa792bcae3d`；充电模式更新后的模块 zip SHA256 `6a32b149beac2ab8892d71a63434d0fd4896db3b4e9cb324d385f77709b8b9a5`；有效请求页跳过菜单与 sudo 检查更新后的模块 zip SHA256 `a99de0933b6cab34a194e155b8a6b7f6747b8f72c47877c7b86ddf32438f0b6c`；BOE 触摸固件选择尚未在 BOE 实机验证。
- [x] **kupferbootstrap 精简为构建链**：`image build` 自动叠加仓库 `rootfs/`，默认输出 `root.img`、FAT32 `esp.img`、`uefi.img`、模块 zip 与 `SHA256SUMS`；移除 `full.img`/旧 `boot.img` 与 `image flash`/`image boot`。`update-bootimg.sh` 改为只更新 ESP `/boot`；`base-kupfer` fstab 改为 `LABEL=ESP /boot vfat`；`device-sm8250-xiaomi-elish` 删除 `deviceinfo_flash_kernel_on_update`；`tools/fetch-uefi-assets.sh` 固定下载并校验 UEFI 素材。
- [x] **充电启动自动进 Android 充电页面（2026-12-26）**：kShim 检测到 `androidboot.mode=charger`（bootargs / bootconfig / initrd 尾部）、SDAM restart reason 4 或 PMIC PON 充电启动原因时，跳过菜单、请求页与 SDAM 上次选择，直接启动 manifest 中的 Android 基镜像，由 Android 自带充电页面显示；PON 检测排除电源键（KPDPWR）与硬复位（HARD_RESET）触发，无 Android 基镜像时保留内置充电界面回退。正常重启实机验证：`kshim,diag` 显示 `gui=0`、默认 Android 约 44 秒 `sys.boot_completed=1`；冷插电充电启动路径待实机复测。
- [ ] **待验证**：BOE 面板是否可直接复用 `boot-elish.img` 的 CSOT UEFI DTB，以及 BOE 触摸固件运行时选择（`Firmware-boe`）在 BOE 实机是否正常；Goodix 变体；Linux 单系统 `uefi.img + esp.img + root.img`（上游方式刷 `boot_b` 并切 B 槽）；模块实际卸载脚本路径；新启动链下 Plymouth 开机画面显示；关机插电的充电启动自动进入 Android 充电页面。以上均未在对应实机验证。

## 2026-12-26 收尾（内核 7.3.8-2 / 显示色彩 / 扬声器 / 充电 / 启动修复，B 槽实测）

- [x] **内核迁移到 7.3.8（`linux-sm8250 7.3.8-2`）**：以参考仓库 7.3.8 为基线，补丁重排为 `0001`–`0038`（参考 `0001`–`0034` + 本仓库 `0035` rmtfs、`0036` haptics、`0037` CS35L41 PUP retry + 新增 `0038` nt36523 follower 修复）；合并配置并关闭 ThinLTO（`CONFIG_LTO_NONE=y`）。实机验证显示色彩/HDR/CABC/60Hz、8/8 CS35L41 校准、麦克风录音（样本 `diagnostics/elish-mic-test.wav`）、充电控制、传感器、FPC 指纹识别、相机 RAW、Wi-Fi/BT 派生 MAC 均正常。
- [x] **首次重启黑屏根因修复（`0038-input-nt36523-remove-panel-follower-on-probe-failure.patch`）**：`nt36523` probe 超时路径释放 `ts` 后仍保留 panel follower，面板 prepare 遍历到 `funcs == NULL` 触发 Oops。改为显式 `drm_panel_add_follower()` 并在 probe 失败/`remove()` 时解除 follower。`7.3.8-2` 连续 3 次启动（其中 2 次走到 probe timeout 路径）及重新刷机后均为 0 Oops，触摸屏 `NVTCapacitiveTouchScreen` 正常注册。
- [x] **`usb-tethering` 启动失败修复（`0.1-7`）**：service 增加 `ExecStartPre=/usr/bin/modprobe libcomposite`，实机验证 `usb0 UP`、`unudhcpd` active、`systemctl --failed` 为 0。
- [x] **`rootfsresize` 首启不扩容修复（`mkinitcpio-kupfer-hooks 0.2-4`）**：设备 initramfs 阶段无 RTC、时钟为 1970，`e2fsck` 因 `E2F_FLAG_TIME_INSANE` 不更新 `s_lastcheck`，导致 `s_lastcheck < s_mtime`，`resize2fs` 报 `Please run 'e2fsck -f ...' first.`。hook 增加 `/dev/kmsg` 日志、`e2fsck` 返回码门禁（`>=4` 跳过扩容），并在 `e2fsck -fy` 成功后用 `resize2fs -f`。实机重刷验证：`e2fsck rc=0`、`resize2fs rc=0`，根分区由 7.6G 扩到 76G（`Block count=20009984`），0 失败单元、0 Oops。
- [x] **显示色彩与扬声器/充电用户态**：`rootfs/` 增加 `elish-display-color`/`elish-hdr`、polkit/udev 规则、ICC/LUT；补齐参考仓库的 modprobe、mic-format 与 UCM fallback 文件，未新增包名。
- [ ] **充电管理重写**：后续自己重写充电管理并替换现有 `elish-charge-control`（后端/GTK 应用/D-Bus `org.elish.ChargeControl`），可考虑整合进 Denial 设置。
- [ ] **屏幕色彩/显示调控重写**：后续自己重写并替换现有 `elish-display-color` / `elish-display-color-app` / `elish-hdr`，把原厂 ICC 预设、护眼、纸感、CABC、HDR 做成 Denial 设置里的内置屏幕配置文件；当前 Denial 设置仅支持文件选择器选 ICC 和 `~/.local/share/denial/luts` 的 Look 表。

## 2026-12-19 收尾（内核 7.2.0-11，B 槽实测）

- [x] **桌面 Denial 崩溃修复**：根因是 `/home/user/.config` 为 `root:root`，`deniald` 无法写 settings/shortcut 而 abort；`elish-firstboot` 改为直接 `install -o user -g users` 部署 dotfiles 并递归 chown `.config`，去掉 `elish-dotfiles.conf` 的 tmpfiles home 规则，加 `Before=display-manager.service`。实机验证 Denial 正常启动。
- [x] **音频验证**：PipeWire/WirePlumber 正常出现 Speaker sink 与 Mic source；`pw-play` rc=0；8 颗 CS35L41 复核 `PLL=0x0670`、`GLOBAL_PWR=1`、左侧 `SP_FRAME_RX_SLOT=0`、右侧 `=1`。
- [x] **指纹 polkit**：新增 `rootfs/etc/polkit-1/rules.d/50-elish-fprint.rules` 允许 user 操作 `net.reactivated.fprint.device.*`，`fprintd-enroll` 可进入 `enroll-stage-passed`。
- [x] **rmtfs 修复（7.2.0-11）**：DTS 增加 `rmtfs@93000000`（`qcom,rmtfs-mem`、`client-id=1`、省略 `qcom,vmid`），rootfs drop-in 将 `rmtfs.service` 改为 `/usr/bin/rmtfs -r -P`。实机验证 `rmtfs.service` active、`/dev/qcom_rmtfs_mem1` 存在、`/proc/iomem` 保留区间在位、`systemctl --failed` 为空。
- [x] **开机画面**：`elish-boot-splash-1.0-11` 包已构建（`Theme=elish-splash`、`DeviceScale=2`，logo 上移至 `(H-h)*0.42`），主题固定 `DejaVu Sans 12`/`DejaVu Sans Mono 12` 解决 initramfs 字体膨胀；默认 splash 镜像构建验证 `initramfs` 18,061,955 B、`aboot` 31,625,216 B（修复前约 65MB/78MB）；已实机刷入 B 槽并成功启动，`/boot` 62M/85M、`plymouthd` 正常启动/退出、`systemctl --failed` 为空；`nosplash` 镜像已验证不含 plymouth。
- [x] **构建源**：aarch64 基础源从 USTC 切到清华 TUNA（`pkgbuilds/repos.yml`），避免 chroot pacstrap 的 TLS 随机失败。
> 设备无 RTC，**每次开机时间会跳回 1972**，先 `sudo date -s "<UTC时间>"` 再动 pacman。
> sudo 卡死时: `faillock --user user --reset`；ssh 一条命令只放一个 `sudo`。

## 2026-12-20 收尾（扬声器音量 / 动态压缩 / 百分比映射，内核 7.2.0-13，B 槽实测）

- [x] **低音量根因修复（内核 `0018` / `0019`）**：Linux FE 播放暴露 `S16_LE | S32_LE`（移除 `S24_LE`），`q6asm_dai_hw_params()` 将 `S32_LE` 映射为 `bits_per_sample=24`，`sm8250_be_hw_params_fixup()` 对 `TERT_TDM_RX_0` 将 FE `S32_LE` 映射为 BE `S24_LE`；TDM/CS35L41 保持 Android 同款 `S24_LE`，其他 BE 仍强制 `S16_LE`，捕获路径保持 `S16_LE | S24_LE`。已部署 `linux-sm8250 7.2.0-13`，标准 ALSA `S32_LE` 与 PipeWire `s32le 2ch 48000Hz` 路径均验证通过。
- [x] **Linux 侧动态压缩/限幅（山寨版）**：自写 LADSPA 立体声压缩/限幅插件 `pkgbuilds/device/device-sm8250-common/elish-speaker-compressor.c` 安装到 `/usr/lib/ladspa/elish-speaker-compressor.so`，通过 WirePlumber `node.filter-graph.rules`（`99-elish-speaker-compressor.conf`）只挂在真实硬件 sink `alsa_output.platform-sound.HiFi__Speaker__sink`。最终参数 Threshold `-15 dB`、Ratio `4.0`、Attack `5 ms`、Release `150 ms`、Knee `6 dB`、Makeup `0 dB`、Ceiling `-2 dB`、Limiter Release `120 ms`、Sample Rate `48000`，含 5 ms lookahead 峰值限幅。实机播放《My Blue Sky Home》验证硬件数字音量阶梯 `605 → 653 → 677 → 720 → 800`（Analog `20`）均无破音；默认 `PLAYBACK_DIGITAL_VOLUME = 800`（约 `-2.25 dB`，`device-sm8250-common 0.1-14`），`815`（约 `-0.25 dB`）风险较高。详见 `docs/speaker-volume-control.md`。
- [x] **音量百分比 cubic → 分段映射**：本地重打包 `pkgbuilds/main/pipewire-pulse`（`1:1.6.12-4`，`module-protocol-pulse` 分段映射 + `module-pulse-tunnel` 保持远端 cubic）、`pkgbuilds/main/wireplumber`（`0.5.21-3`，`module-mixer-api` 分段映射）、`pkgbuilds/main/libpulse`（`17.0+r134+g77d25a1e6-5`，`pa_sw_volume_from_linear/to_linear` 及 dB 派生分段映射；`-5` 修复重建库 RUNPATH 为 `/usr/lib/pulseaudio`）。0–25% 为 `0.5*p^1.5`，25–100% 为 `p²`：10%≈-36 dB、25%≈-24 dB、50%≈-12 dB、100%=0 dB，覆盖 GNOME 滑块、`pactl`、`wpctl`。低段增强版已安装并实测：`pactl 10%` → `10% / -36.02 dB`、`channelVolumes≈0.015809`；25% → `-24.08 dB`；50% → `-12.04 dB`；100% → `0.00 dB`；线性 `0.015811` → `10%`；`wpctl 0.10` 一致。
- [x] **10%–100% 全档位试听与录音验证（收尾）**：已安装 `device-sm8250-common 0.1-14`（默认 `800`）与低段增强版映射包（`pipewire-pulse 1:1.6.12-4`、`wireplumber 0.5.21-3`、`libpulse 17.0+r134+g77d25a1e6-5`），服务 active。用户在 armed 状态下逐档试听 10%–100%；随后用主机 USB 麦克风对 10%–100% 每档录音：同一段 6 秒音乐 + 200 Hz/1 kHz 稳态测试音（峰值 `-20 dBFS`，低于压缩器拐点）。稳态带通 RMS 显示输出单调递增，实测相对电平与分段映射吻合（多数档位偏差 ≤0.3 dB；20% 约 +1.6 dB 为测量波动；10% 的 200 Hz 接近底噪，扣除底噪后约 -36.28 dB）；详细表格见 `docs/speaker-volume-control.md`。测试后已 `disarm`，八颗 `Digital PCM Volume` 读回均为 `0`。
- [x] **Android HAL 原生压缩机制调查（已结案，采用 Linux 等效方案）**：Android 槽 `_a` 实测 HAL 播放存在快速动态压缩（200 Hz 输入每 +6 dB，输出仅 +2.3–2.7 dB，约 2.2–2.5:1；1 kHz 高电平近强限幅），而 `tinyplay` 绕过 HAL 接近线性。已排除 AudioEffects/DAP/MiSound/Volume listener、CS35L41 寄存器与 ASPTX1、ACDB 15 vs 10011、播放器 App、输入位深 S16/S24、浏览器；压缩位于 HAL `Signal power history` 测量点之后、CS35L41 寄存器/硬件之前。具体实现可能是闭源 HAL 软件或 ADSP/ACDB 隐藏配置，尚未钉死；当前阶段不再继续逆向，Linux 侧已用 LADSPA 压缩/限幅等效落地。详见 `docs/speaker-compression-investigation.md`。
- [x] **调查与使用文档固化**：`docs/speaker-low-volume-analysis.md`（低音量排查历史与内核修复）、`docs/speaker-compression-investigation.md`（Android HAL 压缩特征、已排除项、Linux LADSPA 方案与实机验证）、`docs/speaker-volume-control.md`（默认硬件增益、分段映射、10%–100% 实测表、日常调节、临时/永久调整与风险提示）已更新；README 增加“扬声器音量”入口，`docs/HANDOFF-SPEAKER.md` 顶部补充最终状态指向。
- [x] **桌面不识别音频设备修复（`libpulse -5`）**：重建的 `libpulse.so.0.24.3` 此前直接从 Meson 构建目录拷贝，残留构建期 RUNPATH `$ORIGIN/..:XXXXXXXXX`，导致 `deniald` 的 `dlopen("libpulse.so.0")` 找不到 `/usr/lib/pulseaudio/libpulsecommon-17.0.so`（日志 `native media audio controls are unavailable error=could not load libpulse.so.0: dlopen failed`），而 PipeWire/ALSA 播放不受影响。`PKGBUILD` 改为 `meson install --tags runtime` 暂存后再打包，RUNPATH 恢复为 `/usr/lib/pulseaudio`；实机安装 `libpulse -5` 后 `dlopen` 与 `deniald` 所需全部符号解析正常。另确认压缩器 filter-graph 挂在 sink 节点自身，`wpctl status` 的 `Filters:` 为空属正常，播放时 PipeWire 进程 maps 已加载 `elish-speaker-compressor.so`。
- 注意：PipeWire 已打开 ALSA 设备时仅重启 `elish-speaker` 可能不重新执行 UCM `EnableSequence`，导致播放时数字音量为 0（无声）；检查 `/usr/lib/elish-speaker status --card 0`，必要时手动 `arm --card 0`。停止播放后应确认 at-rest fail-closed（`disarm`，八颗数字音量为 `0`）。
- **Android 槽下次进入前注意（待执行，不阻塞 Linux 槽）**：先恢复 8 颗 `Digital PCM Volume=817`、`AMP PCM Gain=18`、mixer/路由/`0x4800`、`STREAM_MUSIC=0` 并确认无播放进程。

## 已完成（2026-12-12 全部收尾）

- [x] 双系统重刷: boot_b + linux raw flash + dtbo_b erase，7.2.0 内核启动成功
- [x] 充电验证: pm8150b-charger + bq2597x-master/slave 在位，双电芯 Charging（~1A@4.2V）
- [x] GDM 51.2（stock mutter/gnome-shell）+ flavour-denial；greetd/sway 全家移除
- [x] 黑屏修复: 本地仓库旧 libdisplay-info 0.2.0 遮蔽 ALARM 0.3.0（.so.3）→ 已 repo-remove
- [x] Denial 横屏: `transform=DSI-1,270` 固化到设备 /etc 模板 + 源码 rootfs/etc/denial/outputs.conf
- [x] Denial 文字/图标渲染修复: **vulkan-freedreno 缺失**是根因（Stagecraft Vulkan 起不来回退 GLES，Adreno GLES 合成路径就是坏的）→ 已装 + 加入 flavour-denial depends (pkgrel=3)
- [x] 动画卡顿第一元凶: **iio-sensor-proxy 死循环**（设备无加速度计，只有 3 个 PMIC ADC，proxy 拿不到数据就吃满一核）→ `systemctl mask --now` 已压制，重启不复活
- [x] 帧率验证: 显示中断实测 120Hz、GPU 交互时 boost 670MHz、Flutter 应用全走 libvulkan_freedreno 硬件渲染
- [x] 睡死根因定位: suspend 时 dwc3 USB "HS-PHY not in L2" → **arm-smmu context fault** (fsr=0x402) → 1 秒内假醒，但 Denial 关屏流程已走完 → 黑屏死。插 USB 线必现（TCPM/charger 是活跃 wakeup source）
- [x] 睡死处理: Denial `power.powerButtonAction: suspend → blankDisplays`（电源键=只熄屏不挂起，结构上不会再睡死）
- [x] 源码固化: flavour-denial PKGBUILD (vulkan-freedreno)、rootfs/etc/denial/outputs.conf、README 四条坑、libdisplay-info PKGBUILD 改名禁用
- [x] 睡死后唤醒: SSH `systemctl restart gdm` 即可拉回面板（已实测有效，作为应急手段）

## 已完成（2026-12-12 晚第二轮：补丁内核 + 系统杂项 + 终端栈）

- [x] **带补丁内核编译**: linux-sm8250 7.2.0-1（8 个 Magma-71453 补丁，pkgrel bump 防缓存跳过），
      `pacman -U` 到设备，mkinitcpio hook 自动重建 initramfs **并自动重打 aboot.img 刷进 boot_b**
      （设备端 linux.install hook 的 "Updating aboot.img" 全自动，无需手工 kboot 流程）
      重启验证: uname 编译时间 12:09 UTC 2026-12-12 即新版
- [x] **设备时钟自动恢复**（无 RTC）: 三件套
      `elish-clock-restore.service`（开机恢复 + RemainAfterExit，ExecStop 关机时回存）
      + `elish-clock-save.timer`（每 10min 保存到 /var/lib/elish-clock/last）
      + timesyncd NTP=ntp.aliyun.com（timesyncd.conf.d/10-ntp.conf）
      重启实测: 1972 → 自动恢复到保存时间 → NTP 精调，全链路 OK
- [x] **固件快充**: elish-fastcharge 抄参考仓库入位（bq2597x 0c c7 开电荷泵），
      service 常驻，条件: USB online + PD 9V (vbus≥8V) + 电芯电压窗 + 温度≤42°C
      当前 5V 充电器下正确保持关闭（需 PD 9V 充电器触发，逻辑已验证）
- [x] **应用清理**: gnome-console / nautilus / gnome-initial-setup / meta-gnome-minimal-common
      均 -Rdd 移除（nautilus 被 xdg-desktop-portal-gnome 依赖故 Rdd）。thunar/kitty 接位
- [x] **终端栈 = 本机同款**: kitty 0.51.1 + fish 4.9.3（默认 shell usermod 已做）
      + starship + zoxide + eza + bat（精简版，yazi/fastfetch/lolcat/sl 不装）
      JetBrains Maple Mono 5 字重 ttf 固化到 rootfs/usr/share/fonts（92MB）
      kitty.conf/dank-tabs/dank-theme/config.fish/apt.fish/starship.toml 全套照搬
      mimeapps.list: x-scheme-handler/terminal=kitty, inode/directory=thunar
- [x] **源码固化（rootfs/ 真相源）**: usr/local/bin/{elish-fastcharge,elish-clock-restore,
      elish-clock-save,elish-firstboot}、etc/systemd/system/*.service+timer（含 wants 软链）、
      etc/systemd/timesyncd.conf.d/10-ntp.conf、usr/share/elish/dotfiles/{kitty,fish,*}、
      etc/tmpfiles.d/elish-dotfiles.conf（逐文件 C 指令——目录级 C 会被包自建目录挡住）
      flavour-denial PKGBUILD pkgrel=4: 去掉 meta-gnome-minimal-common，加 thunar/kitty/fish/
      starship/zoxide/eza/bat + noto 字体组（下次 image build 即自带全部）

## 未完成

### 内核 / 驱动（等上游，先记录）

- [x] **扬声器无声根因排查（2026-12-12 实测，见下）**: 音频输出/录音、相机（libcamera cam -l / elish-cam-raw 思路）、HDR、扬声器（补丁已编译进 7.2.0-1 并刷入，功能未逐个测）

  - **现象**: 8 颗 cs35l41 全部 `PUP timed out`（-110）持续刷屏，播放中重试 4 次（150/300/600/1200ms）全失败；PipeWire/UCM/路由正常（Speaker playback sink 存在，speaker-test RUNNING）
  - **关键证据**:
    - `IRQ1_STATUS1=0x00400000` = bit22（**不是** PUP_DONE bit24）→ boot-done 中断从未到来
    - `PLL_CLK_CTRL=0x10`（bypass）→ PLL 从未 lock；播放中 i2c 直读 0x2C04 = 0x000000（bypass 已清，锁不上，等 BCLK）
    - `Wake failed, re-enter hibernate: -42`（-ENOMSG，cs35l41-lib.c cs35l41_set_cspl_mbox_cmd 尾部返回值）→ **runtime_suspend 进了 hibernate，exit_hibernate mailbox 握手失败**
    - 仅 1-0042 一颗加载过 DSP 固件（wmfw/brl.bin 成功），其余 7 颗 `Legacy support not available`
    - AFE 端口开关无错误；`AFE failed to vote (3)` 仅开机 8.4s 出现（q6prm LPASS 核心时钟投票，与播放期无关）
  - **因果链**: DSP preloaded+running → pm autosuspend → 8 颗进 hibernate → 播放时 exit_hibernate 邮箱握手失败 → GLOBAL_EN 写进半睡芯片 → PUP_DONE 永不来 → 超时 → 8 颗全死
  - **修复方向（按优先级）**:
    1. **方案 B（最快见效）**: 0008 补丁里改 `cs35l41_runtime_suspend`——去掉 `wm_adsp_hibernate`+`cs35l41_enter_hibernate`，只留 `regcache_cache_only`；代价 DSP 常驻稍耗电，扬声器必响
    2. **方案 A**: `cs35l41_pup_retry_work` 开头先强制 `cs35l41_exit_hibernate()`（失败再 safe_reset+全序列重来）
    3. **方案 C（正解）**: 查 mailbox 唤醒为何不 work——疑点：8 颗级联的 bst_type 若为 SHD_BOOST 需走 MDSYNC_UP 序列而非通用 mailbox；核对 DT `cirrus,boost-type` 与 hw_cfg
  - **验证工具**: 播放中 `i2ctransfer -f -y 1 w3@0x40 0x00 0x2C 0x04 r3`（PLL_CLK_CTRL，20bit 地址 3 字节格式）；`/sys/kernel/debug/regmap/1-0042/registers`（注意是 regmap 缓存视图，hibernate 期间可能不反映硬件）

- [x] **方案落地（2026-12-12 深夜）**: 0009-cs35l41-disable-runtime-hibernate.patch（方案 B，module_param `no_hibernate` 默认 true，跳过 enter/exit hibernate；方案 C 已排除——DT `cirrus,boost-type=0` 即 INT_BOOST，不走 MDSYNC；journal 显示 8 颗都成功加载过 wmfw+tune、"Legacy support not available" 是 wm_adsp 正常提示、Wake failed 仅 5 次=间歇性失败）。PKGBUILD pkgrel=2 + source/prepare 接入，kupferbootstrap 编译中。设备验证用 `/home/yishan/arch4elish-build/verify-speaker.sh`
  - 注意: `~/.cache/kupfer/pkgbuilds/` 是 kupferbootstrap 真正用的 PKGBUILD 树（git repo clone），本仓 `pkgbuilds/` 改动必须手动同步过去（cp PKGBUILD + 新补丁），否则改动不生效
  - **7.2.0-2 编译+刷入+重启完成**（ccache 加持 24 分钟编完；GitLab archive 顶层目录带 `-<sha>` 后缀，PKGBUILD prepare() 开头加了 mv 归一化——这是 7.2.0-1 时代没暴露的坑，因为当时 src 是手工预铺的）
  - **验证结果**: `Wake failed: 0` ✔（hibernate 修复生效）；但 **PUP 仍超时**（8 颗 × 4 次重试全败，DAPM `PRE_PMU: xx Main AMP event failed: -110`）
  - **第二次排查（7.2.0-2 上）**:
    - 播放中 4 字节 big-endian i2c 读（regmap_i2c: reg_bits=32 val_bits=32 大端，线上格式=4字节地址+4字节数据；早期 w3/r3 的读数全部作废）
    - `PWR_CTRL1(0x2014)=0x00000000`（超时后驱动清了 GLOBAL_EN）、`PLL_CLK_CTRL(0x2C04)=0x10`（bypass，**PLL 从未 lock**）、`MBOX2(0x13004)=0=RUNNING`（DSP 固件活着）
    - RAW_STATUS 暗态: RAW1=0x40806000（bit22 残留）、RAW4=0x82000002（**bit1=OTP_BOOT_DONE 挂起**→boot 实际完成过）
    - AFE/时钟投票播放期零错误日志（q6afe TDM IBIT 投票静默成功）
    - sm8250.c TERT_TDM_RX_0 case 正确投了 `Q6AFE_LPASS_CLK_ID_TER_TDM_IBIT` 12.288MHz
  - **嫌疑收敛（二选一）**:
    1. PUP_DONE 中断路径问题: OTP_BOOT_DONE 都来了，PUP_DONE(bit24) 却从不置位——疑 IRQ mask1/2/4 初始化顺序或 STATUS1 清写时序，需 datasheet 核对 bit22(0x400000) 是什么中断源
    2. BCLK 物理未到: PLL lock 需 BCLK，AFE 说端口开了但 LPASS TDM 引脚没时钟——需示波器或 LPASS LPAIF 寄存器 dump（/sys/kernel/debug 无现成入口）
  - **下一步**: ① 找 cs35l41 datasheet 核对 IRQ1_STATUS1 bit22 + RAW_STATUS3 bit29 语义（可能直接揭示 boot 卡哪步）；② 试 `snd_soc_cs35l41.no_hibernate=false` A/B 排除法；③ 读 `IRQ1_MASK1..4`(0x10110..) 确认 PUP_DONE 位是否被 mask；④ 若 mask 正常，dump LPAIF_TDM 时钟寄存器（0x1A04000 LPAIF 区，需 ioremap 补丁或 ftrace）

- [x] **新充电控制内核依赖（已移植）**: 已从参考仓库抄入 `elish-charge-control` 后端/D-Bus 服务 + GTK 应用 + service/dbus/desktop/config 到 `rootfs/`，并移除旧 `elish-fastcharge`；内核侧将参考仓库 7.3.8 充电栈移植到 7.2.0 内核补丁 `0020`–`0024`（充电驱动基座、SC8551 双泵 + PPS + 模拟旁路、双 BQ27Z561 聚合、合并 SMB2/SMB5 驱动、`sc8551_cp_manager` debugfs），已通过充电驱动/DTB/Image 编译验证，待刷入实机验证。
- [ ] **dwc3 HS-PHY L2 / SMMU fault 修复跟踪**: pmOS sm8250 内核 upstream 修复后，suspend 才能真正可用；届时把 powerButtonAction 改回 suspend，并验证拔线/插线两种状态
- [x] **iio-sensor-proxy 死循环上游修复跟踪**（2026-12-12 关闭）: 根因不是 pm8150-adc bug 而是设备根本无内核 iio 传感器（全在 SLPI）。已通过 hexagonrpcd+libssc 传感器栈解决，proxy unmask 且 active（见传感器正确姿势条目）
- [ ] **GPU devfreq 升频迟钝观察**: simple_ondemand 在突发合成负载下反应慢（曾锁 305MHz）。Denial 0.6.14+ 自己管理 GPU floor，不要手动写 min_freq 打架；若后续仍觉卡再考虑 devfreq tuning

### 内核硬件驱动扩展（Magma-71453 移植，2026-12-12 新增）

- [x] 8 个硬件补丁已下载 + 干应用性验证（全部 clean/offset-apply 通过）+ 接入 PKGBUILD（source/prepare 已改，pkgbuilds/linux/sm8250/）:
  1. 0001 TDM 左右声道/可调 slot（音频输出修正 B-034/B-159）
  2. 0002 WCD938x 模拟 capture + MultiMedia2（麦克风/通话录音 B-131）
  3. 0003 OV13B10 后摄 DT 匹配（后置 4208x3120）
  4. 0004 景深副摄摘除（防 CAMSS async 卡死）
  5. 0005 DSI 连接器 HDR 能力发布（HDR_OUTPUT_METADATA）
  6. 0006 DPU BT2020 tone-map（DSPP GC/PCC 自动编程）
  7. 0007 nt36523 120Hz pixel clock round-up（可能与显示相关）
  8. 0008 cs35l41 DSP 启动后重试 PUP（扬声器修复）
  内核 config 无需改（CAMSS/OV13B10/OV8856/WCD938X 均 =m 已备）
- [x] **带补丁内核编译+刷入**: linux-sm8250 7.2.0-1 → 设备端 pacman -U 自动重建 initramfs + aboot.img + 刷 boot_b。**应用清理同轮完成**（见"已完成·第二轮"）
- [x] **相机用户态链路**（2026-12-12 验证）: cmdline `cma=256M` 已固化（deviceinfo PKGBUILD + 设备端已生效）+ `/dev/dma_heap/linux,cma` 别名（tmpfiles）+ video 组权限（udev rules 60-dma_heap.rules）+ UCM elish 音频配置。libcamera cam 双摄 RAW 抓帧成功（ov13b10 4208x3120 / ov8856 3280x2464，数据真实）
- [ ] **无 3A → 噪点大**: libcamera simple IPA 对 ov13b10/ov8856 无 sensor helper（IPASoft: Failed to create camera sensor helper），无自动曝光/增益，室内噪点大。方向: yavta 绕过 libcamera 手动长曝光，或给 libcamera 提 ov13b10/ov8856 sensor properties
- [ ] **Snapshot portal 授权不可用**: portal 权限库写入后 x-d-p-gnome 仍拒 Camera.AccessCamera/OpenPipeWireRemote（Permission denied），portal 日志无原因。疑似非 flatpak 直启 app-id 判定问题。已卸 snapshot/cameractrls/pipewire-libcamera、清权限记录（可再试 flatpak 打包版或读 x-d-p-gnome 源码）
- [x] **传感器正确姿势（重要）**（2026-12-12 全部完成并验证）: hexagonfs + hexagonrpcd + libssc + 补丁版 iio-sensor-proxy 全链路打通，自动旋转实测 OK。架构/编译要点/部署清单见 README.md「传感器 + 自动旋转」章节。振动马达已结案：本机没有物理振动马达；AW8697 不贴装，PM8150B haptics 控制器和 FF 接口存在不代表有马达，无需继续适配。Magma 的 elish-autorotate/elish-accel-status 未搬（Denial 有原生旋转，暂不需要）
- [x] **iio-sensor-proxy 死循环上游修复跟踪**: 已被传感器栈解决——现在 proxy 有真实 SSC 传感器可读，不再空转。**注意: 之前 mask 过 proxy，重刷 rootfs 时确认 /etc/systemd/system 下无 mask 残留**（当前设备已 active）
- [x] **Denial 原生 iio-sensor-proxy 支持（2026-12-19 完成，denialwm/denial#391）**：设备升级到 denial 0.7.4-1 / denial-flutter-engine 1:0.7.4-1；上游提交 f1422a7 已原生支持 `net.hadess.SensorProxy` fallback。设备与 rootfs 已删除 denial-iio-bridge 脚本、service、D-Bus 策略及 multi-user.target.wants 链接；`flavour-denial` pkgrel=5 且约束 `'denial>=0.7.4'`。已确认 iio-sensor-proxy active、org.steinerd 无 owner、deniald 二进制含 SensorProxy/ClaimAccelerometer 路径；实际登录后的方向日志待桌面会话验证。
- [x] **FPC 指纹**：本机已可正常录入和识别，Denial 桌面实测可用；Goodix 支持保留。
- [ ] **Goodix 变体验收**：需在对应实机测试；两种硬件继续通过设备包/DT 互斥，不能同时绑定 GPIO23/125。
- [ ] **指纹后续验收**：GDM 登录和灭屏唤醒未测。
- [x] **PM8150B haptics 软件链路（已结案，本机无马达）**：i2c11@0x5a 无 AW8697 ACK，AW8697 节点 disabled 以解除 IRQ129 冲突；0015 新增 PM8150B SPMI `qcom,haptics@c000` 驱动与 DT（boost 为 PM8150B GPIO5 的 `vdd_hap_boost`）。7.2.0-7 实机 FF 测试通过，但用户确认本机没有物理振动马达；PMIC 控制器报 BUSY 只证明软件/寄存器链路工作，不证明存在马达，不再继续振动适配。
- [x] **扬声器 cs35l41_trl(3-0043) IRQ129 回归（已解决）**：0013 的 AW8697 节点 disabled 后不再占用 IRQ129，7.2.0-7 上 8 颗功放全部 probe/播放成功，0010 PLL 配置仍生效。


### Denial 桌面

- [x] **应用清理**: 已完成（nautilus→thunar、gnome-console→kitty，-Rdd 移除见已完成·第二轮）
- [ ] **Denial settings.json 固化策略**: powerButtonAction=blankDisplays 等改动在设备上，重刷 rootfs 会丢。可选: rootfs 首启脚本写入 /home/user/.config/denial/settings.json 的 power 段

### WiFi / 蓝牙（2026-12-12 已修复并验证）

- [x] WiFi 全零 MAC 根因修复: ath11k 上电报 00 MAC → supplicant 无法拉 UP → NM unavailable。修法 = 参考仓库三件套（elish-mac-address 派生 + elish-wlan-mac 写 MAC + wlp-mac.service 开机 Before=NetworkManager）
- [x] 蓝牙 00:00:00:00:5A:AD（B-047）修复: elish-bt-mac（mgmt public-addr 派生写入）+ elish-bt-mac.service（After=bluetooth, 失败重试）。bluetoothctl 可见 controller 02:98:95:8F:50:D8
- [x] 重启全链验证 ×2: wlp-mac/elish-bt-mac 均 active、WiFi 自动连回 <wifi-ssid>、BT controller 上线、Denial 桌面正常
- [x] pacman 换源: ustc 被墙/超时 → 清华 tuna（设备 /etc/pacman.conf 已改并固化到源码树）
- 注意: wlp-mac.service 依赖 /usr/local/bin/elish-wlan-mac，重刷 rootfs 后若只装 service 不装脚本会 203/EXEC failed（已踩过）

### 系统杂项

- [ ] **开机画面（Plymouth elish-splash，构建开关+本地包已实现 2026-12-18；2026-12-19 nosplash 与默认 splash 镜像均已刷入 B 槽验证，默认 splash 体积/启动正常）**: `Theme=elish-splash`、`DeviceScale=2`，详见 `BOOT-SPLASH.md`。
  - 构建参数: `kupferbootstrap image build`（default，带动画）/ `image build nosplash`（不带，仍 quiet 黑屏安静启动）。实现 = `~/.config/kupfer/kupferbootstrap.toml` 的 `profiles.default.pkgs_include=["elish-boot-splash"]` + `profiles.nosplash`（parent=default, pkgs_exclude 该包），已用 resolve_profile 验证。
  - 新包 `pkgbuilds/device/elish-boot-splash/`（已同步到 `~/.cache/kupfer/pkgbuilds/`）: depends=(plymouth ttf-dejavu)；`45-plymouth.conf` → `/etc/kupfer/mkinitcpio.conf.d/`（HOOKS 基础段重定义插 plymouth 于 udev 后，51-rootfs.conf += 追加）；`plymouthd.conf`（Theme=elish-splash ShowDelay=0 DeviceScale=2）装到 /usr/share/ 并由 `.install` post_install 写 `/etc/plymouth/plymouthd.conf`（该文件属 plymouth 包且 backup，不能直接拥有否则 pacman 文件冲突）。
  - elish device PKGBUILD（pkgrel=5）cmdline 已改为 `cma=256M quiet splash vt.global_cursor_default=0`（已同步 cache）。
  - 设备侧待做: 装 plymouth + 部署 conf（或 pacman -U 构建出的 elish-boot-splash 包）→ mkinitcpio-overwrite + mkinitcpio -p linux + update-bootimg → 重启验证；已备份 aboot（主机 /tmp/opencode/elish-boot-splash/aboot-before-splash-20261218.img，设备 /boot/aboot.img.no-splash）。设备 2026-12-18 23:2x 起 USB 断连（主机无 USB gadget 网卡），恢复后继续。
  - 主机 sudo 密码不是 <redacted>（构建本地包需用户输入）；设备 sudo 仍是 <redacted>。
- [ ] **USB NAT 规则持久化**: 主机侧 docker 会刷 iptables FORWARD 链，每次连设备要重打 FORWARD + MASQUERADE（-o enp0s20f0u3 + -s 172.16.42.0/24 -o <wan>）；做一个 host 端脚本
- [ ] **改 ssh/sudo 密码**: 正式部署前把设备 user 密码从 <device-sudo-password> 换掉
- [ ] **备份更新**: ~/kupfer-backup-1205.tar.gz 已过时（不含 flavour-denial、新 PKGBUILD、rootfs/denial），重打一份

### 可选 / 低优先级

- [ ] GNOME 备选会话保留评估: gnome.desktop 仍在 wayland-sessions，mutter-mobile 重编译问题仅在保留备选时处理（g-i ABI 冲突）
- [ ] 双电芯电量显示: Denial 状态栏只显示单电芯百分比（bq27z561-0/-1 之和），确认上游是否处理，否则 udev/upower quirk

## 环境备忘

- 设备: serial <device-serial>，B 槽 Linux（sda36 rootfs ext4 LABEL=kupfer_root，sda35 kupfer_boot，boot_b 内核）
- ssh: `user@172.16.42.1`（sudo <device-sudo-password>）；sudo 卡死 → `faillock --user user --reset`
- 设备校时: `date -s "2026-12-12 HH:MM:SS"`（UTC）后 pacman 才能用
- USB NAT: host iptables（FORWARD ×2 + MASQUERADE ×2）+ 设备 `ip route replace default via 172.16.42.2 metric 50`；测连通用 curl 不用 ping（forwarded ICMP 被吞）
- 主机代理: `http://127.0.0.1:20172`（20170/20171 CONNECT 会断）
- kboot 产物: `/tmp/kboot/`（aboot.img / Image.gz / initramfs-linux.img / dtbs/qcom/{csot,boe}.dtb）——重启即丢，重打见 README
- 镜像: `~/.cache/kupfer/images/sm8250-xiaomi-elish-csot-denial-{full,root,boot}.img`（flavour-denial + 7.2 内核 + custom.conf 已注入）
- 备份: `~/kupfer-backup-1205.tar.gz`（过时）
- 参考仓库: `~/elish-reference`（AGENTS.md 是金矿）；真源: `~/arch4elish-build/`

### 扬声器接手更新：PLL 配置调用缺失
- [x] 定位并临时验证 0010：显式配置 CS35L41 component PLL，8 颗 PUP 超时消失，用户反馈声音工作。
- [x] PKGBUILD 接入 0010、pkgrel=3；详情及证据见 docs/HANDOFF-SPEAKER.md 和 diagnostics/speaker/。
- [x] 持久安装修复：正式 linux-sm8250 7.2.0-3 已构建、安装、更新 boot_b 并重启验证；8 颗 PLL=0x670、GLOBAL_EN=1，PUP/Wake 错误均为 0。
- [x] 2026-12-19 修复 0001/0010 声道映射（代码）：按 `name_prefix[1]` 区分左右（`L`→slot0，`R`→slot1），删除错误的 I2C 地址解析；CPU `tdm_slot_offset` 改为 `{0..7}` 与 `rx_mask=0x03` 对齐；aarch64 编译 `sm8250.o` 通过，PKGBUILD pkgrel=9；已构建 `linux-sm8250 7.2.0-9` 并同步 `artifacts/`。（历史；2027-01-01 已由顶部修复取代：改为按 DAI 顺序 `j<4` 分组，`right_slot=1`。）
- [x] 验证并修正左右声道/各功放 slot 映射（2027-01-01 实机验证：内核 `7.3.8-NekoMake-ysarch-20270101` / `linux-sm8250 7.3.8-7`，`device-sm8250-common 0.1-17`；`j<4` 分组 + `right_slot=1`，`0x4820` 左侧 `0x100`、右侧 `0x101`，左右测试音、150 Hz 触摸定位、整首立体声与左右声道互换播放均正常）。
- [ ] **设备内置麦克风采集异常 / 声学测量**：主线 WCD938x 采集源（`alsa_input.platform-sound.HiFi__Mic__source`）空闲时输出满幅宽带噪声（归一化 RMS≈0.40、峰值±1.0），无法用于扬声器响度 A/B；需排查 UCM capture 路由、ADC 上电/增益、SWR 配置。临时方案：用主机麦克风（USB2.0 Device Mono / Built-in Audio Analog Stereo）在播放测试音时做声学测量。

- [x] 扬声器停止播放阶段 POST_PMD Main AMP event failed=-110（0016 已处理，7.2.0-7 实测无错误；启动 PUP 问题更早已解决）。
  - 2026-12-18：0016 已在 INT_BOOST 关闭路径将 PDN_DONE 超时降为 warning 并视为成功（PUP/PLL 路径未改）；7.2.0-7 实机播放/停止验证通过：8 颗功放 PLL=0x00000670、GLOBAL_EN=1，停止后约 5 秒挂起时全部清零，dmesg 无 PUP/PDN/Main AMP/Wake/Disable handshake 日志，pw-play rc=0；实际出声与声道映射待听音确认。
  - 2026-12-18：PM8150B SPMI `qcom,haptics@c000` 控制器（非 i2c@5a AW8697）由 0015 驱动；0013 中 AW8697 节点 disabled 以解除 IRQ129 冲突。7.2.0-7 实机 FF_CONSTANT 上传/播放/停止/删除全通过，vdd_hap_boost 播放期 use_count=1、前后关闭，无 dmesg 错误。最终确认本机没有物理振动马达，因此无振感是预期结果；0015 仅提供 PMIC haptics 控制器的软件接口，不作为马达功能验收项。

### 2026-12-18 实测（kernel 7.2.0-7 + csot-fpc 设备包 0.1-3，B 槽）

- [x] **马达 FF 测试（软件）**：`/tmp/test-haptics-aarch64 /dev/input/event0 1200 32767` 上传 FF_CONSTANT、播放、停止并 EVIOCRMFF，rc=0；`qti-haptics` 注册 `/dev/input/event0`，`FF=120070000`，debugfs 有 `effect0..5` 六个预定义波形；`vdd_hap_boost` 播放前关闭、播放中 use_count=1、结束后关闭，dmesg 无错误。
- [x] **振动问题结案（2026-12-18 用户确认）**：本机没有物理振动马达。远程 FF_CONSTANT、PM8150B haptics 寄存器 BUSY、play IRQ、GPIO5/boost 使能均正常，却不能作为存在马达的证据；无振感和无明显马达负载均符合硬件事实。诊断模块已卸载，设备恢复原生 `qti-haptics` 驱动，充电已恢复，无待办。
- [x] **扬声器测试（软件/寄存器）**：`pw-play --target alsa_output.platform-sound.HiFi__Speaker__sink` 播放 6s/3s 440Hz 测试音，rc=0；播放中 bus 1/3 的 0x40..0x43 共 8 颗 cs35l41 均 `PLL=0x00 0x00 0x06 0x70`、`GLOBAL_PWR=0x00 0x00 0x00 0x01`；停止后约 5 秒挂起时 8 颗 GLOBAL_PWR 全部变为 0；播放/停止窗口 dmesg 无 cs35l41/PUP/PDN/Main AMP/Wake/Disable handshake 错误。实际出声与左右/各功放 slot 映射仍需听音确认。
- [ ] **现场听音验收**：用户确认 8 颗功放实际出声及左右声道/功放 slot 映射；振动项已因本机无物理马达结案。
