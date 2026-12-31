#!/usr/bin/env bash
# Build the allowlisted arch4elish packages in dependency order.
#
# Usage:
#   tools/repo/build-packages.sh              # build all allowlisted pkgbases
#   tools/repo/build-packages.sh PATH...      # build only selected pkgbases
#
# The component package inputs are synced from rootfs/ first, then pkgbuilds/
# (including untracked generated files/) is rsynced to ~/.cache/kupfer/pkgbuilds/.
set -euo pipefail
cd "$(dirname "$0")/../.."

python3 tools/audio/sync-package.py --check
python3 tools/rootfs/sync-package.py --check
rsync -a --exclude='.git' ./pkgbuilds/ ~/.cache/kupfer/pkgbuilds/

if [ "$#" -gt 0 ]; then
    paths=("$@")
else
    mapfile -t paths < <(sed -e 's/#.*//' -e '/^[[:space:]]*$/d' tools/repo/packages.txt)
fi

kupferbootstrap packages build --arch aarch64 --force "${paths[@]}"
