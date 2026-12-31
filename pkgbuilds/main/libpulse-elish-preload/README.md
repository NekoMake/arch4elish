# libpulse-elish-preload: elish 分段音量映射 LD_PRELOAD 插件

上游 `libpulse` 保持原包并随 ALARM 滚动更新；本包只提供
`/usr/lib/elish/libpulse-elish-preload.so`，通过
`/usr/lib/environment.d/50-elish-libpulse-preload.conf` 在用户会话中设置
`LD_PRELOAD`，拦截 libpulse 导出的版本化符号
`pa_sw_volume_from_linear@@PULSE_0` 与 `pa_sw_volume_to_linear@@PULSE_0`，
使 `pactl`、桌面音量控件等客户端与服务端使用同一分段映射。

`depends` 精确锁定上游 `libpulse` 版本，避免 `PULSE_0` 符号/ABI 变化时静默
失配。旧的同名覆盖包 `libpulse` 已退役；本包不改动上游包的文件列表与元数据。

该方案仅影响用户会话进程，不修改系统服务；如果实机上 `environment.d`
注入被某些启动路径绕过，回退方案是重新提供同名 shadow `libpulse` 包并带
`epoch=1`（见 `docs/speaker-volume-control.md`）。
