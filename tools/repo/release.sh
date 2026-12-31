#!/usr/bin/env bash
# Build selected allowlisted packages, sign the [elish] repo, and publish it.
#
# Usage:
#   tools/repo/release.sh [options] [PKGBASE...]
#
# With no PKGBASE arguments, all allowlisted pkgbases are built.
# Without --dry-run this creates a real GitHub Release; use --dry-run first.
set -euo pipefail
cd "$(dirname "$0")/../.."

usage() {
    cat <<'EOF'
Usage: tools/repo/release.sh [options] [PKGBASE...]

Build packages (optional), sign the [elish] pacman repository, verify it, and
publish it as an immutable GitHub Release.

Arguments:
  PKGBASE...       pkgbase paths relative to pkgbuilds/ (e.g. main/elish-update).
                   If omitted, all allowlisted pkgbases are built.

Options:
  --tag TAG        Release tag (default: elish-repo-YYYY.MM.DD)
  --no-build       Skip package compilation and use existing kupfer cache
  --dry-run        Build local repo but only print the gh release command
  -h, --help       Show this help

Examples:
  tools/repo/release.sh --dry-run --no-build
  tools/repo/release.sh main/elish-update device/device-sm8250-common
  tools/repo/release.sh --tag elish-repo-2026.12.31
EOF
}

die() {
    echo "error: $*" >&2
    exit 1
}

tag=""
dry_run=0
no_build=0
build_args=()

while [ "$#" -gt 0 ]; do
    case "$1" in
        -h|--help)
            usage
            exit 0
            ;;
        --tag)
            [ "$#" -ge 2 ] || die "--tag requires a value"
            tag="$2"
            shift 2
            ;;
        --tag=*)
            tag="${1#*=}"
            shift
            ;;
        --no-build)
            no_build=1
            shift
            ;;
        --dry-run)
            dry_run=1
            shift
            ;;
        --)
            shift
            build_args+=("$@")
            break
            ;;
        -*)
            echo "error: unknown option: $1" >&2
            usage >&2
            exit 2
            ;;
        *)
            build_args+=("$1")
            shift
            ;;
    esac
done

tag="${tag:-elish-repo-$(date +%Y.%m.%d)}"
if [[ ! "$tag" =~ ^elish-repo-[A-Za-z0-9._-]+$ ]]; then
    die "invalid immutable release tag: $tag"
fi

if command -v gh >/dev/null 2>&1 && gh release view "$tag" >/dev/null 2>&1; then
    die "release $tag already exists; release tags are immutable"
fi

python3 tools/audio/sync-package.py --check
python3 tools/rootfs/sync-package.py --check

if [ "$no_build" -eq 0 ]; then
    echo "[1/4] Building packages..."
    if [ "${#build_args[@]}" -gt 0 ]; then
        tools/repo/build-packages.sh "${build_args[@]}"
    else
        tools/repo/build-packages.sh
    fi
else
    echo "[1/4] Skipping package build (--no-build)"
fi

echo "[2/4] Checking package cache..."
tools/repo/build-repo.py check

echo "[3/4] Building signed repository: $tag"
tools/repo/build-repo.py build --tag "$tag" --force
(
    cd artifacts/elish-repo/upload
    sha256sum -c SHA256SUMS
)

if [ "$dry_run" -eq 1 ]; then
    echo "[4/4] Dry-run publish (no upload)"
    tools/repo/build-repo.py publish --tag "$tag" --dry-run
else
    echo "[4/4] Publishing GitHub Release: $tag"
    tools/repo/build-repo.py publish --tag "$tag"
fi
