# TODO — arch4elish

> 更新: 2026-12-12 晚。设备运行中（B 槽 Linux，内核 7.2.0，Denial + GDM 51.2），ssh user@172.16.42.1。
> 设备无 RTC，**每次开机时间会跳回 1972**，先 `sudo date -s "<UTC时间>"` 再动 pacman。
> sudo 卡死时: `faillock --user user --reset`；ssh 一条命令只放一个 `sudo`。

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
- [ ] **Denial 原生 iio-sensor-proxy 支持后删除 denial-iio-bridge**（denialwm/denial#391 backlog）: 上游合并 fallback 后，删 /usr/libexec/denial-iio-bridge + /usr/lib/systemd/system/denial-iio-bridge.service + /usr/share/dbus-1/system.d/org.steinerd.conf，disable 并清理 multi-user.target.wants 链接，rootfs 真相源同步删除（rootfs/usr/libexec/、rootfs/usr/share/dbus-1/system.d/、rootfs/usr/lib/systemd/system/、rootfs/etc/systemd/system/multi-user.target.wants/）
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
- [x] 重启全链验证 ×2: wlp-mac/elish-bt-mac 均 active、WiFi 自动连回 chen、BT controller 上线、Denial 桌面正常
- [x] pacman 换源: ustc 被墙/超时 → 清华 tuna（设备 /etc/pacman.conf 已改并固化到源码树）
- 注意: wlp-mac.service 依赖 /usr/local/bin/elish-wlan-mac，重刷 rootfs 后若只装 service 不装脚本会 203/EXEC failed（已踩过）

### 系统杂项

- [ ] **开机画面（Plymouth spinner，方案已选型未实施；持久化方案已定 2026-12-13）**: 刷屏根因 = cmdline 无 quiet。试装步骤见 `BOOT-SPLASH.md`（注意: 该文档步骤 2/固化 1 的 conf.d 路径写的是旧版 `/etc/mkinitcpio.conf.d/`，**以本条为准**，文档待改准）。要点: plymouth 在 ALARM extra 源有包、msm/nt36523 全 =y 内建（initramfs 可直接画）、gdm.service 自带 plymouth quit 联动。
  **持久化四件套**（两棵 pkgbuilds 树: `arch4elish-build/pkgbuilds/` 是编辑源，`~/.cache/kupfer/pkgbuilds/` 是 kupferbootstrap 实际构建源，改完必须 cp 同步——已核实 linux/sm8250、flavour-denial 两边当前一致）:
  1. `pkgbuilds/gnome_mobile/flavour-denial/PKGBUILD` depends 加 `plymouth`（pkgrel +1）
  2. `rootfs/etc/kupfer/mkinitcpio.conf.d/45-plymouth.conf`（**必须在 /etc/kupfer/ 下、45 前缀排在 51-rootfs.conf 之前**）内容 = 基础段全量重定义 `HOOKS=(base firmwaresearchpath udev plymouth autodetect modconf block)`。机制: kupfer 的 50-mkinitcpio-overwrite.hook source /etc/kupfer/mkinitcpio.conf + conf.d/* 后整体重写 /etc/mkinitcpio.conf，随后 51-rootfs.conf 的 `HOOKS+=` 追加 rootfs 段 → 最终 HOOKS = 现有列表 + plymouth 插在 udev 后。不要放 /etc/mkinitcpio.conf.d/（那里只能 +=，plymouth 会掉到 fsck 后面）
  3. `pkgbuilds/device/device-sm8250-xiaomi-elish/PKGBUILD` package_device() heredoc: 把现有 `deviceinfo_kernel_cmdline="cma=256M"` 行**原地扩展**为 `"cma=256M quiet splash vt.global_cursor_default=0"`（勿另起新行）
  4. 主题固化: 设备上 `plymouth-set-default-theme -R spinner`，看它实际写的文件（预期 /etc/plymouth/plymouthd.conf）拷入 `rootfs/etc/plymouth/`
  **设备侧坑（2026-12-13 实测）**: 设备 /etc/kupfer/deviceinfo 末行是损坏的 `x27deviceinfo_kernel_cmdline=cma=256Mx27`——引号转义被 shell 吃成字面 x27，eval 时变成给变量 `x27deviceinfo_kernel_cmdline` 赋值 → deviceinfo_kernel_cmdline 实际为空。实施时先删此行重写正确行。当前 /proc/cmdline 实测**无 cma=256M**（相机条目里"设备端已生效"存疑），重打 aboot.img 时顺带修复验证。
  **镜像重刷生效链**: flavour 装 plymouth → deviceinfo 包带 cmdline → rootfs tar 解包两 conf → 50-overwrite hook 重写 mkinitcpio.conf → kernel 包 90-linux.hook `mkinitcpio -p linux` → 91-bootimg hook 重打 aboot.img 并刷 boot_b。设备侧只重刷 rootfs（不动 boot_b）时: #2/#4 随 tar 进来，手动 `mkinitcpio -P` + `update-bootimg`。
  备选方案 B = 只加 `quiet loglevel=3` 零新包安静启动
- [ ] **USB NAT 规则持久化**: 主机侧 docker 会刷 iptables FORWARD 链，每次连设备要重打 FORWARD + MASQUERADE（-o enp0s20f0u3 + -s 172.16.42.0/24 -o <wan>）；做一个 host 端脚本
- [ ] **改 ssh/sudo 密码**: 正式部署前把设备 user 密码从 <device-sudo-password> 换掉
- [ ] **备份更新**: ~/kupfer-backup-1205.tar.gz 已过时（不含 flavour-denial、新 PKGBUILD、rootfs/denial），重打一份

### 可选 / 低优先级

- [ ] GNOME 备选会话保留评估: gnome.desktop 仍在 wayland-sessions，mutter-mobile 重编译问题仅在保留备选时处理（g-i ABI 冲突）
- [ ] 双电芯电量显示: Denial 状态栏只显示单电芯百分比（bq27z561-0/-1 之和），确认上游是否处理，否则 udev/upower quirk

## 环境备忘

- 设备: serial 570bfecd，B 槽 Linux（sda36 rootfs ext4 LABEL=kupfer_root，sda35 kupfer_boot，boot_b 内核）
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
- [ ] 验证并修正左右声道/各功放 slot 映射（当前硬件读回按 bus 分组）。

- [x] 扬声器停止播放阶段 POST_PMD Main AMP event failed=-110（0016 已处理，7.2.0-7 实测无错误；启动 PUP 问题更早已解决）。
  - 2026-12-18：0016 已在 INT_BOOST 关闭路径将 PDN_DONE 超时降为 warning 并视为成功（PUP/PLL 路径未改）；7.2.0-7 实机播放/停止验证通过：8 颗功放 PLL=0x00000670、GLOBAL_EN=1，停止后约 5 秒挂起时全部清零，dmesg 无 PUP/PDN/Main AMP/Wake/Disable handshake 日志，pw-play rc=0；实际出声与声道映射待听音确认。
  - 2026-12-18：PM8150B SPMI `qcom,haptics@c000` 控制器（非 i2c@5a AW8697）由 0015 驱动；0013 中 AW8697 节点 disabled 以解除 IRQ129 冲突。7.2.0-7 实机 FF_CONSTANT 上传/播放/停止/删除全通过，vdd_hap_boost 播放期 use_count=1、前后关闭，无 dmesg 错误。最终确认本机没有物理振动马达，因此无振感是预期结果；0015 仅提供 PMIC haptics 控制器的软件接口，不作为马达功能验收项。

### 2026-12-18 实测（kernel 7.2.0-7 + csot-fpc 设备包 0.1-3，B 槽）

- [x] **马达 FF 测试（软件）**：`/tmp/test-haptics-aarch64 /dev/input/event0 1200 32767` 上传 FF_CONSTANT、播放、停止并 EVIOCRMFF，rc=0；`qti-haptics` 注册 `/dev/input/event0`，`FF=120070000`，debugfs 有 `effect0..5` 六个预定义波形；`vdd_hap_boost` 播放前关闭、播放中 use_count=1、结束后关闭，dmesg 无错误。
- [x] **振动问题结案（2026-12-18 用户确认）**：本机没有物理振动马达。远程 FF_CONSTANT、PM8150B haptics 寄存器 BUSY、play IRQ、GPIO5/boost 使能均正常，却不能作为存在马达的证据；无振感和无明显马达负载均符合硬件事实。诊断模块已卸载，设备恢复原生 `qti-haptics` 驱动，充电已恢复，无待办。
- [x] **扬声器测试（软件/寄存器）**：`pw-play --target alsa_output.platform-sound.HiFi__Speaker__sink` 播放 6s/3s 440Hz 测试音，rc=0；播放中 bus 1/3 的 0x40..0x43 共 8 颗 cs35l41 均 `PLL=0x00 0x00 0x06 0x70`、`GLOBAL_PWR=0x00 0x00 0x00 0x01`；停止后约 5 秒挂起时 8 颗 GLOBAL_PWR 全部变为 0；播放/停止窗口 dmesg 无 cs35l41/PUP/PDN/Main AMP/Wake/Disable handshake 错误。实际出声与左右/各功放 slot 映射仍需听音确认。
- [ ] **现场听音验收**：用户确认 8 颗功放实际出声及左右声道/功放 slot 映射；振动项已因本机无物理马达结案。
