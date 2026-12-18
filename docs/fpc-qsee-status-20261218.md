# FPC 指纹状态（2026-12-18）

指纹已可用。elish CSOT/FPC 测试机已安装正式 `libfprint-goodixqsee 1.94.100-7`，
Denial 桌面可正常识别；临时 `/run` 调试库及服务覆盖已清理。

已验证录入、识别、取消、持久化、直接 libfprint identify、删除和非空数据恢复。
同一库继续保留 Goodix GF3626 支持，Goodix 变体仍需对应硬件验收。

## 简版实验记录

- HWID 查询为 `0x1811`；修复了重复初始化、取消占用、无指等待重扫及 identify
  不匹配后的收尾问题。
- 数据库封装每次导出会产生不同密文，因此恢复检查不再比较密文哈希。
- 测试中仍会出现正常的重扫或不匹配；loader 偶发 NO_THREAD 的历史根因未进一步
  展开排查，但不影响本次桌面指纹识别验收。

最终补丁、PKGBUILD、源码及 `.SRCINFO` 已同步 kupfer cache，干净解包重放通过。
