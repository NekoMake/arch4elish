# elish 扬声器音量控制、动态压缩与百分比映射

内核 `7.2.0-13` 的 `0018`/`0019` 补丁修复了 FE/BE 位宽与 `S32_LE` MSB-24 对齐后，Linux 扬声器路径已经是正常满输出。随后 Linux 侧加入了自写 LADSPA 立体声压缩/限幅插件，并在 WirePlumber 中只挂到真实硬件 sink 上；实机验证后，默认硬件数字音量从原先无压缩时的安全值 `605` 提高到 `800`。

同时，PipeWire/WirePlumber/libpulse 的音量百分比映射已从上游 cubic（三次方）改为分段曲线：`0–25%` 使用 `0.5 * p^1.5`，`25–100%` 使用 `p²`（25% / 50% / 100% 仍锚定在 `-24 dB` / `-12 dB` / `0 dB`）。这样桌面滑块、`wpctl`、`pactl` 的 `10%` 实际约为 `-36 dB`，比纯平方曲线的 `-40 dB` 略响，又保留 25% 及以上档位不变。

## 当前默认值与硬件增益

真相源：`rootfs/usr/lib/elish-speaker`：

```python
PLAYBACK_DIGITAL_VOLUME = 800
```

| 控件 | 值 | 增益 |
| --- | ---: | ---: |
| 八颗 `Digital PCM Volume` | `800` | 约 `-2.25 dB` |
| 八颗 `Analog PCM Volume`（UCM 固定） | `20` | 约 `+20.5 dB` |
| 硬件合计（压缩器之后到功放） | | 约 `+18.25 dB` |

说明：

- `800/20` 是在 LADSPA 压缩/限幅插件生效时，用《My Blue Sky Home》等较响音乐实测确认无破音的最高档位；实测阶梯为 `605 → 653 → 677 → 720 → 800`。
- `815`（约 `-0.25 dB`）风险较高，不建议作为默认值；`817` 为 `0 dB`，`913` 为 `+12 dB`。
- 无压缩器时的旧安全上限是 `605/20`（数字 `-26.5 dB` + 模拟 `+20.5 dB` = `-6.0 dB`）。现在压缩器在硬件之前工作，因此默认硬件增益可以更高；但这不代表可以无限制拉满硬件增益。
- `Analog PCM Volume` 已经是上限 `20`（`+20.5 dB`），没有继续上调空间。

## 软件音量百分比映射

本地包将百分比映射改为分段曲线：`0–25%` 为 `0.5 * p^1.5`，`25–100%` 为 `p²`（在 25% 处连续，值为 `0.0625`）：

| 百分比 `p` | 线性振幅 | 电平 |
| ---: | ---: | ---: |
| 10% | 约 0.0158 | 约 -36 dB |
| 25% | 0.0625 | -24 dB |
| 50% | 0.25 | -12 dB |
| 100% | 1.0 | 0 dB |

覆盖范围：

- **GNOME 音量滑块 / `pactl` / 其他 libpulse 客户端**：`pipewire-pulse` 服务端 `volume_from_linear()`/`volume_to_linear()` 与 `libpulse` 客户端 `pa_sw_volume_from_linear()`/`pa_sw_volume_to_linear()`（及派生 dB 转换）均使用同一分段映射。
- **`wpctl`**：WirePlumber `module-mixer-api` 的 `SCALE_CUBIC` 分支使用同一分段映射；枚举名保持 `SCALE_CUBIC` 以兼容现有配置和 `wpctl` 的 `"scale" = 1`。
- **PipeWire 原生 API**（`pw-play`、`mpv` 等）直接操作线性 `channelVolumes`，不经过百分比映射，保持线性语义。
- **`module-pulse-tunnel` 连接标准远端 PulseAudio**：保持 cubic 协议转换，避免与远端标准 PulseAudio 不兼容；本机分段映射只作用于本机入口。

实机验证（设备 Linux 槽 `_b`，`libpulse` / `pipewire-pulse` / `wireplumber` 低段增强版均已安装）：

- `pactl set-sink-volume @DEFAULT_SINK@ 10%` → `10% / -36.02 dB`，`pw-dump` 中 `channelVolumes≈[0.015809, 0.015809]`，`wpctl get-volume` 为 `0.10`。
- `25%` → `-24.08 dB`；`50%` → `-12.04 dB`；`100%` → `0.00 dB`。
- `pactl set-sink-volume @DEFAULT_SINK@ 0.015811`（线性）→ `10% / -36.02 dB`；`wpctl set-volume @DEFAULT_AUDIO_SINK@ 0.10` 与 `pactl` 读数一致。
- `pactl` 前导负号是相对调节：例如从 `100%` 执行 `pactl set-sink-volume @DEFAULT_SINK@ -40dB` 会下降 40 dB 到 `10% / -40.00 dB`，不是绝对 `-40 dB` 设定。

### 10%–100% 实机录音对比（2026-12-20）

在同一 Linux 槽 `_b` 会话中，用主机 USB 麦克风（48 kHz 单声道 S16LE raw，`--latency-msec=100`）对 10%–100% 每档录音：

- 音乐对比：同一段 6 秒《My Blue Sky Home》每档约 8 秒，原始文件在主机 `/tmp/opencode/level-measure/`。10% 时音乐信号已接近环境底噪，且 90% 一次录音出现偶发拖长异常，因此音乐数据只作辅助参考。
- 稳态测试音对比：`200 Hz` 与 `1 kHz` 各 2.5 秒、峰值 `-20 dBFS`（低于压缩器 `-18 dBFS` 拐点），每档约 8 秒，原始文件在 `/tmp/opencode/tone-measure/`。分析使用窄带带通（Q=50）稳态 RMS，并已用 FFT/窄带峰值确认频率为 200 Hz / 1000 Hz。环境底噪为 `200 Hz -78.97 dBFS`、`1 kHz -78.52 dBFS`。

| 软件音量 | 设定 dB | 200 Hz 实测 | 1 kHz 实测 | 相对 100%（1 kHz） | 理论相对值 |
| ---: | ---: | ---: | ---: | ---: | ---: |
| 10% | -36.02 dB | -75.39 dBFS¹ | -60.90 dBFS | -35.72 dB | -36.02 dB |
| 20% | -26.99 dB | -67.63 dBFS | -50.56 dBFS | -25.38 dB | -26.99 dB |
| 30% | -20.92 dB | -62.08 dBFS | -46.28 dBFS | -21.10 dB | -20.92 dB |
| 40% | -15.92 dB | -57.37 dBFS | -41.22 dBFS | -16.04 dB | -15.92 dB |
| 50% | -12.04 dB | -53.62 dBFS | -37.36 dBFS | -12.18 dB | -12.04 dB |
| 60% | -8.87 dB | -50.35 dBFS | -34.22 dBFS | -9.04 dB | -8.87 dB |
| 70% | -6.20 dB | -47.66 dBFS | -31.70 dBFS | -6.52 dB | -6.20 dB |
| 80% | -3.88 dB | -45.37 dBFS | -28.94 dBFS | -3.76 dB | -3.88 dB |
| 90% | -1.83 dB | -43.30 dBFS | -26.78 dBFS | -1.60 dB | -1.83 dB |
| 100% | 0.00 dB | -41.62 dBFS | -25.18 dBFS | 0.00 dB | 0.00 dB |

¹ 10% 的 200 Hz 读数接近环境底噪；扣除底噪后约 `-77.9 dBFS`，相对 100% 约 `-36.28 dB`，与理论值一致。

结论：10%–100% 输出单调递增，实测相对电平与分段映射吻合（多数档位偏差在 0.3 dB 内，20% 约 +1.6 dB 为测量波动）；90% 音乐异常未在稳态测试音中复现，判断为采集/时序偶发问题。测试结束后已 `disarm`，八颗 `Digital PCM Volume` 读回均为 `0`。

本地实现已改为三个独立插件包（均位于 `pkgbuilds/main/`，不再覆盖上游同名包；上游 `pipewire` / `pipewire-pulse` / `wireplumber` / `libpulse` 保持官方版本并继续滚动）：

| 插件包 | 固定上游版本 | 改动与加载方式 |
| --- | --- | --- |
| `pipewire-elish-pulse` | `pipewire` / `pipewire-pulse` `1:1.6.12-1` | 安装 `libpipewire-module-protocol-pulse.so`（分段映射）与 `libpipewire-module-pulse-tunnel.so`（保持远端 cubic）到 `/usr/lib/elish/pipewire-0.3/`，通过 `PIPEWIRE_MODULE_DIR` systemd user drop-in 优先加载 |
| `wireplumber-elish-mixer` | `wireplumber` `0.5.21-1` | 安装 `libwireplumber-module-mixer-api.so` 到 `/usr/lib/elish/wireplumber-0.5/`，通过 `WIREPLUMBER_MODULE_DIR` systemd user drop-in 优先加载 |
| `libpulse-elish-preload` | `libpulse` `17.0+r134+g77d25a1e6-2` | 版本化符号 `PULSE_0` 的 `LD_PRELOAD` shim，使 `pactl` 的百分比、dB、线性值一致；通过 `/usr/lib/environment.d/50-elish-libpulse-preload.conf` 注入用户会话 |

这些插件使用 `_mode=host` 在 aarch64 build chroot 中编译，精确依赖对应上游版本；上游升级后必须同步重建并发布插件，否则 `pacman -Su` 的依赖检查会阻止整次事务。旧的同名覆盖包 `pkgbuilds/main/{pipewire-pulse,wireplumber,libpulse}` 已退役删除，设备上的旧高 `pkgrel` 版本由 `elish-update` 在完整事务中降级回上游版本。

注意：上文的 2026-12-20 实机音量/录音验证是在**旧同名覆盖包**上完成的，证明分段映射本身；**新插件包组合尚未在 elish 实机验证**，主机侧沙箱测试见 `tools/audio/test-volume-mapping.sh`。

## 日常调音量

优先使用桌面音量滑块，或：

```sh
# 查看当前 sink 与软件音量
wpctl status
wpctl get-volume @DEFAULT_AUDIO_SINK@

# 设置为 10%（分段映射下约 -36 dB）
wpctl set-volume @DEFAULT_AUDIO_SINK@ 0.10

# 或使用 pactl
pactl set-sink-volume @DEFAULT_SINK@ 25%

# 查看百分比和 dB
pactl get-sink-volume @DEFAULT_SINK@
```

扬声器 sink 名为：

```text
alsa_output.platform-sound.HiFi__Speaker__sink
```

正常情况下它协商为 `s32le 2ch 48000Hz`。

## 动态压缩/限幅

插件源码：`pkgbuilds/device/device-sm8250-common/elish-speaker-compressor.c`

安装路径：`/usr/lib/ladspa/elish-speaker-compressor.so`

WirePlumber 配置：`/etc/wireplumber/wireplumber.conf.d/99-elish-speaker-compressor.conf`

当前参数（实机验证版本）：

| 参数 | 值 |
| --- | ---: |
| Threshold | `-15 dB` |
| Ratio | `4.0` |
| Attack | `5 ms` |
| Release | `150 ms` |
| Knee | `6 dB` |
| Makeup | `0 dB` |
| Ceiling | `-2 dB` |
| Limiter Release | `120 ms` |
| Sample Rate | `48000` |

限幅器带 **5 ms lookahead**，用于在峰值到来前平滑压住瞬态。压缩器通过 WirePlumber `node.filter-graph.rules` 只匹配真实硬件 sink `alsa_output.platform-sound.HiFi__Speaker__sink`，不创建虚拟 sink，也不改变应用的默认输出目标。完整排查数据与 Android 对照见 [speaker-compression-investigation.md](speaker-compression-investigation.md)。

## 临时调整硬件数字音量（不改配置）

硬件数字音量范围是 `0`（静音）到 `913`（`+12 dB`），约每格 `0.125 dB`。`elish-speaker` 只在播放启动并校验校准后写入 `PLAYBACK_DIGITAL_VOLUME`；服务已经 `ready=true` 时，临时用 `amixer` 改八颗数字音量会在本次播放中生效，直到下次 disarm/arm 或服务重启。

例如临时降到 `720`（约 `-12.25 dB`，比默认低约 10 dB）：

```sh
for a in TLH TLL TRH TRL BLH BLL BRH BRL; do
  amixer -q -c 0 cset name="$a Digital PCM Volume" 720
done
```

确认读回：

```sh
amixer -c 0 cget name='TLH Digital PCM Volume'
```

`800` 以上风险递增：`815`（约 `-0.25 dB`）已属高风险；`817` 为 `0 dB`，`865` 为 `+6 dB`，`913` 为 `+12 dB`。即使压缩器存在，也不要在默认值之上长期拉满，尤其是在软件音量也为 100% 时。

## 永久调整默认值

1. 编辑 `rootfs/usr/lib/elish-speaker` 中的 `PLAYBACK_DIGITAL_VOLUME`（当前 `800`）。
2. 同步包输入和校验和：

   ```sh
   python3 tools/audio/sync-package.py
   python3 tools/audio/sync-package.py --check
   ```

3. 同步到 kupfer 缓存并构建/安装 `device-sm8250-common`（当前包版本 `0.1-14`）。
4. 设备上重启 `elish-speaker` 并让用户音频重新加载：

   ```sh
   sudo systemctl restart elish-speaker.service
   systemctl --user restart pipewire pipewire-pulse wireplumber
   ```

   注意：如果 PipeWire 已经打开 ALSA 设备时只重启 `elish-speaker`，UCM 的 `EnableSequence` 可能不会重新执行，导致播放时数字音量仍为 `0`（无声）。此时检查：

   ```sh
   /usr/lib/elish-speaker status --card 0
   ```

   若 `armed` 为 `false`，执行：

   ```sh
   sudo /usr/lib/elish-speaker arm --card 0
   ```

   确认 `TLH Digital PCM Volume` 已解锁到目标值。测试结束或停止播放后，应确认处于 at-rest fail-closed 状态（`disarm` 后八颗数字音量为 `0`）。

## 风险提示（后果自负）

默认值 `800/20` 是在压缩器生效时验证过的安全上限。高于 `800`（尤其是 `817`、`865`、`913`）或软件音量超过 `100%`，都可能让扬声器、功放或听力承担额外风险。本文档只说明如何调整；继续调大后的音质、硬件和听力后果由操作者自行承担。
