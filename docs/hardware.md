# 硬件适配笔记：充电、时钟、扬声器、指纹、震动

本文档承接原 README 中硬件相关的技术细节。日常使用请看 [README](../README.md)。

## 充电（内核 7.2 fork 后生效）

- elish 双电量计: `bq27z561_master` + `bq27z561_slave`，经 `xiaomi,dual-fuelgauge`
  聚合为单一 `battery`（`dual_fuel_gauge_class.c`，瞬时电流补丁 0024）。
- 主充电 IC: `pm8150b-charger`（SMB5，由合并后的 `qcom_smbx.c` 驱动，支持 SMB2/SMB5）。
- 电荷泵: `sc8551_master` / `sc8551_slave`（i2c 15-0065/0066，`sc8551.c`）+
  `xiaomi,sc8551-cp-manager`（`sc8551_cp_manager.c`），PPS/APDO 自动升降压与旁路控制。
- 内核 6.9 无 SMB5 驱动 → 无充电。换 postmarketOS soc/qualcomm-sm8250 fork
  `sm8250-7.2.0_git20261010`，并叠加本仓 0020–0024 补丁（从参考仓库 7.3.8 充电栈移植）:
  - `0020`: 充电驱动基座（`charger_class`、`sc8551`、`sc8551_cp_manager`、
    `dual_fuel_gauge_class`、合并版 `qcom_smbx`、elish/pm8150b DTS）
  - `0021`: 快充安全限制
  - `0022`: 充电控制 debugfs（`charge_limit` / `charge_paused` / `charge_hold`）
  - `0023`: 充电旁路（`charge_bypass` / `bypass_icl`）
  - `0024`: 电量计瞬时电流
  配置: `CONFIG_CHARGER_QCOM_SMB2=y`、`CONFIG_CHARGER_SC8551=y`、
  `CONFIG_CHARGER_SC8551_CP_MANAGER=y`、`CONFIG_DUAL_FUEL_GAUGE=y`、`CONFIG_BATTERY_BQ27XXX=y`。
- 充电控制（2026-12-20 抄参考仓库新脚本）:
  `rootfs/usr/local/bin/elish-charge-control`（后端 + 系统 D-Bus `org.elish.ChargeControl`）
  + `elish-charge-control-app`（GTK4/libadwaita 图形界面，桌面项 `org.elish.ChargingControl.desktop`）
  + `elish-charge-control.service`、`org.elish.ChargeControl.conf`、`/etc/elish-charge-control.conf`。
  支持启用/暂停充电、50/80/90% 上限、中英界面，并读写内核 `sc8551_cp_manager` debugfs 的
  `charge_limit` / `charge_paused` / `charge_hold` / `charge_bypass` / `bypass_icl`。
  旧 `elish-fastcharge` 已按参考仓库移除（禁止用户态直写寄存器）。

## 时钟（无 RTC，2026-12-12 自动恢复方案）

- 三件套（源码 rootfs 固化 + 设备已部署）:
  `elish-clock-restore.service`（开机 `elish-clock-restore` 从 /var/lib/elish-clock/last 恢复；
  `RemainAfterExit` + `ExecStop=elish-clock-save` 在关机时回存当前时间）
  `elish-clock-save.timer`（每 10min 周期保存，防断电/死机丢基准）
  `timesyncd.conf.d/10-ntp.conf`（NTP=ntp.aliyun.com，网络通后精调）
- 恢复脚本防呆: 只向前跳（NTP 已校准的时钟不回拨）、拒绝 1972 基准、拒绝超前一天的未来值。
- 实测: 重启 1972 → 自动恢复 → NTP 精调，全链路 OK。手动校时 `date -s` 依然可用作兜底。

## 扬声器音量

Linux 侧通过 LADSPA 压缩/限幅插件（`elish-speaker-compressor`，经 WirePlumber 只挂在真实硬件 Speaker sink 上）处理高音量响段。默认硬件数字音量由 `rootfs/usr/lib/elish-speaker` 的 `PLAYBACK_DIGITAL_VOLUME = 800` 决定（数字约 `-2.25 dB` + 模拟 `20` 的约 `+20.5 dB`；`815` 已属高风险）。
软件音量百分比已改为分段映射（0–25% 为 `0.5*p^1.5`、25–100% 为 `p²`：10% ≈ `-36 dB`、25% ≈ `-24 dB`、50% ≈ `-12 dB`、100% = `0 dB`），覆盖 GNOME 滑块、`wpctl`、`pactl`。

详细参数、映射、本地重打包说明及风险提示：

- [speaker-volume-control.md](speaker-volume-control.md)
- [speaker-compression-investigation.md](speaker-compression-investigation.md)
- [speaker-low-volume-analysis.md](speaker-low-volume-analysis.md)
- [HANDOFF-SPEAKER.md](HANDOFF-SPEAKER.md)（排查历史交接）

后果自负。

## 指纹

已可用：FPC（Truly 模组）指纹在 Denial 桌面可正常录入与识别，使用 `libfprint-goodixqsee 1.94.100-7`。

- [fpc-qsee-status-20261218.md](fpc-qsee-status-20261218.md) — 当前状态
- [research-fingerprint.md](research-fingerprint.md) — Goodix / FPC 双板适配调研
- `fingerprint-debug-20261213/` — 调试记录

## 震动

本机型（elish CSOT/FPC 测试机）**没有贴装物理震动马达**，这是 2026-12-18 实测后的结论：PM8150B haptics 控制器（`qcom,haptics@c000`，0015 补丁驱动）的 FF 接口、寄存器、boost 使能均工作正常，但没有振感和马达负载。无振感是预期结果，不再继续适配。

- [research-haptics.md](research-haptics.md) — 早期 AW8697 可行性调研（结论已被上述实测取代）

## 开机画面

- [../BOOT-SPLASH.md](../BOOT-SPLASH.md) — Plymouth `elish-splash` 构建参数与实现
