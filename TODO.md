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

> 指纹移植（下条 5 步）建议与 0001-0008 补丁的下一轮编译同轮做：一次 qemu 1-2h 编译同时覆盖，
> 步骤 1 的 0009/0010 补丁生成 + config 四项 + DT 摘取都是主机侧准备工作，可先行做完再触发编译。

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
- [x] **传感器正确姿势（重要）**（2026-12-12 全部完成并验证）: hexagonfs + hexagonrpcd + libssc + 补丁版 iio-sensor-proxy 全链路打通，自动旋转实测 OK。架构/编译要点/部署清单见 README.md「传感器 + 自动旋转」章节。遗留: 马达 AW8695（驱动已编入内核但 DT 缺节点，需从小米 Android DT 反查 I2C 地址/reset GPIO/awinic 校准参数）；Magma 的 elish-autorotate/elish-accel-status 未搬（Denial 有原生旋转，暂不需要）
- [x] **iio-sensor-proxy 死循环上游修复跟踪**: 已被传感器栈解决——现在 proxy 有真实 SSC 传感器可读，不再空转。**注意: 之前 mask 过 proxy，重刷 rootfs 时确认 /etc/systemd/system 下无 mask 残留**（当前设备已 active）
- [ ] **Denial 原生 iio-sensor-proxy 支持后删除 denial-iio-bridge**（denialwm/denial#391 backlog）: 上游合并 fallback 后，删 /usr/libexec/denial-iio-bridge + /usr/lib/systemd/system/denial-iio-bridge.service + /usr/share/dbus-1/system.d/org.steinerd.conf，disable 并清理 multi-user.target.wants 链接，rootfs 真相源同步删除（rootfs/usr/libexec/、rootfs/usr/share/dbus-1/system.d/、rootfs/usr/lib/systemd/system/、rootfs/etc/systemd/system/multi-user.target.wants/）
- [x] **指纹硬件与参考方案调研**: elish 家族 DT 同时列出 Goodix/FPC，不能据此断言实机供应商；本机 A 槽 Android 已确认 FPC/Truly。Goodix GF3626 变体保留 wrobelda 的 QSEECOM TEE + goodix_fp + qsee-supplicant + libfprint-goodixqsee 方案（参考 enuma 上游实测）；FPC 增加独立的电源/IRQ与 TA 协议适配。共享 reset GPIO125/IRQ GPIO23，但电源和命令集不同。详见 docs/research-fingerprint.md。
- [ ] **指纹双板/双硬件变体适配（Goodix + FPC，最终均支持 fprintd/GDM）**:
  > **2026-12-13 用户明确要求：原 Goodix 路线完整保留，新增 FPC，不能把公共配置整体替换为 FPC。**
  > 保留 0011 通用 QSEECOM TEE、0012 Goodix 驱动、libfprint-goodixqsee 包、gfenu 备份及已有规则；
  > 后续修改需通过板级 DT/overlay 或明确硬件变体选择区分两者，禁止同时占用 GPIO23/125。
  > libfprint 的目标是同一构建支持两种驱动；FPC 新增不得覆盖或删除 Goodix 支持。
  > **本台测试机实际为 FPC，先在本机验证 FPC；Goodix 变体仍需真实 Goodix 板验证，不能用本机的 1062 判其方案失败。**
  > A 槽 Android 已正常启动（slot=_a，boot_completed=1）；运行时属性
  > `persist.vendor.sys.fp.vendor=fpc`、`persist.vendor.sys.fp.module=Truly`。
  > `ro.hardware.fp.vendor=fpc,goodix` 是支持列表，不能将其中 Goodix 当作实机供应商。
  > 原厂 dumpsys 显示电源键指纹 HAL 正常、当前启动无 HAL death；用户确认曾正常录入/解锁。
  > 证据：`docs/fingerprint-debug-20261213/android-supplier.txt`。
  > **FPC 最新实测**：Android 加载 `fpc1540` 模块，平台驱动名 fpc1020；实际 TA=`fpcenu`，
  > ELF64，原厂日志确认加载为 app 13。运行时 DT 确认电源为 RPMh `ldoc4`/L4C、1.8V，
  > 不是 Goodix 的 L10A/3.008V；reset=GPIO125、IRQ=GPIO23。
  > 已使用原厂 HAL 独立 QSEE 通道执行只读查询：module=10、command=6（sensor OTP info），
  > status=0，hardware_id=0x1811（device=0x1800、factory=0x10、revision=1）；未读取录入模板。
  > 结果：`docs/fingerprint-debug-20261213/android-fpc-hwid.json`；可复现脚本：
  > `tools/fingerprint/query-fpc-hwid.py`（Frida 17.31.1，ADB forward tcp:27043→27042）。
  > fpcenu.mdt+b00..b07 已备份 `/home/yishan/elish-fp-work/ta-backup-fpc-elish/`，含 SHA256SUMS，勿入发布仓。
  > 上游 FPC1540 QSEE 内核补丁已取到 `/tmp/elish-fp-debug/fpc-upstream.txt`；
  > MT6895-Mainline/libfprint 已克隆 `/tmp/elish-fpc-libfprint`，但其 helper 面向 MediaTek/Microtrust，
  > 只能参考 libfprint 接口与上层流程，不能当作已兼容本机 QSEE 的成品。
  > FPC 外层传输已核对：64B request/reply，request[0]=bulk 长度、request[1]=32位 bulk 物理地址；
  > 可评估复用现有 TEE 的地址修补参数（offset=4、width=4），必须验证低于 4GiB 与返回状态。
  > 当前设备保持在 A 槽 Android，未再切回 B、未刷写分区。
  > 临时 Frida server 在设备 `/data/local/tmp/elish-frida-server`，仅监听本机 127.0.0.1:27042；
  > 它用于原厂 HAL 取证，完成 Android 取证后停止并撤销 ADB forward；不要修改已有录入数据。

  > **2026-12-13 本轮结束交接**：按用户要求更新代办后停止，不继续构建、刷写、切槽或重启。
  > 原 Goodix 路线完整保留，FPC 为新增变体；当前完成的是代码接入和离线验证，不能视为指纹登录已完成。
  > 下次从「完整内核出包与 FPC 驱动实测」继续；正式构建前重查共享仓/缓存状态，勿直接复用 `/tmp` 验证产物刷机。
  > 后续顺序：完整内核及 FPC 设备包出包 → 按实际屏幕选 FPC DTB → 安装 fpcenu 固件 → 安排切回 Arch →
  > 检查供电/IRQ/TA → 只读 HWID 查询 → 用户态完整流程 → 两板分别验收。

  - [x] **双变体板级配置与离线验证**：0014 新增 BOE/CSOT 的 `-fpc.dtb`，仅 FPC DTB 禁用原 Goodix 节点并增加 L4C 1.8V；原 Goodix DTB 不变。内核 PKGBUILD=7.2.0-6 打包四个 DTB，设备包新增 boe-fpc/csot-fpc，四种设备包互斥；DTB 编译、GPIO/供电 phandle/节点选择与设备包生成检查通过。
  - [x] **FPC 电源与事件驱动代码**：0014 的 CONFIG_FPC_QSEE_HW=y；按原厂电气时序上电/复位，仅提供 firmware_name 与可 poll(POLLPRI) 的 irq_count sysfs，不接管 SPI/TA。使用独立复制的 7.2.0 头文件 W=1 编译模块通过；rootfs 61-fpc-qsee.rules 在成功 bind 后启动 fpcenu loader。模块未加载设备，实际供电/IRQ 尚未验证。
  - [ ] **完整内核出包与 FPC 驱动实测**：马达构建已由用户取消；保留已有马达补丁，指纹补丁独立接入。完整内核尚未构建/安装，当前仅单独模块与 DTB 验证；7.2.0-6 内核配置/0014 和双变体设备包已同步 kupfer 缓存，验证记录见 docs/fingerprint-debug-20261213/fpc-kernel-validation.md。进入 Arch 测试前选对 FPC 设备包/DTB，不能沿用 Goodix DTB。
  - [x] **FPC 最小 Arch 查询工具代码与离线验证**：新增 `tools/fingerprint/fpc-qsee-probe.c`，复用 0011 通用 TEE 的 4 参数地址修补；只发送 module 10/command 6，非零 TA/TEE 状态立即退出。主机和 AArch64 静态编译通过，8 个模拟成功/失败场景通过；构建说明见同目录 README.md。
  - [ ] **FPC 最小 Arch 查询实机验证**：在新 FPC 内核/DT 下确认 L4C 1.8V、复位完成并加载 fpcenu，再运行探针重现 status=0、HWID=0x1811；目前只有 Android 真机成功，Arch 未验证。当前设备仍在 Android A 槽，未刷写/切槽/重启。
  - [ ] **FPC 用户态完整流程**：确认 init、录入、模板持久化、验证/取消协议，再新增 libfprint 驱动；同一 libfprint 构建保留 goodixqsee。
  - [ ] **分别验收两板**：FPC 本机与 Goodix 实机各自执行 fprintd-enroll/verify、GDM 登录和亮屏解锁；灭屏 IRQ wake 仍单列，不在本轮。
  - [ ] **整理临时调试内容**：0013-fp-debug.patch 定位后归档/合回通用诊断，保留 Goodix 正式支持；勿将删除调试补丁等同删除 Goodix 驱动。
  - [ ] **Android 临时取证环境清理**：后续接手时检查并停止本轮专用 `/data/local/tmp/elish-frida-server`，撤销 tcp:27043→27042 的 ADB forward；当前未重新检查其运行状态，不要误停其他调试进程。

### 2026-12-13 午后实测（内核 7.2.0-6 + csot-fpc 设备包 + fpcenu TA，B 槽重启）

- [x] 7.2.0-6 内核 + 双变体设备包出包装机（csot-fpc 互斥换装 OK），fpcenu.mdt+b00..b07 入 /usr/lib/firmware（md5 与 ta-backup-fpc-elish 一致）
- [x] QSEECOM 底座 OK：qseecom 0x1402000、/dev/tee0 在位、supplicant 两 listener 注册成功（SB phys 0xf020xxxx，全部 <4GiB）
- [x] FPC 电控 OK：fpc_qsee_hw bind 成功、firmware_name=fpcenu；61-fpc-qsee.rules 手动补装后 udev 正确拉起 loader（udevadm trigger --action=bind 验证过）
- [ ] **FPC TA 加载 EINVAL（当前卡点）**：qsee-app-loader stage=acquire errno=22——attach 返回 ENOENT 后 load 阶段 TEE_IOC_OPEN_SESSION(privileged) 被拒，dmesg 无 qseecom 报错（疑在 tee 框架校验层，未到 SCM）。TZ 0x1402000 < TZ.BF.4.0 走 32bit 地址路径已生效。下一步：对照 0011 补丁 qseecom core.c 的 open_session 校验逻辑与 wrobelda enuma 实测差异；fpc-qsee-probe 复现取更细 errno 位置
- [ ] **马达 ENXIO**：aw8695-haptics 11-005a `Failed to read ID register: -6`，i2cdetect -y 11 全空 → 本机 i2c11@0x5a 无马达 ACK（0013 的 GPIO129/130 值来自小米 common.dtsi 通用模板，与本机实际接线不符）。0013 保留；真地址/IRQ 需 Android 侧 dumpsys 或其他 elish 板取证
- [ ] **扬声器 cs35l41_trl(3-0043) 被 0013 炸死（回归！）**：`request_irq(129) -EINVAL` → probe -22 → 六功放只起五颗。根因 = 0013 haptics 节点 IRQ129 与 cs35l41_trl 的 IRQ129（LEVEL_LOW）冲突，haptics 先 probe 占线。修复：0013 改 `status = "disabled"`（或换真 IRQ）+ 内核重编一轮；播放测试复验（含 0010 PLL 配置仍生效）
- [ ] **61-fpc-qsee.rules 固化**：rootfs/ 真相源有、csot-fpc 设备包没带、设备上原本缺失 → 已手动补装。固化进设备包 PKGBUILD（或 image build 后 rootfs 注入），下轮设备包 pkgrel bump 时带上

  > 以下为历史实施与排错记录，以上面的双变体目标和最新实测为准。
  > **2026-12-12 深夜进度（接手从这里继续）**:
  > - ✅ 步骤 1/2 **完成**: 0011-qcom-qseecom-tee-driver.patch（3307 行，wrobelda 分支 vs 主线 v7.1 的完整 diff，
  >   我们的 pmOS 7.2 树在 qcom_scm/mdt_loader/tee.h 上与主线 v7.2 **逐字节一致**→补丁干应用零失败）+
  >   0012-goodix-fp-spi-driver.patch（984 行，含 DT 三段；hunk3 pinctrl 上下文按我们树手工调整过）。
  >   两驱动+qcom_scm 干编译通过，elish-csot.dtb 编译通过且 fingerprint 节点在位。
  > - ✅ config 四项已改入 kupfer 树 pmos-sm8250-fork.config（SHMBRIDGE/QSEECOM/TEE_QSEECOM/GOODIX_FP_SPI 全 =y），
  >   并复盘回本仓 pkgbuilds/linux/sm8250/pmos-sm8250-fork.config（本仓原 sm8250.config 是过时 6.6 旧副本，勿用）。
  > - ✅ PKGBUILD pkgrel=4 + source 18 项对齐，已同步 kupfer 树；旧 src/pkg 已清。
  > - ✅ 用户态 PKGBUILD 已写好（本仓 main/ 下）: qsee-supplicant（_commit=36e0668）+ libfprint-goodixqsee
  >   （goodix-qsee 分支 1.94.100，provides/conflicts 覆盖 ALARM libfprint，udev_rules=disabled 用我们自己的 rules）。
  >   **尚未编译**——需 kupferbootstrap packages build 或先在设备上试装。
  > - ✅ rootfs 固化三件已入位: etc/udev/rules.d/60-goodix-qsee.rules（自动拉 qsee-app-loader@gfenu）+
  >   etc/pam.d/gdm-fingerprint（独立 PAM 栈，勿合并进 gdm-password）+
  >   etc/systemd/system/fprintd.service.d/device-policy.conf（DeviceAllow goodix_fp + char-tee）。
  > - 🔄 **内核 7.2.0-4 编译后台进行中**（kupferbootstrap，2026-12-13 00:21 起，docker chroot 编译阶段）。
  >   出包位置 ~/.cache/kupfer/packages 或直接推设备 pacman -U。
  > - ⏳ 待做（设备侧）: ① 推 linux-sm8250 7.2.0-4 → pacman -U（hook 自动 aboot.img+boot_b）→ 重启；
  >   ② dmesg 验证 goodix_fp misc 节点 + /dev/tee0 + sysfs firmware_name=gfenu；③ 编译/安装 qsee-supplicant +
  >   libfprint-goodixqsee + fprintd（ALARM extra 有）+ gfenu 固件放 /usr/lib/firmware；
  >   ④ `gfharness --enumerate` 探 TA 兼容性（唯一风险点，无破坏）；⑤ fprintd-enroll → GDM 登录。
  > - ⚠️ gfenu 固件提取: A 槽 Android /vendor/firmware_mnt/image/gfenu.mdt+b00-b07（vendor 在动态 super 分区内，
  >   最省事 = qbootctl set_active a 重启 Android adb pull，再切回 b）。fprintd 在 ALARM extra（1.94.5）已确认存在。
  > - ⚠️ 设备 USB 昨夜断开（172.16.42.1 不通，主机 gadget 网卡消失），开机时间回 1972 记得先 date -s。
  >
  > **2026-12-13 白天进度（接手从这里继续）**:
  > - ✅ 内核 7.2.0-4 已装设备并重启验证：goodix_fp misc 节点 + uinput-goodix 注册、
  >   vreg_l10a_3p0=3.008V、/dev/tee0+/dev/teepriv0、sysfs firmware_name=gfenu 全部在位。
  > - ✅ gfenu TA 已从 **modem_a 分区**提取（不是 vendor；`/vendor/firmware_mnt`=modem 挂载点，vfat，
  >   `/image/gfenu.mdt+b00..b07`），已装 /usr/lib/firmware + 主机备份 ~/elish-fp-work/ta-backup-elish/。
  > - ✅ qsee-supplicant 0.1.1-2 已编译安装（本地 tarball 源，chroot 内 git clone 会挂），
  >   qsee-app-loader@gfenu 加载 TA 成功（dmesg: loaded 'gfenu' as app 4），listener 10/28672 注册成功。
  > - ⚠️ 早期 `gfharness --enumerate` 的成功判断已撤回：DETECT_SENSOR(1000)/INIT(1001)
  >   返回 1062（传感器不可用），仅说明 TA 命令可达，尚未证明真实传感器通信；
  >   **卡在 INIT_FINISHED(1005)**：TA 期间发起 listener 10（文件系统服务），supplicant 应答后
  >   内核 LISTENER_RESPONSE 被 TZ 拒：dmesg `failed to answer listener 10: -22` → `scm call failed with error -22`。
  > - 🔍 排查结论：回复格式 (id,status) 与小米下游 qseecom/LKML 同源 RFC 一致；怀疑 elish TZ 要
  >   **whitelist 变体**（cmd 5，4 参数：id,status,sglist_ptr,sglist_len）或 listener sb 物理地址 >4GB。
  >   **已加实验补丁 0013-fp-debug.patch**（临时，验证后删/合回 0011）：打印 sb 物理地址、每次回复
  >   id/status/ret，并提供运行时开关 `/sys/module/qcom_scm/parameters/qseecom_listener_whitelist`
  >   一次编译测两种格式。PKGBUILD 已临时加 0013（source 19 项）。**已编译安装并重启生效。**
  > - **2026-12-13 12:35 接手实测**：SSH 可达，uptime=236s，uname=7.2.0，
  >   `qseecom_listener_whitelist=N`，两个 QSEE 服务均 active。本轮启动注册地址：
  >   listener 10=`0xfe200000`/20480B，28672=`0xfe205000`/516096B，均 `above 4G: 0`；
  >   因此本轮可排除 listener 共享缓冲本身超过 4GB 的假设。
  >   sudo 输入错误曾触发临时锁定，用户确认密码有效；现已恢复（后续用独立脚本文件，避免 stdin 冲突）。
  >   **whitelist 测试顺序修正**：若 TZ 已卡死，先重启，再设开关为 1，最后跑 harness；
  >   运行时开关不跨重启保存，不能先设为 1 再重启。
  > - **12:39–12:42 对照实测**：普通 cmd 3 曾连续成功应答 listener 10 四次
  >   （next result=1/1/0/1），第五次才 -22；因此并非 cmd 3 完全不受支持。
  >   重启后设 whitelist=Y，cmd 5 在第一次 listener 10 应答就 -22（INIT 阶段）。
  >   两次 DETECT_SENSOR 均为 1062 (`GF_ERROR_SENSOR_NOT_AVAILABLE`)，不是成功；
  >   必须重新核查传感器供电/reset，不能将此前“通信成功”当作已确认事实。
  >   已再次重启清除 TZ 卡死；待 SSH 就绪后运行 `/tmp/elish-fp-debug/run-plain-debug.sh`
  >   （主机脚本，需 scp 到设备 /home/user 后 sudo bash 执行）。
  >   调试 supplicant 已上传设备 `/home/user/qsee-supplicant-debug`，主机源码在
  >   `/tmp/elish-qsee-debug`；仅添加请求/回复日志，protocol tests 通过，notify 测试受沙箱 bind 限制失败。
  >   脚本以 /run 下临时 unit drop-in 启用调试版，重启即恢复原程序；失败后要再重启。
  > - **13:01 最新结论（本轮无重启）**：只测 DETECT_SENSOR，0.5/2/5 秒等待均 1062。
  >   用户确认原厂 Android 下曾正常录入/解锁。只读检查官方 DT 与本机 vendor，
  >   原厂 HAL `libgf_hal.so:gf_hal_open` 在 payload[512] 写 4，失败后试 3/2/1；
  >   这些参数也均 1062。按原厂“供电→复位→加载 TA→检测”顺序再次测试，
  >   确认 gfenu app 4 卸载、重新加载为 app 5，四组仍全 1062，未触发 SCM 错误。
  >   保持供电时 GPIO125=high，L10A=3.008V；测试结束已复核 GPIO125=low、两个正式服务 active。
  >   临时 /run 服务覆盖已随此前重启清除；保存日志时曾 SSH banner 超时，
  >   用户点亮屏幕后连接恢复，uptime 连续（601s），未重启。
  >   **SCM 原始错误已用 kprobe 确认**：cmd3 失败时 a0=-2，a1=-23，a2=a3=0。
  >   文件请求序列：fingerprint_version open/write/close 成功；gf_calibration.so open=-1，
  >   GET_ERRNO=2 后失败。注册其余 7 个已知 listener 作仅返回不支持的探测后，
  >   没有收到额外 listener 请求，失败点不变；不能据此解释 a1=-23 的语义。
  >   下一步先定位传感器不可用（实际供应商、TA 的 SPI 访问及板级差异），
  >   不要继续在 DETECT/INIT 失败后调用 INIT_FINISHED，避免无意义的卡死和重启。
  >   实验日志与可复现脚本见 `docs/fingerprint-debug-20261213/`。
  > - **13:12 无重启日志探测**：临时外部模块 `elish_qsee_log` 按同机型 tz_log.c
  >   注册 32KiB QSEE 日志环成功（phys=0xfe300000，ret/result=0）。检测后 ring wrap/offset
  >   仍为 0；静态确认 gfenu 的主要日志函数 0xe308 为 `movs r0,0; bx lr`，
  >   start_log_record/get_logbuf 也为空函数，因此没有内部 SPI 日志可读。
  >   模块源码及 ko 在主机 `/tmp/elish-fp-debug/qsee-log-module/`；为防 TZ 写入已释放内存，
  >   注册成功后不提供卸载入口，缓冲保留至正常重启。用户随后明确要求切回 A 槽 Android，
  >   准备读取实际指纹供应商属性（DT 与 vendor 均包含 Goodix/FPC，尚未确认实机供应商）。
  >   已执行 `qbootctl -s 0`，回读确认 A Active=1、Bootable=1，B Active=0；
  >   随后 `systemctl reboot` 正常重启，等待 Android/ADB 上线。尚未刷写任何分区。
  > - 🔧 libfprint-goodixqsee 包三坑已修：`-Dtests` 不存在→`-Dinstalled-tests=false/-Ddoc=false/-Dgtk-examples=false`；
  >   makedepends 补 `glib2-devel`（glib-mkenums 在其中）；源码 transport.c 缺 `#include "goodix-qsee-proto.h"`
  >   （上游 commit bug）已在 tarball 补上。重编中。
  > - ⚠️ TZ 一旦 listener 被拒会卡住后续 QSEECOM 调用 → 每次测 gfharness 前需重启设备。
  > - 注意：设备 pacman 源是清华 tuna（ustc 已墙），kupfer chroot 偶发 ustc 超时重试即可。
  1. **内核补丁**: `git format-patch` 从 ~/elish-fp-work/linux-{goodix-fp-spi,qcom-qseecom-tee} 两分支（各为相对 v7.1 的独立 series）→ 生成 0009/0010 补丁接进 pkgbuilds/linux/sm8250/ PKGBUILD（source/prepare 同现有 8 补丁模式）；注意 mdt_loader.c 扩展和 uapi tee.h 是 qseecom-tee 分支带的
  2. **config 四项**: `CONFIG_QCOM_TZMEM_MODE_SHMBRIDGE=y`（改，现为 GENERIC，sm8250.config L2083-2086）+ `CONFIG_QCOM_QSEECOM=y`（开，L2086）+ `CONFIG_TEE_QSEECOM=y`、`CONFIG_INPUT_GOODIX_FP_SPI=y`（新；QCOM_MDT_LOADER/TEE 已 =y 备好）
  3. **DT**: 从 wrobelda elish-common.dtsi 摘 fingerprint 节点（goodix,gf3626 + interrupts 23 EDGE_RISING + reset 125 + vdd-supply vreg_l10a_3p0 + firmware-name="gfenu" + fp_int_default pinctrl）合入本仓 DT 来源（pmOS sm8250 fork 7.2.0 的 elish dts，先 diff 再摘）
  4. **固件+用户态**: A 槽 Android 提取 gfenu.mdt+b00-b07 → /lib/firmware（勿入 git）；打包 qsee-supplicant（check() 跑 make check）+ libfprint goodixqsee 分支（ALARM fprintd ABI 先核对）+ udev 60-goodix-qsee.rules + systemd 两 unit（supplicant 先于 qsee-app-loader@gfenu）+ /etc/pam.d/gdm-fingerprint（与 gdm-password 分离，勿动 ssh 栈）+ fprintd DeviceAllow drop-in（/dev/goodix_fp rw + char-tee rw）
  5. **设备验证（按破坏性递增）**: 重刷内核+DT → dmesg 见 goodix_fp misc 节点 + /sys…/firmware_name=gfenu → `gfharness --enumerate`（无破坏，验 TA 兼容性/184B 响应）→ fprintd-enroll → GDM 登录 → Denial 解锁；IRQ wake 依赖 dwc3 suspend 修复（另一 TODO），先只做亮屏解锁
   风险提示: elish 的 gfenu 与 enuma 版本差异未验证，步骤 5 的 enumerate 若命令号/payload 尺寸对不上，回 docs/research-fingerprint.md §风险 重新对协议
   实施备注: 补丁编号现役为 0011（qseecom-tee）/0012（goodix-fp-spi）——research 文档写 0009/0010 时扬声器补丁尚未占用；
   两分支是浅克隆 squash 提交，补丁用「wrobelda vs 主线 v7.1 全量 diff」生成（v7.1 tag 已 fetch 进 ~/elish-fp-work 两个仓库）。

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

- [ ] 扬声器停止播放阶段仍有 POST_PMD Main AMP event failed=-110，需独立排查（启动 PUP 问题已解决）。
