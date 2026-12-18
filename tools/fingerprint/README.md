# elish 双变体指纹工具

Goodix GF3626 与 FPC 分别保留。这里新增的 FPC 探针不替代
`goodixqsee` 驱动。内核通过新增 FPC 变体接入，保留原有 Goodix 配置。

## 2026-12-18 最新限制：数据库恢复仍未验收

OTP 已再次恢复，但 TA 重载后出现过 SCM `-22` / secure result `-19`
（SEND_CMD_NO_THREAD），不能宣称已根治。重复 bio init 也出现
`0xf17fc068`，不得将任意非零 TA 状态忽略为成功。

`fpc-db-export` 默认只读导出。输出文件以 0600/O_EXCL 创建并 fsync，
拒绝覆盖已有文件。先检查同一 TA 中连续只读导出的字节稳定性：

```sh
sudo ./fpc-db-export-aarch64 --check-export-stability \
  /dev/tee0 /absolute/new-backup.bin
```

它保留两份文件（指定路径与 `.preflight`），不发送 DB load/write。
本机实测两个 89B 封装内容不同，故返回失败；这并不等于数据库损坏，
也未证明随机 nonce 的具体布局。当前不能用密文 hash 相等验收恢复。

`--roundtrip /dev/teeN /absolute/new-backup.bin` 同样先执行该只读检查，
只有两个导出逐字节一致、备份成功落盘才允许原样导入；最后保存 `.after`
并逐字节比较。当前硬件会在只读预检停止，**不要绕过该门槛执行录入、删除、
空库加载或自定义模板写入**。6 个新增 mock 场景覆盖不稳定导出不导入、
备份冲突、初始化失败、只读模式、成功往返及导入后内容变化。

本轮早期（加入预检之前）做过一次原样回灌，TA 接受但密文比较失败；
备份保存在设备 `/tmp` 与主机私有目录
`/home/yishan/elish-fp-work/fpc-db-check-20261218/`，不进入 Git。
后续需以 DB ID/模板 ID 等语义、加密封装规则建立可靠验收方式。
libfprint 新 backend 当前仅完成静态构建，详见
`pkgbuilds/main/libfprint-goodixqsee/README.md`。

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
先发送 sensor init（module 10 / command 0，打开 TA 内部 sensor 上下文），
再发送一次 sensor OTP 查询（module 10 / command 6）。它不负责供电、
复位或加载 TA，不执行指纹录入、删除或模板读取。

```sh
make -C tools/fingerprint all check aarch64
```

输出默认在 `/tmp/elish-fingerprint-tools/`，完全不调用内核构建或 kupfer。
原生程序与 AArch64 静态程序分别为 `fpc-qsee-probe`、`fpc-qsee-probe-aarch64`。
`check` 使用模拟 ioctl，验证 init/查询阶段非零 TA 状态、TEE/系统调用失败
与无效 HWID 不会被当作成功；包括有效的 session ID 0 的关闭处理。

**当前状态（2026-12-18）：已在本机 Arch（linux-sm8250 7.2.0-7 + csot-fpc 0.1-3）实机验证。**
`61-fpc-qsee.rules` 改为 `add|bind` 后，开机 coldplug 也会启动
`qsee-app-loader@fpcenu`；`qsee-supplicant`/loader 均为 active，`fpcenu` 加载为
app 4/5。新探针在本机返回 `ta_status=0`、`hardware_id="0x1811"`，与 Android
基线一致；连续运行两次均成功。探针只初始化 TA sensor 上下文并读取 OTP/HWID，
未执行录入、删除或模板访问。

注意：只发 module 10/command 6 而不先发 command 0 时，全新加载的 TA 因内部
sensor 上下文未打开，会返回 `0xf4a00428`（TA 中 `fpc_otp_get_sensor_info` 的
空上下文默认错误），并不表示传感器损坏或 TA 加载失败。Android 查询前 HAL
已经执行过 init，所以只调用 command 6 的基线也能成功。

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

本机 FPC/Truly 板已实测返回 `ta_status=0`、`hardware_id="0x1811"`。
其他真实 FPC 变体可以返回不同的有效 HWID，不硬编码成失败。
探针遇到任何失败只退出，不重试、不继续初始化、不触发重启。

外层 request/reply 各 64B，bulk 4096B（与 Android 已验证分配大小一致）。
request 位于共享内存 offset 0，`request[0]` 为 bulk 长度，`request[1]` 由内核使用
offset=4、width=4 修补物理地址；response 位于同一共享内存 offset 64
（`param[1].a=MSG_SIZE`），因此 TA 状态从 `message+64` 读取。0011 的 invoke
staging 路径已有 `upper_32_bits(pp)` 检查，超出 32 位返回 `EOVERFLOW`；
这不等于 listener 注册路径也已解决地址范围问题。bulk 内 `bulk[0]` 为 module、
`bulk[4]` 为 command，响应数据从 `bulk+8` 开始；TA 状态非零立即退出，只有零才
解析 `bulk+8` 的 little-endian u16 HWID。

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
