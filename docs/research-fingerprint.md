# 指纹双板适配 — Goodix 与 FPC 两条路线

> 调研日期: 2026-12-12。原始任务: "设备树无 fingerprint/goodix 节点…需从 MiCode Android DT 反查
> elish 指纹硬件定义（Goodix SPI + IRQ），评估主线 goodix 驱动适配；两个参考仓库均未做"。

## 一句话结论

**2026-12-13 A 槽 Android 实测：本台设备使用 FPC，模组厂 Truly（信利）。**
`persist.vendor.sys.fp.vendor=fpc`，`persist.vendor.sys.fp.module=Truly`；
`ro.hardware.fp.vendor=fpc,goodix` 仅表示支持列表。证据见
`fingerprint-debug-20261213/android-supplier.txt`。
此前从双供应商 DT 推断本机为 Goodix GF3626 是错误的；Goodix TA 的 1062
不能作为本机 FPC 的通信测试。

用户已明确要求双板/双硬件变体适配：**完整保留 Goodix，新增 FPC**。共用 QSEECOM TEE
基础设施，分别处理电源、TA 与命令集；通过板级配置互斥启用，避免争用 GPIO23/125。
最终同一 libfprint 构建保留两种驱动，分别在对应实机验收 fprintd/GDM。

FPC 已完成原厂只读查询：TA=`fpcenu`（ELF64），L4C/`ldoc4` 1.8V，
module 10/command 6 返回 status=0、HWID=`0x1811`。
结果见 `fingerprint-debug-20261213/android-fpc-hwid.json`；Arch 侧尚未完成。
以下继续保留 Goodix 适配方案，作为另一个硬件变体的正式支持目标。

**elish 板级定义包含电源键指纹硬件**（MiCode DT 同时列出 Goodix 与 FPC；不能单凭 DT 确定本台实机供应商），且上游已有一个**专门以
elish/enuma 为参考平台完成的端到端开源栈**（wrobelda/goodix-fp-spi-linux）：内核侧两个 out-of-tree
驱动 + QSEE supplicant + libfprint 驱动，已在同 SoC 机型（Pad 5 Pro 5G / enuma，pmOS）上实测
GDM 登录/解锁成功。若本机确认使用相同 Goodix 芯片与兼容 TA，可以复用两个内核分支补丁、
supplicant/libfprint 及固件加载方案；本机的芯片识别与 GDM 登录仍待验证。

## 1. Android 侧硬件定义（MiCode 反查结果）

> 2026-12-13 实测修正：A 槽 Android 已确认本机供应商 FPC。
> TA 加载成功、misc 节点注册和固件文件存在均不能证明传感器供应商。
> 详见 TODO.md 的最新进度。芯片型号不能直接用通用 DT 的 fpc1020 compatible 或
> vendor 中存在 fpc1540.ko 来确定；已取得 HWID=0x1811，具体型号映射仍需核对。

MiCode 分支: `elish-r-oss`（Xiaomi Pad 5 Pro / Pad 5 Pro 5G，Android R，kernel 4.19）。
- DT 仓库: `MiCode/kernel_devicetree`（分支 elish-r-oss）`qcom/elish-sm8250.dtsi`
  （`xiaomi/elish-sm8250.dtsi` 只是软链）
- 内核仓库: `MiCode/Xiaomi_Kernel_OpenSource` 分支 elish-r-oss

DT 节点（elish-sm8250.dtsi L417-438）：

```dts
fingerprint_goodix {
    compatible = "goodix,fingerprint";
    goodix,gpio-reset = <&tlmm 125 GPIO_ACTIVE_LOW>;   /* FP_RESET_N */
    goodix,gpio-irq   = <&tlmm 23  GPIO_ACTIVE_HIGH>;  /* FP_INT_N */
    fp_vdd_vreg-supply = <&L10A>;                      /* PM8150-A LDO10, 3.008V */
    status = "ok";
};
fingerprint_fpc {          /* 同板双源备选: FPC1020，同 reset/irq 引脚，供电 L4C(1.8V) */
    compatible = "fpc,fpc1020";
    interrupt-parent = <&tlmm>; interrupts = <23 0x0>;
    fpc,gpio_rst = <&tlmm 125 0x0>; fpc,gpio_irq = <&tlmm 23 0x0>;
    fp_vdd_vreg-supply = <&L4C>;
    status = "ok";
};
```

pinctrl: `gpio125`=FP_RESET_N（2mA, no-bias）、`gpio23`=FP_INT_N（pull-down）。同一组引脚两个
vendor 节点 = Xiaomi 多源板级模板（umi 也一样），probe 到谁是谁。

**任务原假设 "Goodix SPI + IRQ" 只对了一半**——SPI 确实存在，但**总线归 TrustZone（QSEE）所有，
主线内核拿不到**。驱动确认（`drivers/input/fingerprint/goodix/gf_spi.c`，elish-r-oss）：
- `USE_PLATFORM_BUS=1`（gf_spi.h 硬编码），平台驱动匹配 `goodix,fingerprint`；
- 全文 **0 个 spi_transfer**，fops 只有 ioctl（15 个 GF_IOC_*）+ open/release；
- 内核侧只管 vreg(L10A)/reset/irq + netlink(proto 25) 中继中断 + DRM blank notifier（解锁提速）；
- 采集/模板/匹配全在 QSEE TA 内（CONFIG_FINGERPRINT_GOODIX_TA 的 TA 即 Trusted Application），
  走 `CONFIG_QSEECOM=y`/`CONFIG_QCOM_SMCINVOKE=y`。数据面不在 Linux，用户态无法直读图像。
- `elish_user_defconfig`: `CONFIG_INPUT_FINGERPRINT=y` + `CONFIG_FINGERPRINT_GOODIX_TA=y`。

**主线 DT 对照**：torvalds `sm8250-xiaomi-elish-{csot,boe}.dts` 无任何 fingerprint 节点（任务描述
属实），spi4.0 为触摸屏（goodix touch，与指纹无关）。主线 pmOS config 连 `CONFIG_QCOM_QSEECOM`
都未开——指纹链路在现有内核里是 0 起步，但上游现成代码可直接搬。

## 2. 现成上游栈（wrobelda/goodix-fp-spi-linux，参考平台 = 本机型家族）

四仓库已克隆到 `~/elish-fp-work/`：

| 仓库 | 内容 | 基于 |
|---|---|---|
| `goodix-fp-spi-linux` | 协议文档 docs/00-08（TA 协议/listener/安全存储/Gatekeeper）+ Frida 追踪脚本 + gfharness CLI | — |
| `linux` 分支 `goodix-fp-spi` | `drivers/input/misc/goodix_fp_spi.c`（687 行）+ binding `goodix-fingerprint.yaml` + **elish-common.dtsi 已带指纹节点** | mainline v7.1 |
| `linux` 分支 `qcom-qseecom-tee` | `drivers/tee/qseecom/`（1934 行）+ `qcom_mdt_get_image_size/read_image()` 新接口 + `TEE_IMPL_ID_QSEECOM=5` | mainline v7.1 |
| `qsee-supplicant` | QSEE TA 加载器 + listener 10(FS)/28672(GPFS) supplicant，systemd/openrc 单元 | — |
| `libfprint` 分支 `goodix-qsee` | `goodixqsee` 驱动（match-on-chip，读 sysfs firmware_name 定位 TA） | libfprint |

关键事实：
- **参考平台就是 Xiaomi Pad 5 Pro 5G（enuma, pmOS）**，传感器 Goodix GF3626（GF_CHIP_3626ZS1,
  part A005203），电源键内；TA 名 `gfenu`（`gfenu.mdt`+`b00-b07`，4993345B，取自
  `/vendor/firmware_mnt/image/`）。enuma/elish 同为 sm8250-AC 家族、同引脚(GPIO23/125)、
  同供电(L10A 3p0)、同 TA 名——其 DT 直接把节点写进了 `sm8250-xiaomi-elish-common.dtsi`
  （csot/boe 共用），说明作者判定两板硬件相同。
- 已验证全流程：enroll/verify/delete/enumerate/IRQ 质量/去重拒绝/fprintd/**GDM 登录+GNOME 解锁**
  （pam_fprintd，pmOS 上需另配 /etc/pam.d/gdm-fingerprint——我们同样是 GDM，正好照抄）。
- 上游化状态：**两个内核分支均未投递**（netlink 25 号被占用、按名开会话等 6 个设计点需先与
  maintainer 商定），但"能用"与"可上游"是两回事，直接用分支即可，无等待。

### 内核侧接入（对 pkgbuilds/linux/sm8250）

1. 把两个分支的增量提交抓出来当补丁（分支各只含相对 v7.1 的一批提交，`git format-patch` 即可；
   涉及文件：`drivers/input/misc/goodix_fp_spi.c`+Kconfig/Makefile+binding；
   `drivers/tee/qseecom/*`+`drivers/soc/qcom/mdt_loader.c` 扩展+`include/uapi/linux/tee.h`）。
2. CONFIG（对照参考 config 现状）：
   - `CONFIG_QCOM_TZMEM_MODE_SHMBRIDGE=y`（当前 =GENERIC，须改，pm8250 fork config 第 2083-2086 行）
   - `CONFIG_QCOM_QSEECOM=y`（当前未开，第 2086 行）
   - `CONFIG_QCOM_MDT_LOADER=y`（已开，6945）✓
   - `CONFIG_TEE=y`（已开，7888）✓
   - `CONFIG_TEE_QSEECOM=y`（新）
   - `CONFIG_INPUT_GOODIX_FP_SPI=y`（新；模块化选 m 亦可）
3. DT：直接采用其 elish-common.dtsi 的 fingerprint 节点（或手动加同段——我们 DT 来自 pmOS sm8250
   fork 7.2.0，文件结构与 v7.1 接近，需 diff 后摘节点+fp_int_default pinctrl）。
4. 固件：从设备 Android 分区（vendor/firmware_mnt/image/，即 /vendor 下）提取 `gfenu.mdt`+`b00-b07`
   放 `/lib/firmware/`。**双系统是天然优势：A 槽 Android 里就有。**

### 用户态接入

- `qsee-supplicant`（本机已编译通过 + make check 全绿）：装二进制 + 两个 unit
  （qsee-supplicant.service 先起，qsee-app-loader@gfenu.service 后起，udev 规则
  `60-goodix-qsee.rules` 自动按 DT firmware-name 拉起 loader）。
- libfprint `goodixqsee` 分支构建，fprintd DeviceAllow drop-in：
  `DeviceAllow=/dev/goodix_fp rw` + `DeviceAllow=char-tee rw`；
  PAM：`/etc/pam.d/gdm-fingerprint`（文档给了现成片段，且强调与 gdm-password 分离，不影响 ssh）。
- Denial 侧：GNOME 设置→用户→解锁即 fprintd，无需 Denial 改动。

### 风险与注意点

- **TA 兼容性是唯一真正未知数**：协议按"版本化兼容 profile"处理，elish 的 `gfenu` 与 enuma 的
  是否同版本未验证。payload 大小可能不同——README 明说换机型先核对 payload 尺寸。缓解：先跑
  `gfharness --enumerate`（无破坏性）验证命令号/184B 响应是否一致。
- HAT（enroll 授权 token）走 challenge-only 回退（TA 接受，已实测），无 Gatekeeper 依赖；
  安全边界弱于签名 HAT，文档建议后续做 provider，但不阻塞。
- 有锁屏凭据后 TA 不变严格（已验证），解锁安全性等同 Android 侧。
- TA 镜像再分发权未定（签名链未知），因此固件应从**本机 Android 槽**提取，不能打包进仓库。
- 依赖内核侧 suspend 恢复正常后 IRQ wake 才有意义（enable_irq_wake 已在驱动内）——dwc3 SMMU
  修复（TODO 另一条）是前置。

## 3. 建议任务拆解（供排期）

1. `git format-patch` 两分支 → pkgbuilds/linux/sm8250 补丁 0009/0010 + config 四项 + 干编译验证
   （qemu ~1-2h，与现有 8 补丁同轮编译）。
2. DT 节点移植（diff v7.1 elish-common 与 pmOS 7.2.0 elish，摘 fingerprint/fp_int_default 两段）。
3. 从 A 槽 Android 提取 gfenu（adb 或 recovery 挂 vendor），放 /lib/firmware。
4. PKGBUILD qsee-supplicant（本地 pkgbuilds，make check 可作为 check()）+ libfprint-goodix-qsee
   （覆盖系统 libfprint，需与 fprintd ABI 对齐——ALARM 的 fprintd 版本要核对）。
5. udev 规则 + systemd 单元 + gdm-fingerprint PAM → 设备实测
   `fprintd-enroll` → GDM 登录 → Denial 解锁。
