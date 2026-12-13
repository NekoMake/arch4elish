# FPC 双变体内核接入验证（2026-12-13）

变更入口：`pkgbuilds/linux/sm8250/0014-elish-fpc-qsee-hw.patch`，
已加入 `linux-sm8250 7.2.0-6`；设备包 pkgrel=1 新增两种 FPC 选择。
仓库与 kupfer 缓存中的四个改动文件已逐字节同步核对；同步前旧文件备份在
`/tmp/elish-fpc-kernel-check/pre-sync/`。没有启动完整内核构建或刷写设备。

验证结果：

- 补丁在独立 7.2.0 源码片段上 `patch --dry-run -p1` 通过。
- `fpc_qsee_hw.ko` 在独立复制的 7.2.0 头文件上，以
  `ARCH=arm64 CROSS_COMPILE=aarch64-linux-gnu- W=1 modules` 编译/链接通过。
  原内核工具链 GCC 14.1，本次独立验证 GCC 16.2，完整包仍需正式工具链构建。
- 四个 BOE/CSOT × Goodix/FPC DTB 均经 cpp + dtc 编译通过；
  用 `tools/fingerprint/check-variant-dtbs.py` 核对 GPIO125 active-low、
  GPIO23 rising IRQ、供电 phandle、电压和节点选择全部通过。
- 两个原 DTB 保留 Goodix、gfenu、L10A 3.008V，未增加 FPC 节点；
  两个 `-fpc` DTB 禁用 Goodix、启用 FPC、fpcenu、L4C 1.8V。
- 四种设备包函数分别生成 deviceinfo，DTB 字段唯一且与变体匹配；
  每种设备包冲突列表均包含另三种变体。
- 内核 source/checksum 均为 21 项，新增补丁使用实际 SHA256；
  内核与设备 PKGBUILD 通过 `bash -n`。
- 新 FPC udev 规则通过 `udevadm verify`。

临时验证目录 `/tmp/elish-fpc-kernel-check/` 包含独立头文件、测试模块、
四个 DTB 和生成的设备包目录，不会作为正式内核包安装。
这些编译结果不能代替实机供电/IRQ、TA 查询与 fprintd/GDM 验证。

下一步：正式完整内核出包；为本台设备选择正确面板的 FPC 设备包，安装
`fpcenu` 固件，再安排一次切回 Arch 的测试。先检查电压/复位和 TA 加载，
运行只读探针；查询失败立即停止，不继续 INIT/录入。Goodix 仍需另板验收。
