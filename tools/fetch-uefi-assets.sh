#!/bin/bash
# Fetch the pinned Xiaomi Pad 5 Pro UEFI assets (boot-elish.img and GRUB
# BOOTAA64.EFI) into the local build cache.  Nothing is committed to git.
#
# Usage: tools/fetch-uefi-assets.sh [--dest DIR] [--force]
# Default destination: ${ELISH_UEFI_DIR:-$HOME/.cache/kupfer/images/uefi-src}

set -euo pipefail

REPO="lgs3137/xiaomi-elish-linux"
COMMIT="84a638e0b5a347f4a8eff34820e2f1871f7f3412"

# remote path|local relative path|sha256
ASSETS=(
  "edk2/boot-elish.img|boot-elish.img|cea42343d841527272d913356fe6ba709a9df591e2741e49faf5f044f0dfef1c"
  "esp/EFI/BOOT/BOOTAA64.EFI|esp/EFI/BOOT/BOOTAA64.EFI|1a528994733e1fe64ea09519c3e8f7b4c07288a773e98c04d95d523a30b0f5f4"
)

dest="${ELISH_UEFI_DIR:-$HOME/.cache/kupfer/images/uefi-src}"
force=0
while [ $# -gt 0 ]; do
  case "$1" in
    --dest)
      [ $# -ge 2 ] || { echo "error: --dest needs a path" >&2; exit 2; }
      dest="$2"
      shift 2
      ;;
    --force)
      force=1
      shift
      ;;
    -h|--help)
      sed -n '2,9p' "$0" | sed 's/^# \{0,1\}//'
      exit 0
      ;;
    *)
      echo "error: unknown argument: $1" >&2
      exit 2
      ;;
  esac
done

sha256_of() {
  sha256sum "$1" | awk '{print $1}'
}

download_one() {
  local remote="$1" out="$2" expected="$3"
  local raw_url="https://raw.githubusercontent.com/${REPO}/${COMMIT}/${remote}"
  local tmp="${out}.part"
  mkdir -p "$(dirname "$out")"
  rm -f "$tmp"

  local mirrors=()
  if [ -n "${GHPROXY:-}" ]; then
    mirrors+=("${GHPROXY%/}")
  fi
  mirrors+=("https://ghproxy.net" "https://gh-proxy.com" "https://ghfast.top" "")

  local mirror url ok=0
  for mirror in "${mirrors[@]}"; do
    if [ -n "$mirror" ]; then
      url="${mirror}/${raw_url}"
    else
      url="$raw_url"
    fi
    echo "Downloading $remote from $url"
    if command -v curl >/dev/null 2>&1; then
      if curl -fL --connect-timeout 15 --max-time 600 -o "$tmp" "$url" 2>/dev/null; then
        if [ "$(sha256_of "$tmp")" = "$expected" ]; then
          ok=1
          break
        fi
        echo "SHA256 mismatch, trying next source" >&2
      fi
    elif command -v wget >/dev/null 2>&1; then
      if wget -q -T 30 -O "$tmp" "$url"; then
        if [ "$(sha256_of "$tmp")" = "$expected" ]; then
          ok=1
          break
        fi
        echo "SHA256 mismatch, trying next source" >&2
      fi
    else
      echo "error: curl or wget is required" >&2
      exit 1
    fi
    rm -f "$tmp"
  done

  if [ "$ok" -ne 1 ] && command -v gh >/dev/null 2>&1; then
    echo "Downloading $remote via GitHub API"
    if gh api -H "Accept: application/vnd.github.raw" \
      "repos/${REPO}/contents/${remote}?ref=${COMMIT}" >"$tmp" 2>/dev/null; then
      if [ "$(sha256_of "$tmp")" = "$expected" ]; then
        ok=1
      fi
    fi
  fi

  if [ "$ok" -ne 1 ]; then
    rm -f "$tmp"
    echo "error: failed to fetch $remote (expected SHA256 $expected)" >&2
    exit 1
  fi
  mv -f "$tmp" "$out"
  echo "OK $out"
}

for entry in "${ASSETS[@]}"; do
  IFS='|' read -r remote rel expected <<<"$entry"
  out="${dest}/${rel}"
  if [ "$force" -ne 1 ] && [ -f "$out" ] && [ "$(sha256_of "$out")" = "$expected" ]; then
    echo "Cached $out"
    continue
  fi
  download_one "$remote" "$out" "$expected"
done

echo "UEFI assets ready in $dest"
