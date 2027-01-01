# elish 扬声器无声排查 —— 交接文档

> 写给下一个接手的 agent / 未来的自己。2026-12-12 深夜，GLM 会话产出。
> 设备: Xiaomi Pad 5 Pro (elish, sm8250)，Arch Linux (kupferbootstrap 构建)。
> 设备连接: USB 网络共享 `user@172.16.42.1`，sudo 密码 `<device-sudo-password>`（fish 是默认 shell，ssh 跑命令要 `bash -s`）。


> **最终状态（2026-12-20）**：本交接文档记录的是 2026-12-12～19 的无声/PLL/声道映射排查历史。后续已完成：内核 `linux-sm8250 7.2.0-13`（`0018`/`0019` 修复 FE/BE 位宽与 `S32_LE` MSB-24 对齐）、Linux 侧 LADSPA 压缩/限幅插件与默认 `PLAYBACK_DIGITAL_VOLUME = 800`（`device-sm8250-common 0.1-14`）、`pipewire-pulse 1:1.6.12-4` / `wireplumber 0.5.21-3` / `libpulse 17.0+r134+g77d25a1e6-5` 分段音量映射（`-5` 修复重建库 RUNPATH，恢复桌面 Denial 的 `dlopen("libpulse.so.0")`）。当前配置、10%–100% 实测、Android HAL 压缩排查与风险说明见 [speaker-volume-control.md](speaker-volume-control.md)、[speaker-compression-investigation.md](speaker-compression-investigation.md)、[speaker-low-volume-analysis.md](speaker-low-volume-analysis.md)。

## 2027-01-01 声道复核与修复（已实机验证）

- 设备：Xiaomi Pad 5 Pro（CSOT+FPC），内核 `7.3.8-NekoMake-ysarch-20261231`（`linux-sm8250 7.3.8-6`，`device-sm8250-common 0.1-16`）。
- 实测（`pw-play --target alsa_output.platform-sound.HiFi__Speaker__sink`，48 kHz 立体声 1 kHz 测试音，仅左/仅右声道；运行时临时写 `/sys/module/snd_soc_sm8250/parameters/{left,right}_slot`，每次测试后恢复）：
  - 仅左声道 + `left_slot=0`：有声。
  - 仅右声道 + `right_slot=2`（`elish-speaker` 启动写入值；分组或全部功放）：无声；播放期间 `1-0040..43` 的 `0x4820` 为 `0x100/0x102` 交替（按 `name_prefix[1]` 分组）。
  - 仅右声道 + 全部功放 `left_slot=1, right_slot=1`（`0x101`）：有声。
  - 仅右声道 + `left_slot=0, right_slot=1` + 旧前缀分组：用户确认上方两个扬声器（`TRH`/`TRL`）有声。
- 结论：
  1. 本机当前 8-slot/32-bit TDM 配置下，`0x4820` 的 slot 0 为左、slot 1 为右；参考仓库的 `0x02=右` 不适用。
  2. 物理分组应按 I2C 总线/DT 顺序：`i2c3` 的 `T*`（`TRH/TLH/TLL/TRL`）为左，`i2c1` 的 `B*`（`BRH/BLH/BRL/BLL`）为右；按 `name_prefix[1]` 会把每排拆成左右各半（`TRH/TRL` 与 `BRH/BRL` 被分到右声道）。
  3. `elish-speaker` 启动时把 `right_slot` 覆盖为 `2`，是默认右声道完全无声的直接原因。
- 修复（2027-01-01，仓库代码）：
  - `pkgbuilds/linux/sm8250/0001-sm8250-per-codec-tdm-slots.patch` 改为 `j < 4 ? left_slot : right_slot`（DT `sound-dai` 顺序前 4 个为 `T*`、后 4 个为 `B*`），默认 `right_slot=1`；`linux-sm8250` bump `pkgrel=7`。
  - `rootfs/usr/lib/elish-speaker` 启动写 `left_slot=0, right_slot=1`；`rootfs/etc/modprobe.d/50-snd-soc-sm8250.conf` 注释同步；`tools/audio/sync-package.py` 同步到 `device-sm8250-common` 并 bump `pkgrel=17`。
- 主机验证：补丁 `patch -Np1 --fuzz=0` 应用通过；交叉编译 `sound/soc/qcom/sm8250.o` 通过；`python3 -m py_compile`、`tools/audio/test-speaker.py`（9 项）、`tools/audio/sync-package.py --check`、`tools/rootfs/sync-package.py --check` 通过。
- 实机验证（2027-01-01，CSOT+FPC）：
  - 构建并安装 `linux-sm8250 7.3.8-7`（模块 `7.3.8-NekoMake-ysarch-20270101`）与 `device-sm8250-common 0.1-17`；内核包 hook 重建 initramfs 并更新 ESP `/boot/Image`、`elish-csot-fpc.dtb`、`grub.cfg`，重启后 `uname -r` 为 `7.3.8-NekoMake-ysarch-20270101`。
  - `/sys/module/snd_soc_sm8250/parameters/left_slot`=0、`right_slot`=1；`elish-speaker` active，日志 `8/8 factory resistances adopted by DSP; playback unmuted`。
  - regmap `0x4820` 读回：`i2c1`（`B*` 右侧）`1-0040/1-0041/1-0042/1-0043` 全为 `0x101`；`i2c3`（`T*` 左侧）`3-0040/3-0041/3-0042/3-0043` 全为 `0x100`，左右分组与 slot 映射符合预期。
  - `pw-play --target alsa_output.platform-sound.HiFi__Speaker__sink` 播放 48 kHz 立体声 1 kHz 仅左/仅右测试音均成功。
  - 以 150 Hz 低频脉冲分别仅播左/仅播右并触摸确认：左声道对应平板左侧扬声器、右声道对应右侧扬声器，用户确认正常；整首立体声歌曲播放也正常（900 Hz 高频在低音量下不易感知，扫频/白噪声正常）。
- 此前 2026-12-19 按 `name_prefix[1]` 分组的记录已被本段取代。

## 2026-12-19：左右声道/TDM slot 映射修复（代码已改，待上机验证）

- 根因 1：旧 0001 的 `sm8250_amp_addr()` 解析 `cs35l41.1-0040` 时取 `-0040` 的后两位 `00`，全部返回 `0x00`，于是回退为按 DAI 顺序 `j < 4` 分组；这解释了 7.2.0-7 上 bus1 RX1 slot 全为 1、bus3 全为 0。
- 根因 2：CPU TDM `tdm_slot_offset={0,4,8,...}` 把 ch1 映射到 slot4，但 `rx_mask=0x03` 只启用 slot0/1，导致 slot4 实际无数据，只有 slot0（左声道）被送到功放。
- 修复：0001 改为按 `codec_dai->component->name_prefix[1]` 判断左右（`L` → `left_slot=0`，否则 `right_slot=1`），删除 I2C 地址解析；CPU slot 偏移改为 `{0,1,2,3,4,5,6,7}` 与 `rx_mask=0x03` 对齐。0010 重新生成并保持 PLL 配置逻辑；PKGBUILD pkgrel=9。
- 预期 `SP_FRAME_RX_SLOT (0x4820)` 低字节：bus1 0x40/0x42=1、0x41/0x43=0；bus3 0x40/0x43=1、0x41/0x42=0。若实际左右相反，可 `modprobe snd_soc_sm8250 left_slot=1 right_slot=0` 验证。
- 已用 aarch64 交叉编译验证 `sound/soc/qcom/sm8250.o` 通过；已通过 kupferbootstrap 构建 `linux-sm8250 7.2.0-9`（主包 SHA-256 `5c0ccb2b…8d398d`，headers `cac0ed4e…11c8e8d`），产物已放入 `artifacts/`，模块参数确认包含新的 left/right slot 逻辑。尚未上机安装和听音验证。

## 2026-12-19 修正：TDM slot 偏移恢复为 `{0,4,8,12,16,20,24,28}`

- 上一条把 CPU `tdm_slot_offset` 改成 `{0,1,2,3,4,5,6,7}` 是错误方向：DSP `ch_mapping` 按字节/4 字节槽宽解释偏移，`{0,1,...}` 导致 `0x100ef` / `DSP returned error[2]` / `AFE enable for port 0x9020 failed -22`。
- 最终修复（0001 补丁）：保留 `tdm_slot_offset={0,4,8,12,16,20,24,28}`；功放左右声道仍按 `sound-name-prefix` 第二字符判断（`L` → `left_slot=0`，`R` → `right_slot=1`）。0010 补丁保持 PLL 配置逻辑。
- 已构建并刷入 `linux-sm8250 7.2.0-10`：8 颗 CS35L41 的 `SP_FRAME_RX_SLOT` 实测为左侧 0、右侧 1，全部 `GLOBAL_PWR=1`，`aplay`/`pw-play` 返回 0。

## 正式包已安装并完成重启验证（2026-12-12 23:11，上海时间）

- `linux-sm8250 7.2.0-3` 和配套 headers 已通过 PKGBUILD 构建，存放于仓库 `artifacts/`，同时登记到本地 Kupfer 的 aarch64/linux 包仓库。平板已安装主包，原 headers 未额外安装。
- 复用 7.2.0-2 完整编译树增量构建；确认 `.config` 完全一致，并用 0010 更新 sm8250.c，编译源码与临时成功模块的源码逐字节一致。新 machine 模块由构建系统重编并在 modules_install 时签名。未改变其他驱动或配置。内核主体无需重编，因此 uname 编译时间可能仍保持旧值，包版本和模块哈希才是这次修复的标识。
- 正式模块压缩文件 SHA-256：`7b1011fb8237165f5a10633dc471d8de29f796f39751ee4f45e3edb46bcfa580`。主包 SHA-256：`3bb720c9dac3c76a8306e1f6800124bbf2e1dc24414d81543108171110b32761`。
- 安装钩子已成功运行 depmod、mkinitcpio、update-bootimg；用 cmp 核实 `/boot/aboot.img` 与当前 `boot_b` 前对应长度内容一致。boot_a 未修改。
- 已重启：boot ID 从 `faa3f08c-5e9b-4921-92c8-a6dfc968d03b` 变为 `4b89bb97-6c6e-4d6f-a42e-f3ebfe4d9077`。本次启动没有加载 /tmp 临时模块；正式模块签名为 Build time autogenerated kernel key。
- 重启后定向播放：8/8 功放 PLL=0x670，GLOBAL_EN=1，AMP_EN=1，PCM RUNNING；本次启动 PUP timed out=0、Wake failed=0。证据：`diagnostics/speaker/registers-official-after-reboot.log`、`dmesg-official-after-reboot.log`、`install-7.2.0-3.log`、`build-7.2.0-3.log`。
- 尚有停止播放阶段 POST_PMD Main AMP event failed=-110（本次启动记录 9 次），与已解决的 PRE_PMU/PUP 启动超时区分，仍需后续排查；各扬声器及左右声道映射也尚未分别听音验证。
- 回退资料：平板 `/var/backups/elish-before-pll-7.2.0-3/` 保留旧 Image.gz、initramfs-linux.img、aboot.img；本地 Kupfer 包仓库保留 7.2.0-2 原包。
- 构建工具注意：主机 sudo 未能使用旧交接所列密码；通过已有 Docker 权限完成构建。旧 `/tmp/kupferbootstrap` 和 pkg 目录权限会冲突；本次使用独立包装配置目录，最终直接用原交叉编译 chroot 执行 makepkg --noextract，从已准备好的源码继续。不要直接在同一个已打补丁的规范化源码目录重复 prepare()。

## 历史记录：PLL 配置缺失已定位并通过临时模块验证

- 用户反馈：低音量测试初次未听到，随后反馈 “the audio run!”（声音已工作）。
- 根因证据：旧驱动只调用 `snd_soc_dai_set_sysclk()`；cs35l41 的 DAI 回调只配置 FS monitor，因其存在，不会回退到 component 回调。真正写 PLL 的 `cs35l41_component_set_sysclk()` 从未被调用。
- `PLL_CLK_CTRL=0x10` 的正确含义：PLL enable=1，SCLK source，参考频率编码=0（32.768 kHz）；**不是 bypass 标志**。实际 TDM BCLK 为 12.288 MHz，所需频率编码为 0x33。
- 新增 `0010-sm8250-configure-cs35l41-pll.patch`：TERTIARY TDM 启动时显式配置 component PLL 和 DAI FS monitor；检查返回值，去除该分支重复的 codec 配置循环。PKGBUILD pkgrel=3，prepare 的补丁 glob 已扩展至 0010。
- 使用现有内核对应的 GCC 14.1.1、生成头文件及模块元数据，单独编译 `snd-soc-sm8250.ko`，已临时加载到设备。初次 insmod 因 modprobe -r 同时卸载 helper 模块而失败，补载 qcom sdw/offload/common 后成功；原模块文件未修改。
- 实测 8 颗 `PLL_CLK_CTRL=0x670`，component clock 回调及 AFE port start 均返回 0。播放时 8 颗 `GLOBAL_EN=1`、AMP_EN=1、ASP RX1 enabled、输出 mute=0、DSP mailbox=RUNNING；新的 PUP 超时消失，Main AMP PRE_PMU 从约 100 ms 超时降至约 4 ms。
- 证据在仓库 `diagnostics/speaker/`：clock-before.trace、clock-after.trace、registers-after.log、dmesg-after.log、mixer-after.log。before trace 的 cpu_clock freq 字段误用了第 4 参数，不可使用；after 已纠正为第 5 参数并读到 12288000。
- **此段记录临时验证阶段，已被上方正式安装记录取代。** 临时模块在设备 `/tmp/elish-snd-soc-sm8250-pll.ko`，本机 `diagnostics/speaker/snd-soc-sm8250.ko`。
- 仍需验证左右声道/8 扬声器分别输出：实测 bus1 RX1 slot 全为 1，bus3 全为 0，原 0001 地址解析可能未按地址分配，不能宣称立体声映射正确。

以下为先前交接记录；其中“PLL bypass、物理 BCLK 未到”的推断已被上述证据更新。

## 一、问题一句话

8 颗 cs35l41 扬声器功放全部 `PUP timed out (-110)`，无声。**hibernate 死锁已修掉（7.2.0-2 已刷入，`Wake failed` 清零），但 PUP 超时仍在**——真正的第二层根因未解。

## 二、已确认的事实链（全部实测，不要重新怀疑）

### 硬件拓扑
- Gigabyte 无关，那是排查时误判的另一台机器。elish = sm8250 平板。
- 音频链: `MultiMedia1 (FE)` → `TERT_TDM_RX_0 (AFE)` → LPASS TDM master → 8× cs35l41 ASP（BCLK/LRCLK 由 LPASS 输出）
- 8 颗功放: I2C bus1 (1-0040..43) + bus3 (3-0040..43)，控制走 I2C，**音频数据走 TDM**
- DT: `/proc/device-tree/soc@0/geniqup@9c0000/i2c@98c000/speaker-amp@4X/`
- **`cirrus,boost-type = 0` → `CS35L41_INT_BOOST`**（每颗自带升压，非 SHD_BOOST，不走 MDSYNC）——方案 C 的 MDSYNC 假设已证伪
- hw_cfg: boost-peak=4000mA, ind=1000nH, cap=15uF, asp-sdout-hiz=3, GPIO2=alt-func4

### 内核补丁（`pkgbuilds/linux/sm8250/`，源码树参考 `~/elish-fp-work/linux-goodix-fp-spi/`）
- 0001: TDM per-codec slots（left/right_slot 模块参数）
- 0002: WCD938x capture
- 0008: cs35l41 PUP retry（DAPM PRE_PMU 失败后流运行时重试 4 次 150/300/600/1200ms）
- 0009: **本次新增** `cs35l41-disable-runtime-hibernate.patch`——`no_hibernate` module_param 默认 true，`runtime_suspend/resume` 直接 return 0。已编译进 7.2.0-2 并刷入设备

### 7.2.0-2 上验证结果（关键！）
| 检查项 | 结果 | 结论 |
|---|---|---|
| `no_hibernate` 参数 | Y 已加载 | 修复生效 |
| `Wake failed, re-enter hibernate` | **0 条** ✔ | hibernate 死锁已消灭 |
| PUP timed out | 仍 8 颗全超时 | **第二层根因未解** |
| DAPM 事件 | `PRE_PMU: xx Main AMP event failed: -110` ×8 | 同一个死点 |
| 用户态（PipeWire/UCM/speaker-test） | 全正常，PCM `state: RUNNING` | 用户态无辜 |

### 播放中硬件寄存器实测（正确读法见下）
```
PWR_CTRL1   (0x2014) = 0x00000000   GLOBAL_EN=0（驱动超时后清了）
PLL_CLK_CTRL(0x2C04) = 0x00000010   bit4 置位，PLL 仍 bypass，从未 lock
DSP_MBOX_2  (0x13004) = 0x00000000  = CSPL_MBOX_STS_RUNNING（DSP 固件活着）
IRQ1_MASK1  (0x10110) = 0x7FFCFE3F  = INT1_MASK_DEFAULT（probe 写入的正常值）
IRQ1_RAW_STATUS1 (0x10090) = 0x40806000   bit22 残留
IRQ1_RAW_STATUS4 (0x1009C) = 0x82000002   bit1=OTP_BOOT_DONE 挂起过
AFE/TDM     播放期零错误日志，TDM IBIT 12.288MHz 投票静默成功
```

### 排查中踩过的坑（务必避免重蹈）
1. **cs35l41 I2C 格式**: regmap_i2c 是 `reg_bits=32, val_bits=32, 大端`。线上 = 4 字节地址 + 4 字节数据。正确读法:
   ```bash
   sudo i2ctransfer -f -y 1 w4@0x40 0x00 0x00 0x2C 0x04 r4
   ```
   早期 w3/r3 读数（包括"PLL=0x003000"）全部作废。
2. `/sys/kernel/debug/regmap/1-0042/registers` 是 regmap 缓存视图，hibernate/cache-only 期间不反映硬件
3. `TST_FS_MON0` 是配置寄存器不是测量值
4. `IRQ1_MASK` 只控制 INT 引脚，`global_enable` 用的是 `regmap_read_poll_timeout` 直接轮询 STATUS1——mask 与 PUP 超时无关
5. `CS35L41_INT1_UNMASK_PUP (0xFEFFFFFF)` 宏定义了但全源码树零调用（上游就这样，不是 bug）

## 三、当前根因判定

**GLOBAL_EN 置位 → 芯片内部 boot 序列 → 等 PLL lock → BCLK/LRCLK 物理未到达（或时钟配置错误）→ 100ms poll 超时 → 驱动清 GLOBAL_EN → 重试同样死法。**

PLL_LOCK 需要 ASP BCLK。AFE 端口开了、无错误，但 LPASS TDM 引脚可能根本没时钟输出。

两条未收束的线（TODO.md 里有同步记录）:
1. **BCLK 物理未到**: 需示波器，或 dump LPASS LPAIF TDM 时钟寄存器（LPAIF 区域 0x1A04000 起，需自建 ioremap 小模块或 ftrace q6afe）
2. **IRQ bit22 语义**: RAW_STATUS1 bit22 每次超时后残留，没手册不知道是什么（疑 MCLK/PLL error），找到 cs35l41 datasheet（Cirrus 官网要 NDA 注册）核对可一步定位

## 四、下一步建议（按性价比排序）

1. **ftrace 抓 q6afe_dai 的 port start / set_sysclk 返回值**（5 分钟，零成本）:
   ```bash
   cd /sys/kernel/debug/tracing
   echo 1 > events/snd_soc/enable; echo 1 > tracing_on
   # 播放 5 秒
   cat trace | grep -E "q6afe|tdm|sysclk"
   ```
2. **写 10 行 ioremap 模块 dump LPAIF_TDM_REG**（1 小时）: 对照 sm8250 LPAIF 偏移表确认 `LPAIF_TDM_IBIT_CLK_CTL` 是否真的 enable
3. **A/B 排除法**: `modprobe snd_soc_cs35l41 no_hibernate=false` 重跑，确认行为与 7.2.0-1 一致（排除 0009 副作用）
4. **拿 datasheet** 核 bit22 + RAW3 bit29（`0x20000010` 那个 bit29 也出现过）
5. **对照其他 sm8250 移植**: Magma-71453 仓库（0001-0008 补丁来源）里有没有伴随的 AFE/q6 时钟补丁没移植全——**重点怀疑对象**，因为 0001 只改了 codec 侧，AFE 时钟侧若还有缺失补丁，正好解释"投票成功但引脚没时钟"

## 五、构建/刷机速查

- 本仓 PKGBUILD: `~/arch4elish-build/pkgbuilds/linux/sm8250/`（pkgrel=2）
- **kupferbootstrap 实际用的是 `~/.cache/kupfer/pkgbuilds/`**（git clone），改完必须 `cp` 同步过去
- 编译: `echo <device-sudo-password> | sudo -S -E env "PATH=$PATH" kupferbootstrap packages build linux-sm8250 --arch aarch64 --force`
- GitLab archive 解包顶层带 `-<sha>` 后缀，PKGBUILD prepare() 开头已有 mv 归一化（别删）
- src 残留会导致 "previously applied patch"，失败就 `rm -rf ~/.cache/kupfer/pkgbuilds/linux/sm8250/src pkg`
- 推包: `scp` 到设备 `/tmp/` → `sudo pacman -U xxx.pkg.tar.xz --noconfirm` → hook 自动 mkinitcpio + aboot.img + 刷 boot_b → 重启
- 验证: `bash /tmp/verify-speaker.sh`（本仓根目录有源版）
- ccache 大部分命中，重编一轮 ~24 分钟

## 六、验证脚本

`/home/yishan/arch4elish-build/verify-speaker.sh`（设备上 `/tmp/verify-speaker.sh`），内含参数检查/播放/dmesg 统计/寄存器抽查。

## 七、本次会话遗留的小事故（已恢复）

- 主机清理 chroot 时 `umount -f -l` 把系统 cgroup2 连带卸了，docker 全挂；已 `mount -t cgroup2 none /sys/fs/cgroup` 恢复，docker 正常。下次清 chroot 用 `kupferbootstrap chroot` 自带清理或逐个 `umount`。
