# 调研：震动马达移植可行性（2026-12-13）

> 结论先行：**可以移植，而且是小活**。马达是 Awinic **AW8697**（挂 I2C11 @ 0x5A），
> 不是 TODO 里写的 AW8695。我们的 pmOS sm8250 7.2 内核已带两条现成驱动：
> `CONFIG_INPUT_AW8695_HAPTICS=y`（drivers/input/misc/aw8695-haptics.c，Fairphone 作者
> Luca Weiss，compatible 含 `awinic,aw8697`，**OnePlus sm8250 机型就是用它驱动 AW8697**）
> 和 `CONFIG_INPUT_AW86927`（N）。**只需加一个 DT 节点，无需改驱动、无需新增 config。**

## 硬件事实（来自小米/LineageOS Android DT）

| 项 | 值 | 来源 |
|---|---|---|
| 型号 | Awinic AW8697（LRA） | `awinic,aw8697_haptic` 节点 |
| 总线 | QUP SE11 = 主线 `i2c11`（0xa8c000） | SE11 ↔ 主线 i2c11 对应关系经 0xa8c000 基址核对；backlight ktz8866 同总线 |
| I2C 地址 | 0x5A | `aw8697_haptic@5A` |
| reset GPIO | tlmm 130 | `reset-gpio = <&tlmm 130 0>`（xiaomi-sm8250-common.dtsi） |
| IRQ GPIO | tlmm 129 | `irq-gpio = <&tlmm 129 0>` |
| f0 预设 | 1700（Hz×0.01，即 ~170Hz） | `vib_f0_pre = <1700>` |
| f0 系数 | 260 | `vib_f0_coeff = <260>` |
| 校准百分比 | 7 | `vib_f0_cali_percen = <7>` |
| CONT 驱动强度 | 38（过驱 50） | `vib_cont_drv_lev`（对应主线 `awinic,drive-level`） |
| boost-debug | 0x30 0xeb 0xd4 | `vib_bstdbg` 前 3 字节，与 OnePlus 节点一致 |
| tset | 0x12 | `vib_tset` |
| r_spare | 0x68 | `vib_r_spare` |
| BEMF 阈值 | `<0 0x08 0x03 0xf8>`（Android 布局） | 主线布局 = upper 0x1008=4104 / lower 0x03f8=1016（OnePlus 同值） |

注意坑：
- Android DT（xiaomi-sm8250-common.dtsi）里马达节点带全参数但 elish/enuma 的
  elish-sm8250.dtsi / enuma-sm8250.dtsi 都把 `status = "disabled"` **覆盖成关**
  （bst_vol 0x10→0x11 那段）。不能因此认为硬件不存在——base 节点在 common 里。
- GPIO130 在 elish-pinctrl.dtsi 里同时被标成 display_panel_enp（+5V 使能）。
  这与主线主线 DT 的 ktz8866 `enable-gpios = <&tlmm 139>` 不冲突（139 才是背光使能），
  但 130 的复用存疑。**上电顺序风险**：reset 130 若被显示 +5V 语义占用，探测可能抖一次；
  实测阶段注意 dmesg。IRQ 129 无 pinctrl 定义（Android DT 也只写了 gpio 引用），
  主线节点需补一个 `pinctrl` 或直接 `bias-pull-up` 建议项（可省，看 probe 结果）。

## 内核侧现状（pmOS sm8250 fork 7.2.0，本仓 kupfer 树 src 已核对）

- `CONFIG_INPUT_AW8695_HAPTICS=y`（pmos-sm8250-fork.config L3134）→ **已编入**，无需动。
- 驱动 `aw8695-haptics.c`：i2c + regmap，compatible = aw8624/aw8695/aw8697，
  probe 全部参数必读（`-EINVAL` 才失败），FF_MEMLESS + FF_RUMBLE，标准 input FF 设备。
  GPIO 名 = `reset-gpios`（主线约定带 s）。
- 参考 DT 模板：`sm8250-oneplus-common.dtsi` 里 `haptics@5a`（awinic,aw8697），
  参数一应俱全，直接照抄再换 elish 的 GPIO/中断号即可。

## 移植方案（一个 patch 就完事）

新建 `0013-sm8250-xiaomi-elish-haptics-aw8697.patch`，在
`sm8250-xiaomi-elish-common.dtsi` 的 `&i2c11` 里追加：

```dts
	haptics@5a {
		compatible = "awinic,aw8697";
		reg = <0x5a>;
		interrupts-extended = <&tlmm 129 IRQ_TYPE_EDGE_FALLING>;
		reset-gpios = <&tlmm 130 GPIO_ACTIVE_HIGH>;
		awinic,f0-preset = <1700>;
		awinic,f0-coefficient = <260>;
		awinic,f0-calibration-percent = <7>;
		awinic,drive-level = <38>;
		awinic,f0-detection-play-time = <5>;
		awinic,f0-detection-wait-time = <3>;
		awinic,f0-detection-repeat = <2>;
		awinic,f0-detection-trace = <15>;
		awinic,boost-debug = /bits/ 8 <0x30 0xeb 0xd4>;
		awinic,tset = /bits/ 8 <0x12>;
		awinic,r-spare = /bits/ 8 <0x68>;
		awinic,bemf-upper-threshold = <4104>;
		awinic,bemf-lower-threshold = <1016>;
	};
```

（drive-level 用 elish 自己的 38；bemf 阈值换算自 Android `vib_bemf_config`
0x1008/0x03f8，与 OnePlus 值相同，合理。）

操作步骤：
1. 写 patch 接入 `pkgbuilds/linux/sm8250/PKGBUILD`（source/prepare，pkgrel bump，模式同 0010）。
2. 手动同步到 kupfer 树 `~/.cache/kupfer/pkgbuilds/linux/sm8250/`（老坑：不 sync 不生效）。
3. 内核编译 → `pacman -U` 到设备（hook 自动 aboot.img + boot_b）→ 重启。
4. 验证：
   - `dmesg | grep -i aw8695`（driver name）或 `grep 869 /proc/bus/input/devices`
   - `fftest /dev/input/eventX`（装 linuxconsoletools）或 evtest 试 FF_RUMBLE
   - 若 probe 失败看 errno：0x5A NAK → 总线/上电问题；-EINVAL → 参数缺（不该发生，模板已全）

## 风险清单

- **GPIO130 冲突（中）**：Android pinctrl 把 130 当 display enp。若 probe 时背光异常或
  reset 无效，查 `tlmm` 现有节点占用；备选方案 = 用 Android 的 `vib reset-gpio` 原值不变先试。
- **IRQ 129（低）**：无 pinctrl，一般 gpio 走默认 input/pull 也能用；不行再补 pinctrl 段。
- **驱动是 AW8695 老版（低）**：AW8697 与 8695 寄存器兼容（8697 = 8695 的低配兄弟），
  Fairphone/OnePlus 实践都这么用；万一 f0 校准偏差大，马达只会振感偏弱/偏强，不损坏。
- **无 vib userspace 栈**：input FF 设备出现后，Denial/GNOME 是否自动消费待验证；
  `fftest` 手动触发已够做硬件验证。
