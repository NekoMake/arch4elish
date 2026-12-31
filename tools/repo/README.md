# arch4elish 签名包仓库（`[elish]`）

本目录用于构建、签名并发布 arch4elish 自有包的 pacman 仓库。上游
Arch Linux ARM / denial / kupfer 仓库保持滚动，不做版本冻结或 `IgnorePkg`；
自有包通过不可变 GitHub Release（标签 `elish-repo-YYYY.MM.DD`）提供更新。

## 设计

- 仓库名 `[elish]`，只包含 `tools/repo/packages.txt` 显式列出的 pkgbase。
- 每个包生成 `.sig`，仓库数据库用 `repo-add --sign --include-sigs` 签名。
- 发布标签不可变；`build-repo.py publish` 发现同名 release 会直接拒绝。
- 设备端 `/etc/pacman.conf` 的 `[elish]` 使用
  `SigLevel = Required DatabaseRequired`，信任根是 `elish-keyring` 安装的
  `/usr/share/pacman/keyrings/elish.{gpg,trusted}`。
- `firmware/sm8250-xiaomi-elish` 故意不在发布清单内：它包含从设备提取的
  `fpcenu.*` TA 文件，只能本地构建，不能上传到 GitHub Releases。
- `rootfs/` 由 `tools/rootfs/sync-package.py` 同步到各组件包的 `files/`
  构建输入；`files/` 是未跟踪的生成目录，同步到 kupfer 缓存后才能构建。

## 签名密钥

当前发布密钥指纹见 `pkgbuilds/main/elish-keyring/elish-trusted`。私钥只保存在
构建主机 GPG keyring（默认 `~/.gnupg`），**绝不提交到仓库**；请自行做好离线备份
与吊销证书保管。`elish-keyring` 包内只放公钥 `elish.gpg` 与信任条目。

```sh
# 查看指纹与私钥是否存在（主机）
cat pkgbuilds/main/elish-keyring/elish-trusted
gpg --list-secret-keys "$(awk -F: 'NF{print $1;exit}' pkgbuilds/main/elish-keyring/elish-trusted)"
```

更换密钥时：重新导出公钥/信任文件、更新 `elish-keyring` 的 `pkgver` 与
`sha256sums`，并同时更新 `rootfs/` 与设备 keyring（`pacman-key --populate elish`）。

## 主机侧构建与签名

```sh
# 1) 根文件系统组件包输入同步与检查
python3 tools/audio/sync-package.py --check
python3 tools/rootfs/sync-package.py
python3 tools/rootfs/sync-package.py --check

# 2) 构建清单内的包（可只传需要的 pkgbase；默认构建全部，内核耗时较长）
tools/repo/build-packages.sh main/elish-keyring main/elish-meta \
    device/device-sm8250-common device/device-sm8250-xiaomi-elish \
    gnome_mobile/elish-oobe

# 3) 检查缓存中清单内所有包的版本是否与 PKGBUILD 一致
tools/repo/build-repo.py check

# 4) 生成签名仓库到 artifacts/elish-repo/
tools/repo/build-repo.py build --tag elish-repo-2026.12.31 --force

# 5) 本地验证校验和与签名
(cd artifacts/elish-repo/upload && sha256sum -c SHA256SUMS)
gpg --verify artifacts/elish-repo/repo/elish.db.tar.gz.sig \
    artifacts/elish-repo/repo/elish.db.tar.gz
```

`build-repo.py build` 只生成本地 `repo/` 与 `upload/`，不会访问 GitHub。
`upload/` 中 `elish.db`/`elish.files` 是普通文件副本（GitHub Releases 不支持
pacman 仓库目录里的符号链接），包文件与其 `.sig` 一并上传。

## 发布到 GitHub Releases

发布前确认工作树、包版本、签名与本地 `sha256sum -c` 均通过。发布是不可变操作：

```sh
# 先检查将要执行的 gh 命令
tools/repo/build-repo.py publish --tag elish-repo-2026.12.31 --dry-run

# 确认无误后发布（会创建 tag + release 并上传 upload/ 下全部资源）
tools/repo/build-repo.py publish --tag elish-repo-2026.12.31
```

## 一键发布（`release.sh`）

`tools/repo/release.sh` 串联“同步检查 → 编译指定/全部白名单包 → 检查缓存 →
签名建库 → `sha256sum -c` → 发布”。默认标签为当天日期
`elish-repo-YYYY.MM.DD`；若同名 Release 已存在会在编译前直接退出。

```sh
# 只做本地建库并打印发布命令，不编译、不上传
tools/repo/release.sh --dry-run --no-build

# 只重编译本次变更的包，然后建库并发布
tools/repo/release.sh main/elish-update device/device-sm8250-common

# 构建全部白名单包后发布（含内核，耗时较长）
tools/repo/release.sh

# 指定不可变标签
tools/repo/release.sh --tag elish-repo-2026.12.31
```

不传 `PKGBASE...` 时等价于构建 `tools/repo/packages.txt` 全部包；传路径时只构建
指定 pkgbase，随后仍会运行 `build-repo.py check` 确认缓存中 39 个白名单包版本齐全。
`--dry-run` 仍会在本地生成并校验 `artifacts/elish-repo/`，只是不执行
`gh release create`；真正发布前建议先跑一次 `--dry-run`。

## 设备端更新

设备镜像安装 `elish-keyring` 与 `elish-update`，`/etc/pacman.d/elish-mirrorlist`
首次启动前指向 `releases/latest/download` 作为兜底；执行一次 `elish-update` 后
会原子改写为具体不可变标签。

```sh
# 仅解析最新 release 标签（不修改系统）
elish-update --check

# 完整更新：解析最新标签 → 写 mirrorlist → 校验 keyring → 预检完整事务 → 升级
sudo elish-update

# 只更新 mirrorlist/keyring，不动软件包
sudo elish-update --no-upgrade

# 指定某个不可变标签（回滚或复现）
sudo elish-update --tag elish-repo-2026.12.31
```

`elish-update` 的行为：

1. 用 `curl -fsSIL -o /dev/null -w '%{url_effective}' .../releases/latest`
   解析最新标签，避免 GitHub API 限流；只接受 `elish-repo-*`。
2. 检查 `/usr/share/pacman/keyrings/elish.*`，必要时 `pacman-key --init` /
   `--populate elish`；若 `/etc/pacman.conf` 缺少上游预编译
   `[denial-apps-gpui]` 仓库块（旧设备），先备份为
   `/etc/pacman.conf.denial-apps-gpui-backup.<时间>`，再在 `[core]` 前插入该段。
3. 原子重写 `/etc/pacman.d/elish-mirrorlist`。
4. `pacman -Sy` 后，把已退役的同名音频覆盖包（`pipewire-pulse`、`wireplumber`、
   `libpulse` 的旧高 `pkgrel` 版本）作为显式目标并入同一次 `pacman -Su` 事务，
   降级回上游版本；随后 `pacman -Su --print` 预检，失败则不升级任何包。
5. 预检通过后执行 `pacman -Su`，日志写入 `/var/log/elish-update.log`，缓存保留用于回滚。

上游 ABI 升级导致插件精确版本依赖不满足时，`pacman -Su --print` 会阻止整次
事务；需先在主机重建并发布插件包，再重试 `elish-update`。

若设备仍运行旧版 `elish-update`（`1.0-1`），第一次执行只会把自身升级到 `1.0-2`，
不会补 `[denial-apps-gpui]`；再执行一次 `elish-update`（或 `--no-upgrade`）即可
备份并插入该仓库块。

### 旧设备迁移到签名仓库与组件包

旧镜像没有 `[elish]`、`elish-keyring`、`elish-update`，且 `rootfs/` 文件未由
pacman 跟踪，还可能装有旧的同名音频覆盖包（`pipewire-pulse` / `wireplumber` /
`libpulse`）。使用 `tools/repo/elish-migrate.sh` 一键迁移；该脚本也会随 Release
上传，可从最新 Release 获取：

```sh
# 设备端（Linux）；先 dry-run 查看计划，再实际迁移
curl -fsSLO https://github.com/NekoMake/arch4elish/releases/latest/download/elish-migrate.sh
bash elish-migrate.sh --dry-run
sudo bash elish-migrate.sh
```

也可以从主机复制脚本：

```sh
scp tools/repo/elish-migrate.sh yishan@<device-ip>:/tmp/
ssh yishan@<device-ip> 'sudo bash /tmp/elish-migrate.sh'
```

脚本执行步骤：

1. 确认 aarch64、root 权限，并检查仓库 `elish.db` 可达；将内嵌公钥/信任条目写到
   `/usr/share/pacman/keyrings/elish.{gpg,trusted}`，必要时 `pacman-key --init`
   和 `pacman-key --populate elish`。
2. 备份 `/etc/pacman.conf` 为 `/etc/pacman.conf.elish-backup.<时间>`，在 `[boot]`
   前插入 `[elish]` 段（已存在则跳过）；若缺少 `[denial-apps-gpui]`，同样备份后
   在 `[core]` 前插入上游预编译 OOBE 仓库块，并写 `/etc/pacman.d/elish-mirrorlist`。
3. `pacman -Sy` 后显式把旧同名音频覆盖包降级并入同一次 `pacman -Su --print`
   预检与 `pacman -Su` 事务，目标包含 `elish-meta`；首次迁移附加
   `--overwrite '/etc/*' --overwrite '/usr/*'` 让组件包接管未跟踪 rootfs 文件。
   事务完成后会重写 mirrorlist，保留 `--tag` / `--repo-url` 选择。
4. 核对 `elish-meta`、`elish-keyring`、`elish-update` 与三个音频插件均已安装；
   日志写入 `/var/log/elish-migrate.log`。迁移完成后使用 `sudo elish-update`。

选项：`--dry-run`（只打印计划，不修改系统）、`--no-upgrade`（只配置 keyring/
仓库，不运行 pacman）、`--tag elish-repo-YYYY.MM.DD`（固定到指定不可变
Release）、`--repo-url URL`（使用显式源，适合本地测试镜像）。

回滚仓库配置：恢复 `/etc/pacman.conf.elish-backup.*` 并还原
`/etc/pacman.d/elish-mirrorlist`。已安装的组件包不会自动卸载。

## 音频映射插件（替代旧同名覆盖包）

旧 `pkgbuilds/main/{pipewire-pulse,wireplumber,libpulse}` 已退役删除，改为：

| 新包 | 安装内容 | 模块目录机制 |
| --- | --- | --- |
| `pipewire-elish-pulse` | 打过补丁的 `protocol-pulse` 与 `pulse-tunnel` 模块 | `PIPEWIRE_MODULE_DIR=/usr/lib/elish/pipewire-0.3:/usr/lib/pipewire-0.3` |
| `wireplumber-elish-mixer` | 打过补丁的 `mixer-api` 模块 | `WIREPLUMBER_MODULE_DIR=/usr/lib/elish/wireplumber-0.5:/usr/lib/wireplumber-0.5` |
| `libpulse-elish-preload` | 版本化符号 `PULSE_0` 的 LD_PRELOAD shim | `environment.d/50-elish-libpulse-preload.conf` |

插件包精确锁定对应上游版本（`pipewire-pulse=1:1.6.12-1` 等）；上游升级后需要
同步重建并发布，旧包版本不会遮蔽上游包。

主机沙箱验证（不触碰正在运行的桌面 PipeWire/WirePlumber）：

```sh
PW_MODDIR=/path/to/patched/pipewire-modules \
WP_MODDIR=/path/to/patched/wireplumber-modules \
tools/audio/test-volume-mapping.sh
```

该脚本在独立 `XDG_RUNTIME_DIR` 中启动临时 PipeWire/WirePlumber/PipeWire-Pulse，
检查 `pactl`（preload）、`wpctl`（mixer）与节点 `channelVolumes` 在
10%/25%/50%/100% 是否一致。

## 验证状态

- 已在 elish 实机验证（2026-12-31，CSOT+FPC，Linux
  `7.3.8-NekoMake-ysarch-20261231`）：用本地 HTTP 测试源运行
  `sudo bash elish-migrate.sh --repo-url http://172.16.42.2:8000`，keyring
  初始化/信任、`[elish]` 插入与备份、旧同名覆盖包降级回上游版本、组件包接管
  rootfs 文件、`elish-meta`/`elish-keyring`/`elish-update`/三个音频插件安装、
  `elish-update --help` 与 `systemctl --failed` 为空均通过。
- **尚未在 elish 实机验证**：从真实 GitHub Release 下载后的 `elish-update`
  全流程（latest 重定向、签名数据库/包校验、`pacman -Su` 更新）；迁移脚本在
  事务后重写 mirrorlist 以保留 `--tag`/`--repo-url` 的修改仅通过静态检查；
  新镜像刷机后的首启、GDM/Denial、音频与指纹/传感器行为。实机验证后请把日期、
  内核版本、设备变体、命令与结果记录到 `TODO.md`。
