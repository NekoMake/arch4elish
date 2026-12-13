# elish 双变体指纹工具

Goodix GF3626 与 FPC 分别保留。这里新增的 FPC 探针不替代
`goodixqsee` 驱动。内核通过新增 FPC 变体接入，保留原有 Goodix 配置。

## 内核与板级接入（2026-12-13）

`pkgbuilds/linux/sm8250/0014-elish-fpc-qsee-hw.patch` 已接入内核
`7.2.0-6` 的 source，启用 `CONFIG_FPC_QSEE_HW=y`。完整内核尚未出包。
独立模块使用 7.2.0 头文件编译通过，四种 DTB 均编译并通过节点/电压检查；
未在实机加载驱动，不能据此宣称 FPC 指纹适配完成。

| 设备包后缀 | DTB 后缀 | 指纹供电/TA |
| --- | --- | --- |
| boe / csot | boe / csot | 原 Goodix，L10A 3.008V / gfenu |
| boe-fpc / csot-fpc | boe-fpc / csot-fpc | FPC，L4C 1.8V / fpcenu |

设备包完整前缀为 `device-sm8250-xiaomi-elish-`，DTB 前缀为
`qcom/sm8250-xiaomi-elish-`。硬件变体由设备包明确选择，不能仅由屏幕
供应商推断。FPC DTB 禁用 `/fingerprint`，启用 `/fingerprint-fpc`；
原 Goodix DTB 不增加 FPC 节点。四种设备包互相冲突，避免同时写 deviceinfo。
FPC 设备包依赖 `linux-sm8250>=7.2.0-6`。

驱动名 `fpc_qsee_hw`，本地 compatible 为 `xiaomi,elish-fpc-qsee`，
不据此断言具体芯片型号。绑定时启用电源、执行复位，卸载/错误清理时
先拉低 reset 再断电；当前保持供电，不包含运行时省电和灭屏唤醒。
sysfs 接口位于对应 platform 设备目录：

- `firmware_name`：只读 `fpcenu`。
- `irq_count`：只读累计 IRQ 数。先读一次，poll `POLLPRI`，触发后 seek 到
  offset 0 再读；它是事件通知，不代表匹配成功，不是每客户端消费队列。

rootfs 的 `61-fpc-qsee.rules` 在成功 bind 后请求
`qsee-app-loader@fpcenu.service`。Goodix 的规则与驱动均保留。
FPC TA 固件仍需单独安装，不随内核或设备包分发。

检查已构建的四个 DTB：

```sh
python tools/fingerprint/check-variant-dtbs.py /path/to/arch/arm64/boot/dts/qcom
```

## Arch 最小 FPC 探针

`fpc-qsee-probe.c` 使用本仓内核补丁 0011 的通用 QSEECOM TEE ABI，
只发送一次 sensor OTP 查询（module 10 / command 6）。它不负责供电、
复位或加载 TA，不执行指纹录入、删除或模板读取。

```sh
make -C tools/fingerprint all check aarch64
```

输出默认在 `/tmp/elish-fingerprint-tools/`，完全不调用内核构建或 kupfer。
原生程序与 AArch64 静态程序分别为 `fpc-qsee-probe`、`fpc-qsee-probe-aarch64`。
`check` 使用模拟 ioctl，验证非零 TA 状态、TEE/系统调用失败与无效 HWID
不会被当作成功；包括有效的 session ID 0 的关闭处理。

**当前状态：编译和模拟错误处理已验证，Arch 实机尚未验证。**
运行前必须完成以下条件：

1. 通过 FPC 专用板级配置启用 L4C/ldoc4 1.8V，reset GPIO125、IRQ GPIO23，
   并禁用占用同一 GPIO 的 Goodix 节点。Goodix 板继续使用自己的节点和 L10A。
2. FPC 电源/事件驱动已完成供电与复位，避免用 Goodix ioctl 代替 FPC 时序。
3. `fpcenu.mdt` 和 `.b00`–`.b07` 安装到设备固件目录，
   `qsee-supplicant` 与 `qsee-app-loader@fpcenu` 运行；`fpcenu` 已加载。
4. 找到 implementation ID 5 的 `/dev/teeN`，然后在设备运行：

```sh
sudo ./fpc-qsee-probe-aarch64 /dev/tee0
```

预期本台 FPC/Truly 板返回 `ta_status=0`、`hardware_id="0x1811"`。
其他真实 FPC 变体可以返回不同的有效 HWID，不硬编码成失败。
探针遇到任何失败只退出，不重试、不继续初始化、不触发重启。

外层 request/reply 各 64B，bulk 4096B（与 Android 已验证分配大小一致）。
request[0] 为 bulk 长度；request[1] 由内核使用 offset=4、width=4
修补物理地址。0011 的 invoke staging 路径已有 `upper_32_bits(pp)` 检查，
超出 32 位返回 `EOVERFLOW`；这不等于 listener 注册路径也已解决地址范围问题。
响应首个 s32 为 TA 状态，只有零才解析 bulk+8 的 little-endian u16 HWID。

协议依据：原厂 `fingerprint.fpc.so` 的 `fpc_tac_transfer`、
`fpc_tee_get_sensor_otp_info` 和已保存的 Android 成功查询，另与
[FPC1540 QSEE 驱动 RFC](https://lists.openwall.net/linux-kernel/2026/11/24/2621)
的外层传输格式核对。芯片具体型号仍需另行确认，不由模块名推断。

## Android 只读基线

`query-fpc-hwid.py` 通过 Frida 调用原厂 HAL 的独立 QSEE 通道，
已经在本台 Android A 槽返回 HWID 0x1811。
需要 root、Frida client/server 17.31.1、USB 调试及端口转发：

```sh
adb -s 570bfecd forward tcp:27043 tcp:27042
/tmp/elish-fpc-tools/bin/python tools/fingerprint/query-fpc-hwid.py
```

server 为设备 `/data/local/tmp/elish-frida-server`，仅监听
`127.0.0.1:27042`。结束取证时停止这个 server，并执行：

```sh
adb -s 570bfecd forward --remove tcp:27043
```

原始结果在 `docs/fingerprint-debug-20261213/android-fpc-hwid.json`；
固件备份在 `/home/yishan/elish-fp-work/ta-backup-fpc-elish/`，不纳入发布仓。
