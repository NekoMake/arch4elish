#!/usr/bin/env bash
# 从已连接且运行 Android 的设备（A 槽）通过 adb 拉取构建所需的私有文件。
#
# 覆盖内容：
#   1. FPC 指纹 TA: fpcenu.{mdt,b00..b07}
#      设备端: /vendor/firmware_mnt/image/（备用: /vendor/firmware/image/ 等）
#      仓库路径: pkgbuilds/firmware/sm8250-xiaomi-elish/
#      并同步到 ~/.cache/kupfer/pkgbuilds/firmware/sm8250-xiaomi-elish/（若存在）
#   2. hexagonfs 树（传感器 / DSP 共享库 / ACDB / socinfo）
#      设备端映射遵循 hexagonrpcd(1)：
#        /vendor/etc/acdbdata              -> acdb/
#        /vendor/dsp                       -> dsp/{adsp,cdsp,sdsp}
#        /vendor/etc/sensors/config        -> sensors/config/
#        /vendor/etc/sensors/sns_reg_config-> sensors/sns_reg.conf
#        /mnt/vendor/persist/sensors/...   -> sensors/{registry/,sensors_list.txt,
#                                             sensors_settings,sns_reg_version}
#        /sys/devices/soc0/*               -> socinfo/
#      仓库路径: rootfs/usr/share/qcom/sm8250/Xiaomi/elish/
#   3. 仅探测（不拉取）: gfenu.*、adsp.mbn/cdsp.mbn/slpi.mbn/venus.mbn/a650_zap.mbn、
#      cirrus/cs35l41*、novatek/nt36523*。这些由 firmware-sm8250-xiaomi-elish
#      PKGBUILD 从 GitHub tarball 提供；探测结果用于确认设备端是否存在。
#
# 不处理字体（JetBrains Maple Mono ~92MB，不来自 Android，请自行下载放到
# rootfs/usr/share/fonts/jetbrains-maple-mono/）。
#
# 用法:
#   tools/pull-android-files.sh [--only ta|qcom|extra|all] [-n|--dry-run]
#                               [-s|--serial SERIAL] [--dest DIR]
#                               [--cache-dir DIR] [--no-cache-sync]
#                               [--allow-ta-mismatch]
#
# 注意: 设备私有文件已被 .gitignore 排除，不要提交。脚本不执行 git 提交/推送。

set -euo pipefail

SCRIPT_DIR=$(cd -- "$(dirname -- "${BASH_SOURCE[0]}")" && pwd)
REPO_ROOT=$(cd -- "$SCRIPT_DIR/.." && pwd)

ONLY=all
DRY_RUN=0
SERIAL=${ANDROID_SERIAL:-}
DEST=$REPO_ROOT
CACHE_DIR=${HOME}/.cache/kupfer
CACHE_SYNC=1
ALLOW_TA_MISMATCH=0

FPC_FILES=(fpcenu.mdt fpcenu.b00 fpcenu.b01 fpcenu.b02 fpcenu.b03 fpcenu.b04 fpcenu.b05 fpcenu.b06 fpcenu.b07)
declare -A FPC_SHA256=(
    [fpcenu.mdt]=97da6a8405464128996889465c2fa8384202d490c13aac2c9640694f5e901bb0
    [fpcenu.b00]=3359efb092317977d61c75eed83e7b94692a20032e2a822597e77943c5371e35
    [fpcenu.b01]=8e3a144ec4b287b8cd06fcca887cacf7bc557b70db70de34c9e86e7ba3df8fc6
    [fpcenu.b02]=23544065b6db72d1d012857a686eb105940fd993345255a4dab32dff6665bd0e
    [fpcenu.b03]=a8589c015ef5b05086296fa208e98482592e1817de8aa4d3aadcd61db15d26a6
    [fpcenu.b04]=488a507bde0b5fb08b2822f52d3d2f60c5f8b90d6f579cd580c26c938db27b9c
    [fpcenu.b05]=0dab6fd08e2bee74e273ee4f799688d8cef5fd66c9e5cdd56e36717edd227770
    [fpcenu.b06]=1558e7edd2aa093f2dcbeb426cf0e676e226a9fa41ac63105a2f44f4790f9acf
    [fpcenu.b07]=b782b68e81bb5853ff5de4011867bb19f9e8a68632dd31cffc6a665272fac246
)

TA_DEST="$DEST/pkgbuilds/firmware/sm8250-xiaomi-elish"
QCOM_DEST="$DEST/rootfs/usr/share/qcom/sm8250/Xiaomi/elish"

TA_DIR_CANDIDATES=(
    /vendor/firmware_mnt/image
    /vendor/firmware/image
    /vendor/firmware
    /firmware/image
)
PERSIST_SENSOR_DIR_CANDIDATES=(
    /mnt/vendor/persist/sensors
    /persist/sensors
)
SNS_REG_CONF_CANDIDATES=(
    /vendor/etc/sensors/sns_reg_config
    /vendor/etc/sensors/sns_reg.conf
)
SOCINFO_KEYS=(hw_platform platform_subtype platform_subtype_id platform_version revision soc_id)

usage() {
    cat <<'EOF'
用法: tools/pull-android-files.sh [选项]

前提: 设备已连接且处于 Android 模式（A 槽），adb devices 能看到设备。
      需要读取 /vendor、/mnt/vendor/persist 与 /sys/devices/soc0。

选项:
  --only GROUP         只处理指定组: ta | qcom | extra | all（默认 all）
  -n, --dry-run        只检查设备并打印将执行的操作，不写入任何文件
  -s, --serial SERIAL  adb 设备序列号（默认取 ANDROID_SERIAL 或唯一在线设备）
  --dest DIR           仓库根目录（默认脚本所在仓库）
  --cache-dir DIR      kupfer 缓存目录（默认 ~/.cache/kupfer）
  --no-cache-sync      不同步 TA 到 ~/.cache/kupfer/pkgbuilds/...
  --allow-ta-mismatch  fpcenu.* SHA256 与 PKGBUILD 不一致时仍以 0 退出（仅警告）
  -h, --help           显示本帮助

示例:
  tools/pull-android-files.sh --dry-run
  tools/pull-android-files.sh --only ta
  tools/pull-android-files.sh --only qcom
  tools/pull-android-files.sh -s 570bfecd

注意: 不拉取字体（JetBrains Maple Mono 请自行下载到
      rootfs/usr/share/fonts/jetbrains-maple-mono/）。
EOF
}

log()  { printf '[pull-android-files] %s\n' "$*" >&2; }
warn() { printf '[pull-android-files] 警告: %s\n' "$*" >&2; }
die()  { printf '[pull-android-files] 错误: %s\n' "$*" >&2; exit 1; }

while [[ $# -gt 0 ]]; do
    case "$1" in
        --only)
            [[ $# -ge 2 ]] || die "--only 需要一个参数"
            ONLY=$2; shift 2 ;;
        -n|--dry-run)
            DRY_RUN=1; shift ;;
        -s|--serial)
            [[ $# -ge 2 ]] || die "--serial 需要一个参数"
            SERIAL=$2; shift 2 ;;
        --dest)
            [[ $# -ge 2 ]] || die "--dest 需要一个参数"
            DEST=$2; shift 2 ;;
        --cache-dir)
            [[ $# -ge 2 ]] || die "--cache-dir 需要一个参数"
            CACHE_DIR=$2; shift 2 ;;
        --no-cache-sync)
            CACHE_SYNC=0; shift ;;
        --allow-ta-mismatch)
            ALLOW_TA_MISMATCH=1; shift ;;
        -h|--help)
            usage; exit 0 ;;
        *)
            die "未知参数: $1（用 --help 查看用法）" ;;
    esac
done

case "$ONLY" in
    ta|qcom|extra|all) ;;
    *) die "--only 只支持 ta|qcom|extra|all，收到: $ONLY" ;;
esac

# 解析为绝对路径，避免之后 cd 出错
if [[ -d "$DEST" ]]; then
    DEST=$(cd -- "$DEST" && pwd)
elif [[ "$DRY_RUN" == 1 ]]; then
    DEST=$(realpath -m -- "$DEST")
else
    mkdir -p -- "$DEST"
    DEST=$(cd -- "$DEST" && pwd)
fi
TA_DEST="$DEST/pkgbuilds/firmware/sm8250-xiaomi-elish"
QCOM_DEST="$DEST/rootfs/usr/share/qcom/sm8250/Xiaomi/elish"

command -v adb >/dev/null 2>&1 || die "找不到 adb，请先安装 android-tools（Arch: pacman -S android-tools）"

# ---------- adb 设备检查 ----------

ADB=(adb)
if [[ -n "$SERIAL" ]]; then
    ADB+=(-s "$SERIAL")
fi

if [[ -z "$SERIAL" ]]; then
    mapfile -t _devices < <(adb devices | awk 'NR > 1 && NF >= 2 { print $1 }')
    if [[ ${#_devices[@]} -eq 0 ]]; then
        die "adb devices 没有列出任何设备。请确认 USB 线已连接、已开启 USB 调试并授权本机。"
    fi
    if [[ ${#_devices[@]} -gt 1 ]]; then
        printf '[pull-android-files] 错误: 发现多台 adb 设备:\n' >&2
        printf '  %s\n' "${_devices[@]}" >&2
        die "请用 --serial <序列号> 或 ANDROID_SERIAL 指定设备。"
    fi
fi

_state=$("${ADB[@]}" get-state 2>&1 | tr -d '\r' || true)
if [[ "$_state" != "device" ]]; then
    die "设备状态为 '${_state:-unknown}'（需要 'device'）。若为 unauthorized，请在平板上确认 USB 调试授权；若为 recovery/fastboot，请重启到 Android 系统。"
fi

getprop() {
    "${ADB[@]}" shell getprop "$1" 2>/dev/null | tr -d '\r\n'
}

_device_name=$(getprop ro.product.device)
if [[ "$_device_name" != "elish" ]]; then
    _vendor_name=$(getprop ro.product.vendor.device)
    _model=$(getprop ro.product.model)
    if [[ "$_vendor_name" != "elish" ]]; then
        die "当前设备不是 Xiaomi Pad 5 Pro (elish): ro.product.device='${_device_name:-?}' ro.product.vendor.device='${_vendor_name:-?}' model='${_model:-?}'"
    fi
fi

_boot_completed=$(getprop sys.boot_completed)
if [[ "$_boot_completed" != "1" ]]; then
    die "设备尚未启动完成（sys.boot_completed='${_boot_completed:-?}'）。请等 Android 完全开机后再运行。"
fi

_slot=$(getprop ro.boot.slot_suffix)
_release=$(getprop ro.build.version.release)
_android_abi=$(getprop ro.product.cpu.abi)
log "已连接 Android 设备: serial=${SERIAL:-$(adb devices | awk 'NR==2{print $1}')} device=${_device_name} slot=${_slot:-?} Android=${_release:-?} ${_android_abi:-?}"
if [[ "$_slot" == "_b" ]]; then
    warn "设备当前活动槽是 _b（本仓库约定 A 槽=Android、B 槽=Linux）。仍继续，但请确认现在确实在 Android 系统里。"
fi

# 探测工具：返回 0 表示存在。若 ls 明确 Permission denied，打印提示。
remote_exists() {
    "${ADB[@]}" shell test -e "$1" >/dev/null 2>&1
}

remote_dir_exists() {
    "${ADB[@]}" shell test -d "$1" >/dev/null 2>&1
}

remote_file_exists() {
    "${ADB[@]}" shell test -f "$1" >/dev/null 2>&1
}

check_permission() {
    local path=$1 out
    out=$("${ADB[@]}" shell ls -ld "$path" 2>&1 | tr -d '\r' || true)
    if [[ "$out" == *"Permission denied"* ]]; then
        warn "无法读取 $path: Permission denied。若设备是 userdebug/rooted，可先执行 'adb root' 再重试；否则需用 root 权限或 recovery 提取。"
        return 0
    fi
    return 1
}

# 拉取文件到临时路径再安装到目标（dry-run 不写入）
pull_file_to() {
    local remote=$1 local_path=$2
    local tmpdir tmp
    tmpdir=$(mktemp -d)
    tmp="$tmpdir/pulled"
    if ! "${ADB[@]}" pull "$remote" "$tmp" >/dev/null 2>&1; then
        if ! "${ADB[@]}" exec-out cat "$remote" >"$tmp" 2>/dev/null; then
            rm -rf -- "$tmpdir"
            die "拉取失败: $remote -> $local_path（检查路径是否存在/可读，必要时 adb root）"
        fi
    fi
    mkdir -p -- "$(dirname -- "$local_path")"
    install -m 0644 -- "$tmp" "$local_path"
    rm -rf -- "$tmpdir"
}

# 拉取目录内容（远端目录本身）到 local 目录下
pull_dir_contents() {
    local remote=$1 local_dir=$2
    local tmp log
    tmp=$(mktemp -d)
    log=$(mktemp)
    if ! "${ADB[@]}" pull "$remote" "$tmp/src" >"$log" 2>&1; then
        cat -- "$log" >&2
        rm -rf -- "$tmp" "$log"
        die "拉取目录失败: $remote（检查是否存在/可读，必要时 adb root）"
    fi
    if [[ ! -d "$tmp/src" ]]; then
        rm -rf -- "$tmp" "$log"
        die "拉取结果不是目录: $remote"
    fi
    # 用设备内容整体替换目标目录，避免残留旧设备/旧版本文件
    rm -rf -- "$local_dir"
    mkdir -p -- "$local_dir"
    cp -a -- "$tmp/src/." "$local_dir/"
    rm -rf -- "$tmp" "$log"
}

# 拉取 sysfs 文本文件（adb pull 对 sysfs 不可靠）
pull_text_file() {
    local remote=$1 local_path=$2
    local tmp
    tmp=$(mktemp)
    if ! "${ADB[@]}" exec-out cat "$remote" >"$tmp" 2>/dev/null || [[ ! -s "$tmp" ]]; then
        rm -f -- "$tmp"
        die "读取失败或内容为空: $remote（socinfo 需要 /sys/devices/soc0 可读）"
    fi
    mkdir -p -- "$(dirname -- "$local_path")"
    install -m 0644 -- "$tmp" "$local_path"
    rm -f -- "$tmp"
}

# ---------- TA ----------

ta_mismatch=0

pull_ta() {
    log "== 拉取 FPC 指纹 TA (fpcenu.*) =="
    local dir="" f missing=() found_dir=""
    local -a candidates=("${TA_DIR_CANDIDATES[@]}")

    for dir in "${candidates[@]}"; do
        if remote_dir_exists "$dir"; then
            if remote_file_exists "$dir/fpcenu.mdt"; then
                found_dir=$dir
                break
            fi
            check_permission "$dir/fpcenu.mdt" || true
        elif remote_exists "$dir"; then
            check_permission "$dir" || true
        fi
    done

    if [[ -z "$found_dir" ]]; then
        local gfenu_hint=""
        for dir in "${candidates[@]}"; do
            if remote_file_exists "$dir/gfenu.mdt"; then
                gfenu_hint="在 $dir 找到 gfenu.mdt —— 这台设备可能是 Goodix 指纹变体；本仓库当前构建 FPC (csot-fpc) 变体，需要 fpcenu.*。"
                break
            fi
        done
        local checked
        checked=$(printf '%s, ' "${candidates[@]}")
        die "找不到 fpcenu.mdt（已检查: ${checked%, }）。${gfenu_hint} 若路径存在但无权限，请先 adb root 或使用 root/recovery 提取。"
    fi

    log "TA 来源目录: $found_dir"
    for f in "${FPC_FILES[@]}"; do
        if ! remote_file_exists "$found_dir/$f"; then
            missing+=("$f")
        fi
    done
    if [[ ${#missing[@]} -gt 0 ]]; then
        die "设备 $found_dir 缺少 TA 文件: ${missing[*]}"
    fi

    local pulled=0 bytes=0
    for f in "${FPC_FILES[@]}"; do
        if [[ "$DRY_RUN" == 1 ]]; then
            log "[dry-run] 将拉取 $found_dir/$f -> $TA_DEST/$f"
        else
            pull_file_to "$found_dir/$f" "$TA_DEST/$f"
            local got
            got=$(sha256sum "$TA_DEST/$f" | awk '{print $1}')
            local size
            size=$(stat -c %s "$TA_DEST/$f")
            bytes=$((bytes + size))
            pulled=$((pulled + 1))
            if [[ "$got" != "${FPC_SHA256[$f]}" ]]; then
                warn "$f SHA256 不一致:"
                warn "  expected ${FPC_SHA256[$f]} (PKGBUILD sha256sums)"
                warn "  got      $got"
                ta_mismatch=1
            fi
        fi
    done

    if [[ "$DRY_RUN" == 1 ]]; then
        log "[dry-run] TA: ${#FPC_FILES[@]} 个文件；会校验 PKGBUILD 中的 SHA256"
    else
        log "TA 完成: ${pulled} 个文件, ${bytes} 字节, 目录 $TA_DEST"
        for f in "${FPC_FILES[@]}"; do
            printf '  %s  %s\n' "$(sha256sum "$TA_DEST/$f" | awk '{print $1}')" "$f" >&2
        done
        if [[ "$ta_mismatch" == 0 ]]; then
            log "TA SHA256 全部与 firmware PKGBUILD 一致"
        fi
    fi

    if [[ "$CACHE_SYNC" == 1 ]]; then
        local cache_pkg="$CACHE_DIR/pkgbuilds/firmware/sm8250-xiaomi-elish"
        if [[ -d "$cache_pkg" ]]; then
            if [[ "$DRY_RUN" == 1 ]]; then
                log "[dry-run] 将同步 TA 到构建缓存: $cache_pkg/"
            else
                cp -a -- "$TA_DEST"/fpcenu.* "$cache_pkg/"
                log "已同步 TA 到构建缓存: $cache_pkg/"
            fi
        else
            log "未找到构建缓存目录 $cache_pkg，跳过 TA 同步（首次构建时 kupferbootstrap 会生成）"
        fi
    fi
}

# ---------- hexagonfs / qcom ----------

pull_qcom() {
    log "== 拉取 hexagonfs 树 (qcom/sm8250/Xiaomi/elish) =="
    local pulled_files=0
    local qcom_log
    qcom_log=$(mktemp)

    # 1) ACDB: /vendor/etc/acdbdata -> acdb/
    local acdb_src=/vendor/etc/acdbdata
    if ! remote_dir_exists "$acdb_src"; then
        check_permission "$acdb_src" || true
        rm -f -- "$qcom_log"
        die "找不到 $acdb_src（hexagonrpcd 的 acdb 来源）"
    fi
    if [[ "$DRY_RUN" == 1 ]]; then
        log "[dry-run] 将拉取 $acdb_src/ -> $QCOM_DEST/acdb/"
    else
        pull_dir_contents "$acdb_src" "$QCOM_DEST/acdb"
    fi

    # 2) DSP: /vendor/dsp -> dsp/{adsp,cdsp,sdsp}
    local dsp_src=/vendor/dsp
    if ! remote_dir_exists "$dsp_src"; then
        check_permission "$dsp_src" || true
        rm -f -- "$qcom_log"
        die "找不到 $dsp_src（hexagonrpcd 的 dsp 来源）"
    fi
    if [[ "$DRY_RUN" == 1 ]]; then
        log "[dry-run] 将拉取 $dsp_src/ -> $QCOM_DEST/dsp/"
    else
        pull_dir_contents "$dsp_src" "$QCOM_DEST/dsp"
    fi

    # 3) 传感器配置: /vendor/etc/sensors/config -> sensors/config/
    local sensor_cfg_src=/vendor/etc/sensors/config
    if ! remote_dir_exists "$sensor_cfg_src"; then
        check_permission "$sensor_cfg_src" || true
        rm -f -- "$qcom_log"
        die "找不到 $sensor_cfg_src（传感器 JSON 配置来源）"
    fi
    if [[ "$DRY_RUN" == 1 ]]; then
        log "[dry-run] 将拉取 $sensor_cfg_src/ -> $QCOM_DEST/sensors/config/"
    else
        pull_dir_contents "$sensor_cfg_src" "$QCOM_DEST/sensors/config"
    fi

    # 4) sns_reg.conf <- /vendor/etc/sensors/sns_reg_config（备用 sns_reg.conf）
    local sns_conf_src="" c
    for c in "${SNS_REG_CONF_CANDIDATES[@]}"; do
        if remote_file_exists "$c"; then
            sns_conf_src=$c
            break
        fi
    done
    if [[ -z "$sns_conf_src" ]]; then
        check_permission "${SNS_REG_CONF_CANDIDATES[0]}" || true
        rm -f -- "$qcom_log"
        die "找不到 ${SNS_REG_CONF_CANDIDATES[0]}（hexagonrpcd 的 sensors/sns_reg.conf 来源）"
    fi
    if [[ "$DRY_RUN" == 1 ]]; then
        log "[dry-run] 将拉取 $sns_conf_src -> $QCOM_DEST/sensors/sns_reg.conf"
    else
        pull_file_to "$sns_conf_src" "$QCOM_DEST/sensors/sns_reg.conf"
    fi

    # 5) persist 传感器数据: registry 校准文件 + 列表/设置/版本
    local persist_dir="" d
    for d in "${PERSIST_SENSOR_DIR_CANDIDATES[@]}"; do
        if remote_dir_exists "$d"; then
            persist_dir=$d
            break
        fi
        if remote_exists "$d"; then
            check_permission "$d" || true
        fi
    done
    if [[ -z "$persist_dir" ]]; then
        check_permission "${PERSIST_SENSOR_DIR_CANDIDATES[0]}" || true
        rm -f -- "$qcom_log"
        die "找不到 persist 传感器目录（已检查: ${PERSIST_SENSOR_DIR_CANDIDATES[*]}）。这是每台设备独立的校准数据，必须从本机 persist 提取；可能需要 adb root。"
    fi
    log "persist 传感器目录: $persist_dir"

    local registry_src=""
    local -a registry_candidates=(
        "$persist_dir/registry/registry"
        "$persist_dir/registry"
    )
    for d in "${registry_candidates[@]}"; do
        if remote_dir_exists "$d"; then
            registry_src=$d
            break
        fi
    done
    if [[ -z "$registry_src" ]]; then
        check_permission "$persist_dir/registry/registry" || true
        rm -f -- "$qcom_log"
        die "找不到 persist sensor registry 目录（已检查: ${registry_candidates[*]}）。没有校准 registry 传感器 DSP 无法工作；可能需要 adb root。"
    fi
    if [[ "$DRY_RUN" == 1 ]]; then
        log "[dry-run] 将拉取 $registry_src/ -> $QCOM_DEST/sensors/registry/"
    else
        pull_dir_contents "$registry_src" "$QCOM_DEST/sensors/registry"
    fi

    local f
    for f in sensors_list.txt cit_sensors_list.txt sensors_settings sns_reg_version; do
        if remote_file_exists "$persist_dir/$f"; then
            if [[ "$DRY_RUN" == 1 ]]; then
                log "[dry-run] 将拉取 $persist_dir/$f -> $QCOM_DEST/sensors/$f"
            else
                pull_file_to "$persist_dir/$f" "$QCOM_DEST/sensors/$f"
            fi
        else
            case "$f" in
                cit_sensors_list.txt)
                    : ;; # 可选文件
                *)
                    warn "persist 中缺少 $persist_dir/$f（可选项，elish-qcom-rootfs 会在缺失时跳过；若传感器异常请检查设备端该文件）"
                    ;;
            esac
        fi
    done

    # 6) socinfo: /sys/devices/soc0/*（hexagonfs 需要固件副本，不能软链 /sys）
    local key
    for key in "${SOCINFO_KEYS[@]}"; do
        if [[ "$DRY_RUN" == 1 ]]; then
            log "[dry-run] 将读取 /sys/devices/soc0/$key -> $QCOM_DEST/socinfo/$key"
        else
            pull_text_file "/sys/devices/soc0/$key" "$QCOM_DEST/socinfo/$key"
        fi
    done

    if [[ "$DRY_RUN" == 1 ]]; then
        rm -f -- "$qcom_log"
        log "[dry-run] hexagonfs 检查完成（未写入）"
        return 0
    fi

    # 校验关键目录非空
    local missing=()
    [[ -d "$QCOM_DEST/acdb" ]] && find "$QCOM_DEST/acdb" -type f -print -quit | grep -q . || missing+=("acdb/")
    [[ -d "$QCOM_DEST/dsp/adsp" ]] && find "$QCOM_DEST/dsp/adsp" -type f -print -quit | grep -q . || missing+=("dsp/adsp/")
    [[ -d "$QCOM_DEST/dsp/cdsp" ]] && find "$QCOM_DEST/dsp/cdsp" -type f -print -quit | grep -q . || missing+=("dsp/cdsp/")
    [[ -d "$QCOM_DEST/dsp/sdsp" ]] && find "$QCOM_DEST/dsp/sdsp" -type f -print -quit | grep -q . || missing+=("dsp/sdsp/")
    [[ -d "$QCOM_DEST/sensors/config" ]] && find "$QCOM_DEST/sensors/config" -type f -print -quit | grep -q . || missing+=("sensors/config/")
    [[ -d "$QCOM_DEST/sensors/registry" ]] && find "$QCOM_DEST/sensors/registry" -type f -print -quit | grep -q . || missing+=("sensors/registry/")
    [[ -s "$QCOM_DEST/sensors/sns_reg.conf" ]] || missing+=("sensors/sns_reg.conf")
    for key in "${SOCINFO_KEYS[@]}"; do
        [[ -s "$QCOM_DEST/socinfo/$key" ]] || missing+=("socinfo/$key")
    done
    if [[ ${#missing[@]} -gt 0 ]]; then
        rm -f -- "$qcom_log"
        die "拉取后缺少关键内容: ${missing[*]}（检查 adb 权限或设备路径）"
    fi

    pulled_files=$(find "$QCOM_DEST" -type f | wc -l | tr -d ' ')
    local total_bytes
    total_bytes=$(find "$QCOM_DEST" -type f -printf '%s\n' | awk '{s+=$1} END{print s+0}')
    local tree_sha
    tree_sha=$(find "$QCOM_DEST" -type f -print0 | LC_ALL=C sort -z | xargs -0 sha256sum | sha256sum | awk '{print $1}')
    log "hexagonfs 完成: ${pulled_files} 个文件, ${total_bytes} 字节, 目录 $QCOM_DEST"
    log "hexagonfs 树内容摘要 sha256: $tree_sha"
    printf '  sensors/registry 文件数: %s\n' "$(find "$QCOM_DEST/sensors/registry" -type f | wc -l | tr -d ' ')" >&2
    printf '  sensors/config 文件数:   %s\n' "$(find "$QCOM_DEST/sensors/config" -type f | wc -l | tr -d ' ')" >&2
    printf '  dsp 文件数:              %s\n' "$(find "$QCOM_DEST/dsp" -type f | wc -l | tr -d ' ')" >&2
    rm -f -- "$qcom_log"
}

# ---------- 可选内核固件探测（不拉取） ----------

probe_extra() {
    log "== 探测可选内核固件（仅报告，不拉取） =="
    local fw_dirs=(
        /vendor/firmware_mnt/image
        /vendor/firmware/image
        /vendor/firmware
    )
    local -a found=() missing=()
    local dir f

    for f in adsp.mbn cdsp.mbn slpi.mbn venus.mbn a650_zap.mbn; do
        local hit=0
        for dir in "${fw_dirs[@]}"; do
            if remote_file_exists "$dir/$f"; then
                found+=("$dir/$f")
                hit=1
                break
            fi
        done
        [[ "$hit" == 1 ]] || missing+=("$f")
    done

    # cirrus / novatek：可能在 /vendor/firmware 下直接存在或子目录
    local cirrus_found="" novatek_found=""
    local -a cirrus_candidates=(
        /vendor/firmware/cs35l41-dsp1-diag.wmfw
        /vendor/firmware/cirrus/cs35l41-dsp1-diag.wmfw
        /vendor/firmware/cs35l41-dsp1-spk-prot.wmfw
    )
    local -a novatek_candidates=(
        /vendor/firmware/nt36523.bin
        /vendor/firmware/nt36523_boe.bin
        /vendor/firmware/novatek/nt36523.bin
    )
    for f in "${cirrus_candidates[@]}"; do
        if remote_file_exists "$f"; then
            cirrus_found=$f
            break
        fi
    done
    for f in "${novatek_candidates[@]}"; do
        if remote_file_exists "$f"; then
            novatek_found=$f
            break
        fi
    done

    if [[ -n "$cirrus_found" ]]; then
        found+=("$cirrus_found (cirrus/cs35l41*)")
    else
        missing+=("cirrus/cs35l41*")
    fi
    if [[ -n "$novatek_found" ]]; then
        found+=("$novatek_found (novatek/nt36523*)")
    else
        missing+=("novatek/nt36523*")
    fi

    if [[ ${#found[@]} -gt 0 ]]; then
        log "设备上找到以下可选固件（firmware-sm8250-xiaomi-elish PKGBUILD 会从 GitHub tarball 获取，无需手动拉取）:"
        printf '  %s\n' "${found[@]}" >&2
    fi
    if [[ ${#missing[@]} -gt 0 ]]; then
        log "设备上未找到以下可选固件（同样由 PKGBUILD 的 GitHub tarball 提供，不影响构建）: ${missing[*]}"
    fi

    # gfenu.* 仅探测并提示
    local gfenu_dir=""
    for dir in "${TA_DIR_CANDIDATES[@]}"; do
        if remote_file_exists "$dir/gfenu.mdt"; then
            gfenu_dir=$dir
            break
        fi
    done
    if [[ -n "$gfenu_dir" ]]; then
        log "探测到 Goodix 指纹 TA gfenu.* 位于 $gfenu_dir（本仓库 FPC 变体不使用；如需 Goodix 变体请另行适配 PKGBUILD）"
    else
        log "未探测到 gfenu.mdt（FPC 设备属正常；本仓库使用 fpcenu.*）"
    fi
}

# ---------- 主流程 ----------

if [[ "$ONLY" == "ta" || "$ONLY" == "all" ]]; then
    pull_ta
fi
if [[ "$ONLY" == "qcom" || "$ONLY" == "all" ]]; then
    pull_qcom
fi
if [[ "$ONLY" == "extra" || "$ONLY" == "all" ]]; then
    probe_extra
fi

if [[ "$ta_mismatch" == 1 && "$ALLOW_TA_MISMATCH" == 0 ]]; then
    die "fpcenu.* 的 SHA256 与 firmware PKGBUILD 不一致。请确认设备版本，必要时更新 pkgbuilds/firmware/sm8250-xiaomi-elish/PKGBUILD 的 sha256sums 后重试（或加 --allow-ta-mismatch 仅警告）。"
fi

if [[ "$DRY_RUN" == 1 ]]; then
    log "dry-run 完成，未写入任何文件。"
else
    log "全部完成。别忘了字体（JetBrains Maple Mono）需自行下载到 rootfs/usr/share/fonts/jetbrains-maple-mono/。"
fi
