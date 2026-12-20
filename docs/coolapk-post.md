# 酷安发布稿：arch4elish

> 说明：下方「标题」「正文」「话题」可直接复制到酷安。Release 已发布，发布前可自行补 3–5 张实机截图。

## 标题

小米平板 5 Pro 12.4 双系统：Arch Linux ARM + Denial 桌面，硬件基本全通

## 正文

给小米平板 5 Pro 12.4（elish）做了一个 Android + Arch Linux ARM 双系统方案：**A 槽保留原厂 Android，B 槽运行 Arch Linux ARM + Denial 桌面**，不破坏 Android 分区。项目叫 **arch4elish**，基于 kupferbootstrap 构建，已经在本机实机跑通。

【设备与桌面】
- 机型：Xiaomi Pad 5 Pro 12.4（elish，骁龙 870 / sm8250）
- 屏幕：CSOT / BOE 两种面板都支持（CSOT 已实机验证）
- 内核：postmarketOS sm8250 fork，Linux 7.2
- 桌面：GDM 51.2 + Denial（Wayland / Flutter，Vulkan 由 freedreno 硬件渲染）
- 终端：kitty + fish，配好 starship / zoxide / eza / bat，默认中文字体与 emoji 字体齐全

【已经能用的硬件】
- 显示与触控：120Hz 屏幕、背光调节、触摸与手写笔
- 自动旋转：SLPI DSP → hexagonrpcd → libssc → iio-sensor-proxy → Denial 全链路打通，加速度计/光线/罗盘都有数据
- 音频：8 颗 CS35L41 功放出声正常，带动态压缩/限幅与 0–100% 分段音量曲线；内置麦克风采集仍有问题（见下）
- WiFi / 蓝牙：修复了 MAC 全零问题，开机自动恢复，可正常扫描和连接
- 指纹：FPC（Truly 模组）可在 Denial 桌面录入和识别；Goodix 变体保留支持，等待对应实机验收
- 充电：SMB5 主充 + SC8551 双电荷泵 + 双 BQ27Z561 电量计聚合；配套新的充电控制后端与 GTK 图形界面，支持暂停充电、50/80/90% 上限和旁路控制
- 相机：libcamera 可抓双摄 RAW（OV13B10 / OV8856），但还没有 3A，室内噪点较大
- 开机画面：Plymouth 小米 Logo 动画启动；这次修好了构建时 splash 配置不生效导致 Logo 丢失的问题
- 其他：无 RTC 自动恢复/保存时间、rmtfs / pd-mapper / qrtr / hexagonrpcd 全部正常

【目前还不完美的地方】
- 睡眠/挂起：插 USB 时 dwc3 会触发 SMMU fault 导致假醒黑屏，所以电源键目前设置为「只熄屏不挂起」；万一黑屏可 SSH 执行 `systemctl restart gdm` 拉回面板
- 内置麦克风：采集是满幅噪声，还在查 UCM 采集路由
- 相机：没有自动曝光/增益（3A），Snapshot 门户授权也不可用
- 震动：本机型没有贴装物理震动马达，软件链路验证过但无振感是正常现象
- Goodix 指纹版本和 GDM 指纹登录还没有在对应实机上验收

【这次更新的内容】
- 把上游 7.3.8 的充电栈移植到 7.2 内核：充电驱动基座、SC8551 双泵与 PPS/旁路、双 BQ27Z561 聚合、合并后的 SMB2/SMB5 驱动，以及充电安全/控制 debugfs 补丁
- 移除旧的 `elish-fastcharge`，换成 `elish-charge-control` 后端 + D-Bus 服务 + GTK 图形界面，保留桌面图标
- 首次开机自动写入 Denial 安全默认设置（电源键只熄屏、锁定旋转等），重刷系统不会丢
- 修复 Plymouth splash 配置在 pacstrap 早期写入失败的问题，小米 Logo 开机动画恢复正常
- `flavour-denial` 加入 `libcamera` / `libcamera-tools`，新镜像自带相机命令行工具

【怎么获取 / 安装】
项目地址：https://github.com/NekoMake/arch4elish
镜像发布（rootfs + 启动镜像）：https://github.com/NekoMake/arch4elish/releases/tag/v2026.12.20
刷入教程（直接跳到刷机章节，跳过构建）：https://github.com/NekoMake/arch4elish/blob/main/docs/build-and-flash.md#flash

本次 Release 是 **CSOT 屏幕 + FPC 指纹** 变体（`csot-fpc`），包含：
- rootfs 镜像（zstd 分卷）：`sm8250-xiaomi-elish-csot-fpc-denial-root.img.zst.part-00`、`.part-01`
- 启动镜像：`sm8250-xiaomi-elish-csot-fpc-denial-boot.img`
- `SHA256SUMS`

下载后合并解压并校验：
```sh
cat sm8250-xiaomi-elish-csot-fpc-denial-root.img.zst.part-* | zstd -d > sm8250-xiaomi-elish-csot-fpc-denial-root.img
sha256sum -c SHA256SUMS
```

刷机方式：解压出 `root.img`、取出 `boot.img` 里的 `aboot.img` 后直接 fastboot 刷入即可：
```sh
debugfs -R 'dump /aboot.img /tmp/aboot.img' sm8250-xiaomi-elish-csot-fpc-denial-boot.img
fastboot erase dtbo_b
fastboot flash boot_b /tmp/aboot.img
fastboot flash esp sm8250-xiaomi-elish-csot-fpc-denial-boot.img
fastboot flash linux sm8250-xiaomi-elish-csot-fpc-denial-root.img
fastboot set_active b
fastboot reboot
```
首次安装的分区教程（在 recovery 缩小 `userdata`、创建 `esp` 和 `linux`）也写在刷机章节里。注意：双系统请使用 rootfs + boot 镜像，不要刷整盘 `full.img`（单系统用途，会清空 Android）。

注意事项：
- 需要已解锁 Bootloader；未分区设备按刷机章节的 recovery 分区教程创建 `esp` / `linux`（会清空 Android 数据，先备份）；刷机只动 B 槽，不要动 Android 的 `userdata`、`super`、`modem`、`persist` 等分区
- 直接用现成镜像不需要自己构建；想自行构建（或需要 BOE / Goodix 变体）再准备 Linux 主机（Docker + kupferbootstrap），教程见仓库文档
- 指纹 TA、hexagonfs 固件、JetBrains Maple Mono 字体等设备私有文件不随仓库分发，需用 `tools/pull-android-files.sh` 从自己的 Android 槽提取
- 刷机有风险，请先备份；所有操作后果自负

【求测试】
目前最需要的是 **BOE 屏幕** 和 **Goodix 指纹** 版本的实机测试结果（这两个变体目前需要自行构建）；另外挂起、麦克风、相机 3A 也欢迎一起修。有问题或建议欢迎来 GitHub 提 Issue / PR，觉得有帮助点个 Star 就是最大的鼓励。

【致谢】
本项目由 Kimi K3、DeepSeek V4.1F、GLM 5.3 Flash / 5.4、GPT 6.1 Sol 和作者本人共同完成。
同时感谢 kupferbootstrap、postmarketOS sm8250 内核、Denial、Arch Linux ARM、qsee-supplicant、Magma-71453/xiaomi-mipad5pro-archlinuxarm（https://github.com/Magma-71453/xiaomi-mipad5pro-archlinuxarm）的设备经验，以及所有上游开源项目。

## 话题

#小米平板5Pro #小米平板5Pro12点4 #ArchLinux #Linux #刷机 #双系统 #Denial #开源

## 发布前检查

- [x] 补充镜像下载链接（GitHub Release）
- [x] 确认最新镜像已包含 `linux-sm8250 7.2.0-15`、`elish-boot-splash 1.0-12`、`flavour-denial 1.0-7`
- [x] Release 资源上传完成并确认链接可访问
- [ ] 上传 3–5 张实机截图：Denial 桌面、充电控制界面、开机 Logo、终端/系统信息、相机 RAW 样张
