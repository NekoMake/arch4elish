# elish 扬声器排查与当前修复状态

> **状态更新（2026-12-20）**：本文件保留低音量根因排查的历史过程与数据。后续结论：FE/BE 位宽与 S32_LE MSB-24 对齐问题已由内核 `0018`/`0019` 修复（`linux-sm8250 7.2.0-13`）；当前 Linux 侧通过 LADSPA 压缩/限幅插件与 `PLAYBACK_DIGITAL_VOLUME = 800` 控制高音量失真，并通过本地重打包 `pipewire-pulse 1:1.6.12-4`、`wireplumber 0.5.21-3`、`libpulse 17.0+r134+g77d25a1e6-5` 将百分比映射改为分段曲线。当前包为 `device-sm8250-common 0.1-14`。最新配置、10%–100% 实测与风险说明见 [speaker-volume-control.md](speaker-volume-control.md)，Android HAL 压缩排查与 Linux 山寨版方案见 [speaker-compression-investigation.md](speaker-compression-investigation.md)。下文提到的 `0.1-6`、`865/20` 等为当时历史状态。

仓库和 rootfs 是配置来源，设备接收构建包。本报告记录的低音量排查阶段，最后构建版本为 `device-sm8250-common 0.1-6`；该阶段的安装和最终听音验证结论已被上述后续修复取代。

## 已确认的问题

- 初始设备采用 817/18，而 rootfs 副本为 913/20，打包输入与副本不一致。
- 八颗功放最初采用默认阻值，CAL_SET_STATUS=1。原机 persist 的八份出厂校准完整，文本/二进制与校验和均有效，实际加载的位置系数也正确。
- 校准需在 DSP 核心启动前缓存。运行后写入的瞬时读回不能证明采用成功。0.1-4 已验证八颗 CAL_R_SELECTED 与出厂值一致，CAL_SET_STATUS=2，音频 profile 关闭/重开后也能恢复。
- 用户反馈校准修复、以及 913/18 增益设置后仍然很小，因此校准不是已证实的唯一音量根因。
- Firefox 曾直接独占 ALSA PCM，导致 PipeWire 只剩虚拟输出。经用户批准关闭 Firefox 后恢复；已安装官方 pipewire-alsa，并加入 Denial flavour 依赖和 rootfs 默认 ALSA 路由链接。

## Magma 项目的实际设置

参考 [音频文档](https://github.com/Magma-71453/xiaomi-mipad5pro-archlinuxarm/blob/main/docs/audio.md)、[UCM](https://github.com/Magma-71453/xiaomi-mipad5pro-archlinuxarm/blob/main/configs/rootfs/usr/share/alsa/ucm2/Xiaomi/elish/HiFi.conf) 和 [模块参数](https://github.com/Magma-71453/xiaomi-mipad5pro-archlinuxarm/blob/main/configs/rootfs/etc/modprobe.d/50-snd-soc-sm8250.conf)：

- 数字音量 865（+6 dB），模拟音量 20；文档记录 817 太小、913 在较高软件音量下有削波噪声。
- 保留 DSP、DRE 和位置保护系数，桌面滑块控制软件音量。
- 左选择值 0，右选择值 2；本机此前右选择值为 1。

0.1-6 已在仓库采用 865/20，并由校准服务初始化现有驱动的 left_slot=0、right_slot=2（此段为历史状态）。2027-01-01 复核：本机当前内核（`linux-sm8250 7.3.8-6`）实测左声道为 slot 0、右声道为 slot 1，`right_slot=2` 时右声道无声；`0001` 已改为按 DAI 顺序分组（`T*`/`i2c3` 左、`B*`/`i2c1` 右），`elish-speaker` 启动改为 `left_slot=0, right_slot=1`。已构建并在设备验证 `linux-sm8250 7.3.8-7`（`7.3.8-NekoMake-ysarch-20270101`）与 `device-sm8250-common 0.1-17`：`0x4820` 左侧 `T*` 全为 `0x100`、右侧 `B*` 全为 `0x101`，左右测试音播放成功；详见 `docs/HANDOFF-SPEAKER.md`。

## 配置来源与验证

规范文件为 rootfs 中的 HiFi.conf、usr/lib/elish-speaker、usr/lib/systemd/system/elish-speaker.service。`tools/audio/sync-package.py` 同步设备包输入及校验和；`--check` 检查一致性。保留麦克风配置。

服务只读挂载 persist（ro,noload），检查位置固件并缓存逐颗校准；DSP 运行后核对所有选定阻值，成功才解除数字静音。失败保持静音，不修改 persist。

`tools/audio/test-speaker.py` 的九项回归测试覆盖编号顺序、字节序、错误数据拒绝、启动前缓存、采用值检查和静音行为。`verify-playback.sh` 使用静音 PCM 核对实际选定阻值。构建与实机日志位于忽略入库的 diagnostics/speaker-volume，构建及回退包位于 artifacts。

误删未提交内容后，生产配置已从 /tmp/elish-audio-build 及最后的 0.1-6 包恢复并逐字节核对；同步工具、测试及此记录根据会话重建，九项测试通过。

## 本轮硬件与声学确认（Magma B-036 对照）

- Magma `B-036` 要求的条件本机已满足：八颗 `Digital PCM Volume=865`（`0x6000=0x8184`）、`Analog PCM Volume=20`（`0x6c04=0x280`）、`PLL_CLK_CTRL=0x00000670`、`DSP1 booted/running=Y`、`DSP1 Preload=on`、`DRE=on`、`no_hibernate=Y`。Magma 文档明确该结论仅为听音验证、声学指标未量化，且 865 比 913 低 6 dB，因此不能直接当作本机根因结论。
- 播放期间八颗 CS35L41 读回：`PWR_CTRL1(0x2014)=0x1`（GLOBAL_EN）、`PWR_CTRL2(0x2018)=0x3721`、`PWR_CTRL3(0x201c)=0x01100010`（bit4 CLASS H + bit20 DRE）、`0x2c04=0x670`、`0x6000=0x8184`、`0x6c04=0x280`、`0x6404=0x02aa1905`、`DSP1_RX6=0x29`。播放结束后 `0x201c` 回到 `0x01100000`，其余保持。
- Protection DSP 状态：八颗 `cd ATTENUATION=0x007fffff`（约 1.0，无衰减）、`REDUCE_POWER=0`、`SPK_OUTPUT_POWER=0`、`BDLOG_ABNORMAL_MUTE=0`、`DLOG_OVER_TEMP_COUNT=0`、`BDLOG_OVER_EXC_COUNT=0`；播放时 L 类功放 `CSPL_TEMPERATURE` 随播放变化，H 类固定 `0x064000`。
- 逐颗单变量 A/B（只保留一颗 `865`，其余写 `0xA67C` 静音）确认八颗都有输出，但 1 kHz 下 `TLL/TRL/BLL/BRL`（L 类）显著强于 `TLH/TRH/BLH/BRH`（H 类，低 15–27 dB）；6 kHz 下 `TLH` 反比 `TLL` 高约 5.4 倍。H 类 `.bin` 为 4532 字节、L 类为 4556 字节且带 `client_tuning_name`（如 `2016-A-TLL-PA4_picl_attack_release`）。结论：H/L 是高频/低频扬声器配对，带 Protection DSP 分频/EQ，不是四颗不工作。
- 测量注意：设备 sink 软件音量曾从 140% 漂到 105%，PipeWire 为立方音量映射，会显著改变测量幅度；后续 A/B 必须每次显式设置并记录音量。主机 USB 麦克风录制同一 1 kHz 音时频率在 `1003.5/995.25 Hz` 间跳变，用主机自身播放同一 WAV 复现，属于主机采集链路时钟伪影，不是设备输出问题。
- 待验证单变量：`DRE` 开关、`PCM Source=ASP` 绕过 DSP、`VPBR_CFG=0x0200530E`、`PWR_CTRL3 bit12`、`DSP1_RX6=0x21`、`Digital 913` 与 `865` 对照；以及 Android `DSPVolumeSynchronizer`/ACDB 路径和 `.bin` 中 `amplifier_gain=18.5` 与当前 `Analog=20`（+20.5 dB）的关系。


## 交接后续：固定音量的 DRE 对照

- 首轮播放前 140%、播放后 54%，用户确认测试期间手动调过音量，该轮作废；不能据此推断自动音量恢复异常。
- 用户确认保持音量与摆位后重做 DRE on/off/on；三段播放前后均读回 140%，八颗开关均通过硬件 `0x201c` 读回。测试音 `/tmp/elish-both-6s.wav`，主机 USB 麦克风、48 kHz 单声道录音。
- 单频 Goertzel 中位幅度分别为 0.016788 / 0.018953 / 0.019534，峰频分别 996.0 / 995.5 / 1003.75 Hz。由于采集链路频率跳变，单个频点幅度可能随窗口变化，不能直接将此差值当作增益。
- 补算 ffmpeg 1000 Hz、200 Hz 带宽滤波后的 0.5 秒窗口 RMS（0.05 秒步进，保留大于最大值一半的窗口），中位值分别为 0.01357706 / 0.01357798 / 0.01383281。DRE off 相对两个 on 基线为 +0.001 / -0.162 dB，没有显示大幅响度收益。该结果只覆盖本次 1 kHz 测试电平，不能排除其他频率或动态下的影响。
- 测试后八颗 `PWR_CTRL3=0x01100000`，DRE on，软件音量恢复 140%。结果及复现脚本保存在忽略入库的 `diagnostics/speaker-volume/followup/`；原始录音位于 `/tmp/opencode/meas-dre2-*.raw`。
- Android 静态证据补充：厂商 `adsp_avs_config.acdb` 包含 `capi_v2_cirrus_sp.so`、`capi_v2_cirrus_sp`、`CIRRUS_SP` 注册字符串，且对应库存在。库中有 volume_control / attenuation_override 函数及“Negative volume control attenuation values not supported”字符串。这支持模块随固件交付/注册，但仍不能证明播放拓扑实际启用了该模块，也不能证明 `volume_change` 会提供额外正增益。

### VPBR 单变量对照与最终恢复

- 默认 `0x02aa1905` → Android `0x0200530e` → 默认；八颗硬件读回均符合设定，三段播放前后软件音量均为 140%。
- 1 kHz / 200 Hz 带宽 RMS 的稳态中位值为 0.0110910 / 0.0119976 / 0.0167095；最后一段最大窗口达 0.0270784，阈值筛选后仅剩 26 个窗口，前两段各约 124 个。这说明后基线存在明显异常/非稳态，不能用此轮确定 VPBR 的因果收益。异常来源尚未定位，不以频率跳变或环境声作确定解释。后续应先检查原始录音和固定时间窗，再重复测试。
- 没有据此修改生产配置。最终逐颗直接 I2C 验证：`0x201c=0x01100000`、`0x6000=0x8184`、`0x6c04=0x280`、`0x6404=0x02aa1905`，32 项断言全部通过；sink 为 SUSPENDED、音量 1.40、elish-speaker.service 为 active。证据 `diagnostics/speaker-volume/followup/final-hardware.txt`。
- 本轮没有测试 ASP 绕过、Digital 913、brownout bit12 或 RX6 CLASSH；也没有重启服务、重建/部署内核。最终根因仍未确定。

### 安静环境重测 VPBR

用户说明上一轮期间在打电话，并要求安静后重测。重复默认→Android→默认，三段播放前后软件音量均为 140%，八颗 VPBR 硬件读回均符合设定。

同一 1 kHz 测试音，1000 Hz / 200 Hz 带宽滤波后的稳态窗口 RMS 中位值为：

| 配置 | 中位 RMS | 有效窗口 |
| --- | ---: | ---: |
| 默认（前） | 0.01188796 | 124 |
| Android 0x0200530e | 0.01211665 | 125 |
| 默认（后） | 0.01153723 | 124 |

Android 值相对前、后默认值分别 +0.17 / +0.43 dB，前后默认基线相差约 0.26 dB；这次未见上一轮的异常峰值/窗口大量被排除现象。在当前测试电平与频率下，没有显示可解释严重低音量的提升，不能把小差值当作已证实的配置收益，也不能外推到所有电平或音乐动态。

已恢复默认 VPBR，并重复完成八颗增益、DRE、VPBR 共 32 项寄存器断言；sink SUSPENDED、音量 140%、服务 active。新结果与脚本为 `diagnostics/speaker-volume/followup/vpbr2_*`，原始录音为 `/tmp/opencode/meas-vpbr2-*.raw`。未修改生产配置。

## Android 对照与根因确认：FE/BE 位宽不匹配

设备随后进入 Android 槽 `_a` 做直接 ALSA（`tinyplay`）对照，全程低音量（`STREAM_MUSIC=20`、`Digital PCM Volume=625`、`AMP PCM Gain=18`），测试后已恢复 Android 基线混音器与空闲寄存器（`DIGVOL=817`、`0x6000=0x8004`、`AMP=18`、`0x6c04=0x253`、`0x2c04=0x670`、`0x4808=0x20200000`、`0x4840=0x18`、`TERT_TDM_RX_0 Format=S24_LE`、路由关闭）。

### Android S16/S24 与 PLL、ASP 位宽

- Android HAL/ACDB 校准不是低音量根因：直接 `tinyplay` S24 绕过 HAL/ACDB，在相同 CS 增益下 RMS 与 HAL 基线相当或更高；MiSound/Dolby 效果移除对 1 kHz 幅度无影响，ACDB ID 15 也反而比 10011 响约 +6.6 dB。
- Android S16 原始播放无声的原因已定位：S16 `hw_params` 会把 PLL 设为 6.144 MHz（`0x2c04=0x510`）。若播放前 PLL 已保持 12.288 MHz（`0x2c04=0x670`），驱动打印 `Ignore duplicate PLL setting` 并保持硬件频率，S16 即可发声；播放中再写 `0x2c04=0x670` 不能替代启动前设置。
- 干净对照（`/tmp/opencode/tiny_s16_clean.py`，7 秒 WAV，`DIGVOL=625`、`AMP=18`）：S24 中位 RMS `0.01122034`；S16 原始 `0.00174207`（底噪）；S16 + 播放中写 PLL `0x670` 为 `0.00184457`（仍底噪）。
- S16 ASP 位宽单变量（`/tmp/opencode/tiny_s16_asp.py`，预置 PLL `0x670`）：`ASP_WIDTH_RX=16`（`0x4808=0x10100000`、`0x4840=0x10`）为 `0.00732986`；`ASP_WIDTH_RX=32` 为 `0.01319–0.01488`；S24 参考 `0.01438096`。即 ASP RX 位宽 16→32 在 S16 下约提升 5.5–6.0 dB。
- 这同时解释了 Linux CS35L41 驱动差异：Linux 将 `ASP_WIDTH_RX` 与 `SP_RX_WL` 都设为 `asp_wl=params_width`；Android 使用 `asp_wl=params_width`、`asp_width=params_physical_width`，S24 时为 `ASP_WIDTH_RX=32`、`SP_RX_WL=24`（`0x4808=0x20200000`、`0x4840=0x18`）。

### FE/BE 格式不匹配的直接复现

Android 侧用 `tinyplay` + 混音器 `TERT_TDM_RX_0 Format` 构造单变量对照（`/tmp/opencode/tiny_mismatch.py`，均 `DIGVOL=625`、`AMP=18`）：

| 组合 | FE (ASM) | BE/TDM/CS | 播放中 CS 配置 | 中位 RMS |
| --- | --- | --- | --- | ---: |
| `s24fe-s24be` | S24 | S24 | `0x4808=0x20200000`, `0x4840=0x18`, PLL `0x670` | 0.01423693 |
| `s16fe-s24be` | S16 | S24 | 同上 | 0.01388693 |
| `s24fe-s16be` | S24 | S16 | `0x4808=0x10100000`, `0x4840=0x10`, PLL `0x510` | 0.00029262 |

`S24 FE → S16 BE` 相对一致 S24 基线下降约 **33.7 dB**，直接复现了 Linux 的路径。Linux 侧证据：

- PipeWire sink 实际为 `s24-32le 2ch 48000Hz`，FE `q6asm_dai_hw_params()` 据此设 `bits_per_sample=24`。
- `sm8250_be_hw_params_fixup()` 把 BE 强制为 `S16_LE`，`q6routing` 将 BE 的 16-bit 传给 `q6adm_open()`，`q6tdm` 与 CS35L41 也按 16-bit 配置；Linux CS 驱动还把 `ASP_WIDTH_RX` 设为 16。
- Linux 相对 Android `tinyplay` S24 的等效增益高约 40.8 dB，但声学 RMS 低约 42.7 dB；其中约 33.7 dB 来自 FE 24-bit/BE 16-bit 不匹配，约 6 dB 来自 Linux CS `ASP_WIDTH_RX=16`（Android S24 为 32），合计约 39.7 dB，与观测到的幅度差吻合。

**结论**：Linux 音量偏低的根因已确认，首要原因是 PipeWire FE `S24_LE` 与 BE fixup 强制 `S16_LE` 的位宽不匹配；次要原因是 Linux CS35L41 未按 `params_physical_width` 设置 `ASP_WIDTH_RX`（16 而非 32，额外约 6 dB）。ADM topology 差异（Linux `0x00010312` vs Android `0x1000a100`）不再是主因候选，待格式修复后再评估剩余差异。

### Linux 侧直接 ALSA 预修复复现

切回 Linux `_b` 后，用 `aplay -D hw:0,0` 直接播放同幅度（0.2）、同频率（1 kHz）的 4 秒 raw，绕过 PipeWire 软件音量，八颗硬件统一设为 `Digital PCM Volume=625`、`Analog PCM Volume=18`；播放中八颗读回均为 `SP_FORMAT=0x10180000`、`SP_RX_WL=0x10`、`PLL=0x670`。主机 USB 麦克风 source 276 录音，按 1000 Hz/200 Hz 带通稳态窗口 RMS 比较：

| Linux 直接 ALSA 组合 | FE | BE（fixup 后） | 中位 RMS | 相对 S16 一致基线 |
| --- | --- | --- | ---: | ---: |
| `s16fe-s16be` | S16_LE | S16_LE | 0.0219951 | 0 dB |
| `s24fe-s16be` | S24_LE | S16_LE | 0.00042411 | 约 -34.3 dB |

**数据更正（2026-12-19 晚）**：上表 Linux 预修复 S24 行使用的旧 raw 文件为 3 字节打包格式（`1,152,000` 字节），被 `aplay -f S24_LE` 按 4 字节容器读取，样本错位；之后还发现 S24 录音受环境/语音噪声影响，早期 `final_ab_results.json` / `reliable_ab_results.json` 的 S24 “中位 RMS”不能作为 S24 有效输出证据。因此上表 S24 数值只保留作历史记录，不能作为定量依据。Android 侧的 FE/BE 位宽错配对照（`tinyplay`，有效 S24 文件）仍成立；Linux 侧根因由后续寄存器与 MSB 对齐实验确认。测试后已恢复 `865/20` 并确认 sink `SUSPENDED`。

### Linux `0018` 部署与 S24 对齐问题

- `0018-sm8250-cs35l41-fix-fe-be-bitwidth.patch`（`pkgrel=12`）已部署到 Linux `_b`。修复内容：`sm8250_be_hw_params_fixup()` 对 `TERTIARY_TDM_RX_0` 保留 FE 格式（其他 BE 仍强制 `S16_LE`）；`cs35l41_pcm_hw_params()` 使用 `ASP_WIDTH_RX/TX=params_physical_width`、`SP_RX_WL/TX_WL=params_width`。
- 寄存器确认修复生效：S16 播放时 `SP_FORMAT(0x4808)=0x10180000`、`SP_RX_WL(0x4840)=0x10`；S24 播放时 `0x4808=0x20180000`（ASP RX width=32）、`0x4840=0x18`（WL=24），PLL `0x2c04=0x670`，`0x6404=0x02aa1905`，`0x201c=0x01100010`。
- 但标准 ALSA `S24_LE`（低 24 位有效）在播放期间没有可辨认的 1 kHz 输出。干净近距离录音（`/tmp/opencode/close_ab.py`，硬件 `580/17`，录音 raw 单声道 48 kHz S16LE）：
  - S16_LE：`median_rms=0.01093104`、`max_rms=0.01163426`、`floor_rms=0.00039916`、`clip_samples=0`；FFT 在播放段有干净 1 kHz 峰。
  - S24_LE low-24：`median_rms=0.00278421`、`max_rms=0.00403061`、`floor_rms=0.00053262`、`clip_samples=0`；FFT 在播放段无 1 kHz 峰，主要是环境/语音噪声。
- 根因进一步定位为 **QDSP ASM 24-bit 对齐方式**：ASM v2 `bits_per_sample=24` 从每个 4 字节 word 的 **高 24 位（MSB 对齐）** 读取样本；而 ALSA `S24_LE` / PipeWire `s24-32le` 是低 24 位有效、高 8 位符号扩展。标准 S24_LE 数据直接送入 DSP 时会被错误解释。
- 验证实验：将 `/tmp/opencode/lin-tone-s24le.raw` 每个 4 字节 word 左移 8 位得到 MSB 对齐文件 `/tmp/opencode/lin-tone-s24le-msb.raw`（MD5 `b60884538abbe18dcc73423523ee7420`），以 `S24_LE`、硬件 `580/17` disarm 播放：
  - 录音 FFT 在播放段出现清晰 1 kHz 峰（约 994.6–1003.4 Hz，幅度约 0.0057–0.0083）。
  - `amp1k_at_max=0.00191611`、`median_rms=0.00581037`、`max_rms=0.00680875`、`clip_samples=0`。
  - 寄存器保持 S24 配置：`0x4808=0x20180000`、`0x4840=0x18`。证明 DSP/ADM/TDM/CS35L41 链路可用，问题在 host 缓冲区格式。
- MSB 对齐 S24 的 RMS 比同条件 S16 低约 5–6 dB，原因尚未最终解释；可能涉及 CS35L41 `ASP_WIDTH_RX=32`/`SP_RX_WL=24`、TDM 位宽或 ADM 路径差异。该残余差异不影响 1 kHz 输出确认，后续可单变量排查。

### 标准 ALSA/PipeWire 路径修复（`0019`，已实机验证）

- 新增 `0019-sm8250-q6asm-expose-s32le-for-msb24.patch`（`pkgrel=13`）：
  - FE 播放格式改为暴露 `S16_LE | S32_LE`（移除会静音的 `S24_LE`）；`q6asm_dai_hw_params()` 对 `S32_LE` 设置 `bits_per_sample=24`，使 QDSP ASM 读取每个 32-bit word 的高 24 位。
  - `sm8250_be_hw_params_fixup()` 在 `TERTIARY_TDM_RX_0` 上检测到 FE 为 `S32_LE` 时，将 BE 映射为 `S24_LE`；TDM/CS35L41 继续保持 Android 同款 24-bit 配置（TDM bit_width=24、CS `ASP_WIDTH=32`/`WL=24`）。S16_LE 路径保持 S16_LE BE。
  - 标准 ALSA `S32_LE` 数据为完整 32-bit 有符号样本，其高 24 位与 MSB 对齐 S24 等价；因此 PipeWire 协商 `S32_LE` 后无需内核逐样本转换，也无需禁用 mmap。
- 备选方案：ASM v4/v5 格式块（`sample_word_size=32`、`mode=Q23`）尝试让 DSP 接受右对齐低 24 位，但 `apr_audio-v2.h` 仍注明 24-bit 样本位于 32-bit word 的 MSB 24 位，风险较高；`.copy` 转换路径复杂度高且与 DSP 直接映射 DMA buffer 冲突。因此优先采用 S32_LE 方案。
- `0019` 已构建并部署为 `linux-sm8250 7.2.0-13`，设备仍运行 Linux `_b`（`Linux kupfer 7.2.0 #1 SMP PREEMPT Sat Dec 19 13:27:45 UTC 2026 aarch64`）。
- 直接 ALSA 低音量验证（`/tmp/opencode/postfix_direct_s32.py`，硬件 `580/17`，主机 USB 麦克风录音）：
  - `S32_LE`：BE 寄存器 `0x4808=0x20180000`、`0x4840=0x18`；录音 FFT 在播放段出现清晰 1 kHz 峰；`median_rms=0.0049754`、`max_rms=0.00506449`、`amp1k_at_max=0.00059022`、`clip_samples=0`。
  - `S16_LE` 基线：`0x4808=0x10180000`、`0x4840=0x10`；`median_rms=0.00744233`、`max_rms=0.00941773`、`amp1k_at_max=0.00128029`、`clip_samples=0`。
  - `S32_LE` 相比 S16 仍低约 3.5–5.4 dB，残余原因尚未最终解释；1 kHz 正常输出已确认。
- 真实 PipeWire 路径验证：sink 协商为 `s32le 2ch 48000Hz`；在同一 SSH 会话启动用户 PipeWire/WirePlumber 后播放 `/tmp/music-test.mp3`，并用主机 USB 麦克风监测。旧硬件 `865/20` 下：
  - `30%` 软件音量：最大 250ms RMS `0.0106`、峰值 `0.082`、无削波。
  - `40%`：最大 250ms RMS `0.0389`、峰值 `0.140`、无削波。
  - `50%`：最大 250ms RMS `0.0833`、峰值 `0.333`、无削波，用户确认“enough”。
  - `100%`：用户反馈直接破音、响到爆炸；因此旧 `865/20` 作为最大硬件增益已经过高。
- 新的默认安全上限：`PLAYBACK_DIGITAL_VOLUME = 605`（数字 `-26.5 dB` + 模拟 `20` 的 `+20.5 dB` = `-6.0 dB`），等价于旧 `865/20` 下约 29% 软件音量，为满幅峰值留出 6 dB 余量。调整过程：`721`（旧 50%，《Lemon》100% 时炸音）→ `673`（旧 40%，《My Blue Sky Home》安静开头正常但音乐变响后仍炸音）→ `605`。两首歌的对比：`music-test.mp3` 为 48 kHz/约 262 kbps 完整曲目（约 `-7.5 LUFS`，峰值 `+0.6 dBFS`，最大 250ms RMS `0.427`），`lemon2.mp3` 为 44.1 kHz/约 128 kbps、45 秒预览（约 `-10.5 LUFS`，峰值 `-0.1 dBFS`，最大 250ms RMS `0.378`，高频更少）；Lemon 并不更响，音调也不是问题，若低音量仍觉得“爆”，更可能是 128 kbps 预览文件本身的质量或 44.1 kHz 重采样听感。调大方法和风险提示见 [speaker-volume-control.md](speaker-volume-control.md)。

## Android HAL 压缩排查与 Linux 山寨版压缩器

修复 FE/BE 位宽后，Android HAL 播放仍表现出快速动态压缩/限幅特征（200 Hz 输入每 +6 dB，HAL 输出仅 +2.3–2.7 dB；`tinyplay` 接近线性），且已排除 AudioEffects、CS35L41 寄存器/ASPTX1、ACDB、播放器 App、输入位深与浏览器。详细数据、已排除项、未决问题及 Linux 手搓 LADSPA 压缩/限幅方案见 [speaker-compression-investigation.md](speaker-compression-investigation.md)。
