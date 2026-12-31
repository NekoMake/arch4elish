# pipewire-elish-pulse: elish 分段音量映射插件

上游 `pipewire-pulse` 保持原包并随 ALARM 滚动更新；本包只提供打过补丁的
`libpipewire-module-protocol-pulse.so` 与 `libpipewire-module-pulse-tunnel.so`，
安装到私有模块目录 `/usr/lib/elish/pipewire-0.3/`，通过 systemd 用户 drop-in
设置：

```text
PIPEWIRE_MODULE_DIR=/usr/lib/elish/pipewire-0.3:/usr/lib/pipewire-0.3
```

`pipewire.service` 与 `pipewire-pulse.service` 都会加载该 drop-in。模块 ABI
与上游 PipeWire 版本绑定，因此 `depends` 精确锁定 `pipewire-pulse`、
`pipewire`、`libpipewire` 的版本；上游升级后需要同步重建并发布本包。

分段映射：`0–25%` 为 `0.5 * p^1.5`，`25–100%` 为 `p^2`（25% 处连续）：

| 百分比 | 线性振幅 | 电平 |
| ---: | ---: | ---: |
| 10% | ~0.0158 | ~-36 dB |
| 25% | 0.0625 | -24 dB |
| 50% | 0.25 | -12 dB |
| 100% | 1.0 | 0 dB |

`module-pulse-tunnel` 对标准远端 PulseAudio 仍保持 cubic 协议转换。旧的
同名覆盖包 `pipewire-pulse` 已退役；本包不改动上游包的文件列表与元数据。
