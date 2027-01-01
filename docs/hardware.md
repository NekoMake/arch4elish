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
  + Denial Panel 扩展 `org.elish.charge-control`（原 `elish-charge-control-app` GTK4/libadwaita
    图形界面与 `org.elish.ChargingControl.desktop` 已删除）
  + `elish-charge-control.service`、`org.elish.ChargeControl.conf`、`/etc/elish-charge-control.conf`。
  支持启用/暂停充电、50/80/90% 上限、中英界面，并读写内核 `sc8551_cp_manager` debugfs 的
  `charge_limit` / `charge_paused` / `charge_hold` / `charge_bypass` / `bypass_icl`；
  `ApplyTuning(a{sv})` / `ResetTuning` 接入 `0041`/`0043` 的常用旋钮（`charge_fcc`、
  `fv_uv`、`fv_ffc_uv`、`step_enable`、`thermal_auto`、`thermal_level`、`recharge_delta`），
  服务端按范围/步进校验并持久化到配置 `tune.*`，`GetStatus` 额外返回这些值、`state` 中的
  `eff_fcc`/`eff_fv`/`fcc_source` 与 `jeita_zone`。
  旧 `elish-fastcharge` 已按参考仓库移除（禁止用户态直写寄存器）。
- 原厂 k81 充电曲线移植（2026-12-31，`linux-sm8250 7.3.8-4` 补丁 `0039`/`0040`，
  主机编译通过；实机已验证 MiPPS 认证与高 SOC 尾段，低 SOC 67 W 待测）:
  - `0039-power-elish-smb5-fv-recharge-iterm.patch`: `qcom_smbx` 默认非 FFC 浮充
    4.45 V、4.40 V 复充（ADC `0x584e`）、180 mA 截止（ADC `0xfdb3`，低阈值 50 mA，
    sample-count 模式），SMB5 FCC 钳到 PM8150B 8 A，并暴露可写
    `CONSTANT_CHARGE_VOLTAGE` / `CONSTANT_CHARGE_CURRENT` 供泵管理器同步。
  - `0040-power-elish-k81-charge-profile.patch`: `sc8551_cp_manager` 采用原厂 k81 阶梯
    （gauge `VOLTAGE_NOW`：<3.35 V 1 A / <4.20 V 12.4 A / <4.45 V 10.8 A / ≥4.45 V 6.72 A）
    与 JEITA 温区（≤-10 °C 或 ≥58 °C 停充；-10..0 °C 810 mA、≥4.20 V 时 660 mA 并带
    100 mV 降温滞回；0..5 °C 1.68 A；5..10 °C 4.2 A；10..15 °C 6.72 A；15..48 °C 正常；
    48..58 °C 4.2 A + 4.10 V；冷/热区 FV 4.45 V，降温方向 0.5 °C/2 °C 滞回）；泵区 FFC
    目标 4.48 V，CV taper（FV-80 mV 且 IBAT<2.4 A 持续约 10 s）交回 SMB5，从泵阈值
    4.2 A、CV 450 mA 关闭；双电量计在任一电芯 ≤10 °C 时报告较冷电芯；debugfs `thermal`
    增加 `jeita_zone` / `stopped` / `limited` / `eff_fv` / `eff_fcc` 字段。
  - 修复（7.3.8-4）：`0040` 原先调用 `sc8551_cpm_limits_for_zone()` 时漏传
    `&eff_fcc_ua`，导致 `eff_fcc` 读到未初始化值 0、电荷泵空转、实机仅约 8 W；已改为
    传 `&eff_fcc_ua` 并同步 `smb5_fcc_ua`，`pkgrel=4`。
  - 实机验证（2026-12-31，CSOT+FPC，内核 `7.3.8-NekoMake-ysarch-20261231`）：原装
    67 W 充电器接入后 `dmesg` 输出 `qcom,pmic-typec ... MiPPS authentication passed`；
    `sc8551-master online=1`，TCPM 协商到 PPS 8.0–11.0 V/6.1 A；debugfs `thermal` 为
    `jeita_zone=5 eff_fv=4480000 eff_fcc=10800000`。电池 95% 时 `VBAT` 很快到 4.511 V
    触发 `>= FV+20 mV` 保护并交回 SMB5 做 CV/尾段，实测输入约 8.84 V/1.8 A（约 15.7 W）、
    电池约 4.429 V/2.4 A（约 10.6 W）并递减；低 SOC 的 67 W 峰值与阶梯切换尚未实测。
  - 原厂 16 档 PPS 热表与 `mi_thermald` `MONITOR-BAT` 阈值已在 7.3.8-5/7.3.8-6 移植（见下条）；Mi-PD UVDM 认证在 7.3.8 基线内核已有 `CONFIG_TYPEC_TCPM_XIAOMI_MIPPS=y` 内核态实现，2026-12-31 实机已确认原装 67 W 充电器通过；原厂 `batterysecret` 是 Android vendor 闭源用户态二进制，不在标准仓库，**默认不打包、不提交、不随镜像发布**，仅在确需其电量计 `authentic` 逻辑或内核认证回退且显式选择时才从 Android 槽临时提取。
- 充电曲线可调扩展（2026-12-31，`linux-sm8250 7.3.8-5/7.3.8-6` 补丁 `0041`–`0043`，主机编译与实机验证通过；7.3.8-6 已按原厂 `mi_thermald` `MONITOR-BAT` 回填阈值与传感器；内核只提供 debugfs 原语与示例，不内置 profile 预设；常用旋钮已由 `elish-charge-control` 的 `ApplyTuning`/`ResetTuning` 与面板扩展接入并持久化到 `/etc/elish-charge-control.conf`，其余阶梯细节/JEITA 表/热表仍为 debugfs 手动接口）:
  - `0041-power-elish-charge-curve-knobs.patch`: 把 k81 曲线阈值变成独立可写 debugfs 项
    并保留原默认值：`charge_fcc`（别名 `target_fcc`，uA，≤`max_fcc`）、`fv_uv`/`fv_ffc_uv`
    （3.60–4.79 V，10 mV 步进）、`step_enable`、`step_v0`/`step_v1`/`step_v2`（mV，写入时
    强制 `v0 < v1 < v2`）、`step_fcc0..3`（uA）、`taper_vol_hys`（mV）、`taper_done`（uA）、
    `taper_ticks`、`topoff_ovp`（mV）、`topoff_dwell`（ms）、`recharge_delta`（%）、
    `lowp_mw`/`lowp_soc`/`lowp_ms`；可选 DT 属性同名 seed（`step-*`、`taper-*`、`topoff-*`、
    `recharge-delta-percent`、`lowp-*`）；只读 `state` 汇总当前限制来源（`fcc_source`）。
  - `0042-arm64-dts-qcom-elish-board-thermistors.patch`: 补齐原厂板级 100 kΩ 热敏通道与
    ADC-TM5 thermal zone：PM8150 `xo_therm`/`skin_therm`/`pa_therm1`，PM8150B
    `wireless_therm`/`conn_therm`，PM8150L `camera_flash_therm`/`skin_msm_therm`/
    `pa_therm2`/`wifi_therm`（GPIO5 bias-high-impedance）；`cp-manager` 增加
    `io-channels = <&pm8150b_adc ADC5_CHG_TEMP>` / `io-channel-names = "chg_temp"`。
  - `0043-power-elish-jeita-thermal-table.patch`: JEITA 旋钮独立可写（`jeita_enable`、
    `jeita_cold_stop`/`cold_limit`/`zone2_max`/`zone3_max`/`zone4_max` deci-°C、
    `jeita_zone1_fcc`/`zone1_step`/`zone2_fcc`/`zone3_fcc`/`zone4_fcc`/`zone6_fcc`、
    `jeita_cool_fv`/`jeita_warm_fv`）；16 档热表 `thermal_fcc_pps` 默认
    `12400000 10000000 8800000 8000000 7000000 6000000 5600000 5000000 4000000 3000000 2500000 2000000 1400000 1000000 700000 300000`（uA，必须正好 16 个且
    ≤`max_fcc`）；自动档 `thermal_auto`（默认 0）、`thermal_level`（0–15）、
    `thermal_temp_table`（16 个非递减 deci-°C，默认 `0 390 390 390 400 400 410 410 420 420 430 430 450 490 490 550`，对应原厂 `mi_thermald` 正常配置 `MONITOR-BAT` 的亮屏档位：电池 39/40/41/42/43/45/49 °C → `system_temp_level` 3/5/7/9/11/12/14；熄屏档位更低，未采用）、
    `thermal_hyst`（默认 20）、`thermal_sensors`（默认 `battery`，即原厂 `MONITOR-BAT` 唯一温度源；最多 8 个 thermal zone 或 `chg_temp`
    IIO 名）；算法为取所选传感器最大值（缺失跳过，全缺失回退 `battery`），升温立即升档，
    降温需低于 `table[level] - hyst`；`eff_fcc = min(charge_fcc, 阶梯, JEITA,
    thermal_fcc_pps[thermal_level])`；`thermal` 只读节点扩展输出 `auto/level/raw_level/
    hyst/max_temp/fcc`、各传感器温度与缺失列表；可选 DT 属性 `thermal-fcc-pps-microamp`、
    `thermal-temp-table-decidegrees`、`thermal-hysteresis-decidegrees`、
    `thermal-sensor-names`、`thermal-auto-enable`（默认 false）。
  - debugfs 使用示例（设备上需 root；写入立即触发 `mod_delayed_work`，重启恢复默认）:

    ```sh
    # 设备上（需 root；写入立即触发调节，重启恢复默认）
    sudo cat /sys/kernel/debug/sc8551_cp_manager/state
    sudo cat /sys/kernel/debug/sc8551_cp_manager/thermal
    echo 1 | sudo tee /sys/kernel/debug/sc8551_cp_manager/thermal_auto
    echo 3 | sudo tee /sys/kernel/debug/sc8551_cp_manager/thermal_level  # auto=0 时手动档
    echo "5000000 5000000 5000000 5000000 5000000 5000000 5000000 5000000 4000000 3000000 2500000 2000000 1400000 1000000 700000 300000" \
        | sudo tee /sys/kernel/debug/sc8551_cp_manager/thermal_fcc_pps
    echo "battery" | sudo tee /sys/kernel/debug/sc8551_cp_manager/thermal_sensors
    echo 10000000 | sudo tee /sys/kernel/debug/sc8551_cp_manager/charge_fcc  # 手动限制 FCC 10 A
    ```

  - 主机验证（2026-12-31）：`0041`–`0043` 与 `0001`–`0040` 按序应用成功，
    `kupferbootstrap packages build --arch aarch64 --force linux/sm8250` 通过；产物
    `linux-sm8250-7.3.8-5-aarch64.pkg.tar.xz`（SHA256
    `987db75b700984c8536fdafa16d2cd874a6458a869a54215ead7bcbc9f0df8cc`）；4 个 elish DTB
    编译通过且 `strings sm8250-xiaomi-elish-csot-fpc.dtb` 含上述 9 个热敏 zone 名与
    `chg_temp`；`sc8551_cp_manager.o` 无告警。
  - 实机验证（2026-12-31，CSOT+FPC，`uname -r 7.3.8-NekoMake-ysarch-20261231`，
    `pacman -Q linux-sm8250 7.3.8-5`，重启后约 25 秒 SSH 恢复）：9 个新 thermal zone
    全部注册（总 40 个），读数 `skin_therm=30833`、`skin_msm_therm=25917`、
    `battery=25000`、`chg_temp=25873`（m°C，`iio:device1`）；`thermal` 输出
    `sensors: skin_therm=298 skin_msm_therm=258 battery=250 chg_temp=257 missing=none`；
    默认值全部符合设计（`thermal_auto=0`、`thermal_level=0`、`thermal_fcc=12400000`、
    `eff_fcc=10800000 fcc_source=step`）。实测写入：`thermal_level=5` → `eff_fcc=6000000
    fcc_source=thermal`；`thermal_auto=1` + 临时阈值表触发 `raw_level=7/level=7/fcc=5A`，
    阈值下调后滞回保持在 level 5（`raw_level=4`，T 未低于 `table[5]-hyst`），此前另一组
    阈值下已实测降档 7→6；15 个值的 `thermal_fcc_pps` 写入返回 `EINVAL` 并保留旧表；
    `jeita_zone4_max=300` → `jeita_zone=4 limited=1 eff_fv=4450000`；`jeita_zone2_max=200`
    违反递增约束返回 `EINVAL`；测试后已恢复全部默认值，`systemctl --failed` 为空。
    尚未实测：真实发热/充电场景下的自动档温升降档与 48 °C 温区、低 SOC 67 W 峰值与阶梯
    切换。
  - 原厂 vendor 热配置采集（2026-12-31，Android 13，内核 `4.19.157-perf-g0d29f5666bff`，
    CSOT+FPC，只读；未改动 Android 分区）：实际运行的是 `mi_thermald`（`thermal-engine`
    未运行）。正常启动使用 `/data/vendor/thermal/decrypt.txt`（加密
    `/vendor/etc/thermal-normal.conf` 的运行态解密结果），`thermal-chg-only.conf` 仅在
    `ro.bootmode=charger` 时加载。正常配置 `[MONITOR-BAT]`：sensor/device 均为 `battery`，
    `trig 39000 40000 41000 42000 43000 45000 47000 49000`，`clr 37000 39000 40000 41000
    42000 43000 45000 47000`，`target 301 502 703 904 1105 1208 1210 1414`。反汇编确认
    `generic_set_level` 按 `/sys/class/thermal/thermal_message/screen_state`（1=亮屏，
    0=熄屏）取 `target/100`（亮屏档位 3/5/7/9/11/12/12/14）或 `target%100`（熄屏档位
    1/2/3/4/5/8/10/14）写入 battery cooling device `cur_state` → `charge_control_limit`
    （`system_temp_level` 0..16）→ `smb5-lib` 的 `thermal_fcc_pps_cp` 16 档表（与
    `thermal_fcc_pps` 默认值一致）；`>= 15` 时原厂停充。Android 板级传感器与 Linux 映射：
    `battery` ↔ `battery`（bq27z561）、`charger_therm0` ↔ `wireless_therm`、`conn_therm` ↔
    `conn_therm`、`cpu_therm` ↔ `skin_therm`、`quiet_therm` ↔ `pa_therm1`、
    `backlight_therm` ↔ `pa_therm2`、`flash_therm` ↔ `wifi_therm`。`MONITOR-BAT` 只使用
    `battery`。回填 `0043`：默认 `thermal_temp_table = 0 390 390 390 400 400 410 410 420
    420 430 430 450 490 490 550`（采用保守的亮屏档位；47 °C 仍为 level 12，49 °C 跳至
    level 14，level 15 保留 55 °C / 0.3 A 兜底）、`thermal_sensors = battery`、
    `thermal_hyst = 20`，`thermal_fcc_pps` 保持原厂 16 档表；`pkgrel=6`。
  - 主机验证（7.3.8-6，2026-12-31）：`0001`–`0043` 在干净基线按序应用成功；
    `kupferbootstrap packages build --arch aarch64 --force linux/sm8250` 通过，产物
    `linux-sm8250-7.3.8-6-aarch64.pkg.tar.xz`（250,055,716 B，SHA256
    `cf71bdea9cd99627d94ec91338521ae6b1ae7942f255eee2ba37d7aede509249`）。
  - 实机验证（7.3.8-6，2026-12-31，CSOT+FPC，`uname -r 7.3.8-NekoMake-ysarch-20261231`，
    `pacman -Q linux-sm8250 7.3.8-6`）：`thermal_temp_table` 读出上述 16 值，
    `thermal_sensors = battery`，`thermal_hyst = 20`，`thermal_auto = 0`；
    `thermal` 输出 `sensors: battery=252 missing=none`，与 `battery` thermal zone
    `25200 m°C`、power_supply `temp=252` 一致；`thermal_fcc_pps` 为原厂 16 档表。实测
    `thermal_auto=1`（25.2 °C）为 `raw_level=0 level=0 fcc=12400000`；临时把前 3 档阈值
    改为 250 后触发 `raw_level=3 level=3 fcc=8000000 eff_fcc=8000000`，恢复默认表后回到
    `raw_level=0 level=0 eff_fcc=10800000`；测试后已恢复 `thermal_auto=0` 与默认表，
    `systemctl --failed` 为 0 units。真实电池升温 >39 °C 的自动降流与熄屏档位尚未实测。

## 时钟（无 RTC，2026-12-12 自动恢复方案）

- 三件套（源码 rootfs 固化 + 设备已部署）:
  `elish-clock-restore.service`（开机 `elish-clock-restore` 从 /var/lib/elish-clock/last 恢复；
  `RemainAfterExit` + `ExecStop=elish-clock-save` 在关机时回存当前时间）
  `elish-clock-save.timer`（每 10min 周期保存，防断电/死机丢基准）
  `timesyncd.conf.d/10-ntp.conf`（NTP=ntp.aliyun.com，网络通后精调）
- 恢复脚本防呆: 只向前跳（NTP 已校准的时钟不回拨）、拒绝 1972 基准、拒绝超前一天的未来值。
- 实测: 重启 1972 → 自动恢复 → NTP 精调，全链路 OK。手动校时 `date -s` 依然可用作兜底。

## 扬声器音量

Linux 侧通过 LADSPA 压缩/限幅插件（`elish-speaker-compressor`）和 10 段均衡插件
`elish-speaker-eq`（均经 WirePlumber 只挂在真实硬件 Speaker sink 上，作为两个独立
filter graph：EQ 先处理、压缩/限幅后处理）处理高音量响段与音色。均衡器范围为
`-12..+6 dB`，扩展按最大提升自动施加 `-6 dB - peak` 预衰减，避免峰值突破限幅。默认硬件数字音量由 `rootfs/usr/lib/elish-speaker` 的 `PLAYBACK_DIGITAL_VOLUME = 800` 决定（数字约 `-2.25 dB` + 模拟 `20` 的约 `+20.5 dB`；`815` 已属高风险）。
软件音量百分比已改为分段映射（0–25% 为 `0.5*p^1.5`、25–100% 为 `p²`：10% ≈ `-36 dB`、25% ≈ `-24 dB`、50% ≈ `-12 dB`、100% = `0 dB`），覆盖 GNOME 滑块、`wpctl`、`pactl`。

详细参数、映射、插件包实现说明及风险提示：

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
