# elish 扬声器动态压缩 / 高音量失真排查与 Linux 山寨版方案

> 日期：2026-12-19（2026-12-20 更新实机部署与验证）
> 范围：Android 槽 `_a` 的 HAL 播放压缩特征排查、已排除项、Linux 侧手搓 LADSPA 压缩/限幅方案与实机结果。
> 相关文档：[speaker-low-volume-analysis.md](speaker-low-volume-analysis.md)、[speaker-volume-control.md](speaker-volume-control.md)。

## 结论摘要

- Linux 扬声器低音量的根因已由内核 `0018` / `0019` 修复（FE/BE 位宽与 `S32_LE` MSB-24 对齐，当前内核 `7.2.0-13`）。
- 修复后满输出偏高；无压缩器时安全上限曾是 `Digital PCM Volume=605` + `Analog PCM Volume=20`（净增益约 `-6 dB`）。用户确认“只降上限”不是最终方案，响段需要动态压缩/限幅。
- Android HAL 路径实测存在**快速动态压缩/限幅**：同一 200 Hz 测试音输入每增加 6 dB，HAL 输出只增加约 2.3–2.7 dB，等效压缩比约 2.2–2.5:1；直接 `tinyplay` 绕过 HAL 时基本线性。
- 压缩发生在 **HAL 的 `Signal power history` 测量点之后、CS35L41 寄存器/硬件之前**。目前未能钉死具体实现模块：可能是闭源 HAL 软件处理，也可能是 ADSP/ACDB 隐藏配置；因此暂时无法直接“抄”Android 原实现，只能先做等效压缩/限幅。
- 已排除：Android AudioEffects（DAP/MiSound/Volume listener，含空效果链尝试）、CS35L41 寄存器/ASPTX1 反馈、ACDB ID 15 vs 10011、播放器 App、输入位深 S16/S24、浏览器 HTML audio。
- Linux 侧山寨版已部署并验证：自写轻量立体声 LADSPA 压缩/限幅插件 `elish-speaker-compressor`，通过 WirePlumber `node.filter-graph.rules` 只挂在真实硬件 sink `alsa_output.platform-sound.HiFi__Speaker__sink` 上，不引入虚拟 sink。插件和配置随 `device-sm8250-common` 安装，实机确认被 PipeWire 进程加载；默认硬件数字音量已提高到 `800`（约 `-2.25 dB`，配合 `Analog PCM Volume=20`），实测阶梯 `605 → 653 → 677 → 720 → 800` 在《My Blue Sky Home》等响段无破音，`815` 风险较高。
- 同时修复了音量百分比映射：`pipewire-pulse`、`wireplumber`、`libpulse` 从上游 cubic 改为分段曲线（0–25% 为 `0.5*p^1.5`、25–100% 为 `p²`，10%≈-36 dB、25%≈-24 dB、50%≈-12 dB、100%=0 dB），覆盖 GNOME 滑块、`pactl`、`wpctl`；详见 [speaker-volume-control.md](speaker-volume-control.md)。

## 一、Android HAL 压缩实测

### 1. 测试条件

- 设备：Android 槽 `_a`（`adb -s <device-serial>`，root）。
- 功放硬件统一为 `Digital PCM Volume=673`（`-18 dB`）、`AMP PCM Gain=18`（除特别说明外）。
- 测试音：200 Hz 正弦 WAV，源文件 RMS 实测分别为 `-23.01 / -16.99 / -10.97 dBFS`，峰值恰为 `0.1 / 0.2 / 0.4`；输入幅度每档 +6 dB。
- 主机 USB 麦克风当时 source `276`（source 编号随会话变化），录音 raw 单声道 48 kHz S16LE；`parecord` 必须带 `--latency-msec=100`，否则可能返回 0 字节。
- 分析：200 Hz 带通稳态 RMS（ffmpeg `bandpass=f=200:t=h:w=60`，播放 3 秒后 0.5 秒窗口、0.25 秒步进），并用 FFT/窄带峰值确认。

### 2. HAL vs 直接 `tinyplay`

200 Hz、硬件 `673/18`：

| 输入幅度 | HAL 稳态 RMS | `tinyplay` 稳态 RMS |
| ---: | ---: | ---: |
| 0.1 | 0.00179 | 0.00110 |
| 0.2 | 0.00246 | 0.00229 |
| 0.4 | 0.00321 | 0.00415 |

- HAL：输入 0.1→0.2（+6 dB）输出约 +2.8 dB，0.2→0.4 输出约 +2.3 dB，整体压缩比约 2.2–2.5:1。
- `tinyplay`：输出接近线性（0.1→0.2 约 +6.4 dB，0.2→0.4 约 +5.1 dB）。
- HAL 播放日志中 `Signal power history` 与输入线性一致（`-23 / -17 / -11 dBFS`），说明压缩不在该测量点之前。

### 3. 强限幅特征

1 kHz、硬件 `817/18`，输入 0.1 / 0.2 / 0.4：

| 输入幅度 | HAL 稳态 RMS |
| ---: | ---: |
| 0.1 | 0.04117 |
| 0.2 | 0.04362 |
| 0.4 | 0.04020 |

输入幅度翻两番，输出几乎不变，表现为明显限幅/电平器行为。

### 4. AudioEffects 效果链 A/B

将 `audio_effects.xml` 依次替换为 stock / 去 DAP / 去 Volume listener / 两者都去，四组均呈压缩：

| 配置 | 0.1 | 0.2 | 0.4 |
| --- | ---: | ---: | ---: |
| stock | 0.00185 | 0.00226 | 0.00320 |
| 去 DAP | 0.00170 | 0.00248 | 0.00333 |
| 去 Volume listener | 0.00172 | 0.00239 | 0.00312 |
| 两者都去 | 0.00178 | 0.00249 | 0.00329 |

另尝试空效果链（`audioserver` 未正常启动），仍不能消除压缩。结论：压缩不是 `audio_effects.xml` 中注册的 AudioEffects 提供的。

### 5. CS35L41 寄存器与 HAL/tinyplay 对照

- HAL 与 `tinyplay` 播放中 CS35L41 寄存器几乎一致；唯一差异是 HAL 4 颗 `0x4800=0x00030001` vs `tinyplay` `0x00030000`。
- 将八颗 `0x4800` bit0 全部清除后 HAL 仍压缩：

| 输入幅度 | 清 bit0 后 HAL RMS |
| ---: | ---: |
| 0.1 | 0.00186846 |
| 0.2 | 0.00260999 |
| 0.4 | 0.00336891 |

- HAL 与 `tinyplay` 的 `pcm0p` 格式均为 `S24_3LE 48 kHz 2ch`，仅 period/buffer 不同（HAL 1920/3840，`tinyplay` 1024/4096）。
- 结论：压缩不是 CS35L41 寄存器/ASPTX1 反馈或 PCM 格式差异导致。

### 6. AFLinger 证据

HAL 播放中 AFLinger dump 显示：

- 输出线程 `AudioOut_15`（MIXER），48 kHz，`AUDIO_FORMAT_PCM_24_BIT_PACKED`，HAL frame count 1920。
- 2 条 float track；效果链 `Volume listener for Music` / `DAP_offload` enabled，`MiSound` disabled。
- `Signal power history` 与输入线性一致。

### 7. 已排除项

| 候选来源 | 结论 |
| --- | --- |
| Android AudioEffects（DAP / MiSound / Volume listener） | 排除；去效果链/空效果链仍压缩 |
| CS35L41 寄存器、ASPTX1 反馈 | 排除；寄存器一致，清 `0x4800` bit0 仍压缩 |
| ACDB ID 15 vs 10011 | 排除；差异约 +6.6 dB，不解释压缩 |
| 播放器 App | 排除；`tinyplay` 与 HAL 差异不随 App 改变 |
| 输入位深 S16/S24 | 排除；同条件 HAL 仍压缩 |
| 浏览器 HTML audio | 排除；非播放器路径 |
| `vendor.audio.feature.spkr_prot.enable` / `persist.vendor.audio.misound.disable` | 已确认分别为 `false` / `true`，未解释压缩 |
| HAL 内符号 | 二进制含 `audio_extn_cirrus_playback_*`、`audio_extn_spkr_prot_*`、`Enable/Disable volume boost mode`、`Signal power history`，但不能直接证明启用 |

### 8. 未决问题

- 压缩具体实现尚未钉死：可能在闭源 HAL 软件处理（`audio.primary.kona.so` 相关路径）或 ADSP/ACDB 隐藏配置。
- 需要继续逆向/追踪 HAL 输出到 `pcm0p` 之间的数据流，或检查 ADSP 拓扑/ACDB 中隐藏的 compressor/limiter 模块，才能确定能否移植原实现。
- 主机麦克风跨会话绝对幅度存在约 5.6 dB 漂移，且偶发环境噪声尖峰；绝对数值对照需固定摆位/重新标定。
- Android `tinymix "BRH Digital PCM Volume"` 读回异常，硬件 `0x6000` 读回更可靠，判断以 `csreg` 为准。

## 二、Linux 山寨版压缩/限幅方案

### 1. 设计目标

- 在 Linux 音频链路中对扬声器播放做动态压缩 + 峰值限幅，避免响段削波/炸音。
- 不引入虚拟 sink，不影响应用默认目标；只作用于真实硬件 sink `alsa_output.platform-sound.HiFi__Speaker__sink`。
- 尽量自包含、不依赖额外 DSP 包，便于随 `device-sm8250-common` 打包。
- 作为临时方案，后续可被 Android 原生实现或更完善方案替换。

### 2. 实现组成

1. **LADSPA 插件** `pkgbuilds/device/device-sm8250-common/elish-speaker-compressor.c`
   - 立体声链接（stereo-linked）前馈压缩器 + 峰值限幅器，仅依赖 libc/libm。
   - 13 个端口：In L/R、Out L/R、Threshold (dB)、Ratio、Attack (ms)、Release (ms)、Knee (dB)、Makeup (dB)、Ceiling (dB)、Limiter Release (ms)、Sample Rate。
   - 最终参数（实机验证版本）：Threshold `-15 dB`、Ratio `4.0`、Attack `5 ms`、Release `150 ms`、Knee `6 dB`、Makeup `0 dB`、Ceiling `-2 dB`、Limiter Release `120 ms`、Sample Rate `48000`。
   - 内置软拐点、攻击/释放包络、5 ms lookahead 峰值限幅器、NaN/Inf 防护与硬 ceiling 保证。
2. **WirePlumber 规则** `rootfs/etc/wireplumber/wireplumber.conf.d/99-elish-speaker-compressor.conf`
   - 使用 `node.filter-graph.rules` 匹配 `media.class="Audio/Sink"` 且 `node.name="alsa_output.platform-sound.HiFi__Speaker__sink"`。
   - `actions.create-filter-graph` 加载 LADSPA 插件 `plugin = elish-speaker-compressor`、`label = elish_speaker_compressor`。
3. **插件安装路径（已打包）**
   - 安装到 `/usr/lib/ladspa/elish-speaker-compressor.so`，由 PipeWire 的 LADSPA 插件加载器自动发现。
   - `pkgbuilds/device/device-sm8250-common/PKGBUILD` 已包含交叉编译与安装步骤，`tools/audio/sync-package.py` 已同步新增文件/校验和。
4. **部署与验证（已完成）**
   - 本机 ctypes 直接加载 `.so` 验证插件逻辑：200 Hz 输入 0.1/0.2/0.4 时输出 RMS 分别约 `0.0707 / 0.1413 / 0.2171`，随输入增加明显压缩；`Makeup=+12 dB` 时峰值仍被 ceiling 限制在约 `0.8913`（`-1 dBFS`）；加入 5 ms lookahead 后确认峰值被限制在 `-2 dBFS`（约 `0.7943`）。
   - 实机 `device-sm8250-common 0.1-12`（lookahead 版插件与 `-15 dB/4:1/-2 dB` 参数）确认 `elish-speaker-compressor.so` 被 PipeWire 进程加载。
   - `node.filter-graph.rules` 把 filter graph 作为 `audioconvert.filter-graph.0` 参数挂在真实 sink 节点自身，不会创建独立的 Filter 节点，因此 `wpctl status` 的 `Filters:` 为空是正常现象；WirePlumber debug 日志可见 `applying filter-graphs from rule ... on node: alsa_output.platform-sound.HiFi__Speaker__sink`，播放时 PipeWire 进程 `/proc/<pid>/maps` 可见 `/usr/lib/ladspa/elish-speaker-compressor.so`。
   - 实机播放《My Blue Sky Home》90 秒片段，硬件数字音量阶梯 `605 → 653 → 677 → 720 → 800`（Analog `20`）均无破音；`800/20` 经用户确认无破音，`815`（约 `-0.25 dB`）风险较高。默认值已从 `653` 提高到 `800`（`device-sm8250-common 0.1-14`）。
   - **注意**：不要在未隔离 D-Bus / ALSA 设备探测的情况下启动第二个 PipeWire/WirePlumber 实例；它会与主机实例争抢 `org.freedesktop.ReserveDevice1.Audio*` 和 ALSA 设备，导致主机 WirePlumber 重建 sink/路由并扰动主机音量。后续隔离测试需使用独立 D-Bus（如 `dbus-run-session`）并禁用 ALSA monitor。

### 3. 当前状态与后续待办

- 插件源码、WirePlumber 配置、`device-sm8250-common` 打包与校验脚本均已完成，并已部署到设备 Linux `_b`。
- 当前默认硬件数字音量为 `800`（约 `-2.25 dB`），Analog `20`（约 `+20.5 dB`）；`815` 风险较高。
- 已完成 10%–100% 每档实机录音对比（同一段音乐 + 200 Hz/1 kHz 稳态测试音）：输出单调递增，与分段映射曲线吻合；详细表格见 [speaker-volume-control.md](speaker-volume-control.md)。
- 压缩/限幅插件与配置已随 `device-sm8250-common 0.1-14` 安装；低音量根因修复内核为 `linux-sm8250 7.2.0-13`；本地重打包音量映射包为 `pipewire-pulse 1:1.6.12-4`、`wireplumber 0.5.21-3`、`libpulse 17.0+r134+g77d25a1e6-5`（`-5` 修复重建库 RUNPATH，避免桌面 `deniald` dlopen 失败）。
- 压缩器重启/播放注意事项：在 PipeWire 已打开 ALSA 设备时只重启 `elish-speaker` 可能不会重新执行 UCM `EnableSequence`，导致播放时数字音量为 0（无声）；用 `/usr/lib/elish-speaker status --card 0` 检查，必要时手动 `/usr/lib/elish-speaker arm --card 0`。停止播放后应确认 `disarm` 使八颗数字音量归 `0`。

后续待办：

1. **定位/移植 Android HAL 原生压缩机制**：继续追踪 HAL 输出到 `pcm0p` 的处理链，或分析 ADSP/ACDB 隐藏压缩模块；评估能否在 Linux 复刻原厂动态特性。Linux 侧已用当前 LADSPA 压缩/限幅方案落地，不再阻塞日常使用；若可移植再评估替换山寨版。
2. **Android 测试基线恢复**：下次进入 Android 槽 `_a` 前，先恢复 8 颗 `Digital PCM Volume=817`、`AMP PCM Gain=18`、mixer/路由/`0x4800`、`STREAM_MUSIC=0` 并确认无播放进程。
3. **维护校验**：保持 `device-sm8250-common` 中的插件/配置与 `tools/audio/sync-package.py --check` 一致；调整默认硬件音量后同步更新本文档与 [speaker-volume-control.md](speaker-volume-control.md)。

## 四、复现资料与数据位置

- Android 测量脚本：`/tmp/opencode/android_effect_measure.py`、`/tmp/opencode/tiny_variant_measure.py`。
- Android 对照快照：`/tmp/opencode/afl-hal-dump.txt`、`/tmp/opencode/csreg-hal200.txt`、`/tmp/opencode/csreg-tinyplay-live.txt`、`/tmp/opencode/tinymix-hal200.txt`、`/tmp/opencode/tinymix-tinyplay-live.txt`。
- 录音与分析原始数据：`/tmp/opencode/meas-eff-*`、`/tmp/opencode/meas-tinyvar-*`、`/tmp/opencode/meas-asptx-*`。
- 插件源码：`pkgbuilds/device/device-sm8250-common/elish-speaker-compressor.c`。
- WirePlumber 配置：`rootfs/etc/wireplumber/wireplumber.conf.d/99-elish-speaker-compressor.conf`。
- 音量百分比映射与本地包说明：[speaker-volume-control.md](speaker-volume-control.md)。
- 本地包：`pkgbuilds/main/pipewire-pulse/`、`pkgbuilds/main/wireplumber/`、`pkgbuilds/main/libpulse/`。
