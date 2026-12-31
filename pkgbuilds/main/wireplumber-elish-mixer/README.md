# wireplumber-elish-mixer: elish 分段音量映射插件

上游 `wireplumber` 保持原包并随 ALARM 滚动更新；本包只提供打过补丁的
`libwireplumber-module-mixer-api.so`，安装到私有模块目录
`/usr/lib/elish/wireplumber-0.5/`，通过 systemd 用户 drop-in 设置：

```text
WIREPLUMBER_MODULE_DIR=/usr/lib/elish/wireplumber-0.5:/usr/lib/wireplumber-0.5
```

`wireplumber.service` 加载该 drop-in。模块 ABI 与上游 WirePlumber 版本绑定，
因此 `depends` 精确锁定 `wireplumber` 与 `libwireplumber` 的版本；上游升级后
需要同步重建并发布本包。

`SCALE_CUBIC` 枚举名保持不变以兼容现有配置与 `wpctl`，实际实现改为与
`pipewire-elish-pulse` 相同的分段映射：`0–25%` 为 `0.5 * p^1.5`，
`25–100%` 为 `p^2`。旧的同名覆盖包 `wireplumber` 已退役；本包不改动上游包
的文件列表与元数据。
