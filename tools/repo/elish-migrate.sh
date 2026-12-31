#!/usr/bin/bash
# Migrate an older arch4elish Linux installation onto the signed [elish]
# package repository, then use the same full-upgrade transaction as
# elish-update (including first-migration --overwrite and legacy override
# downgrades).
#
# This script is meant to be copied to an existing device and run as root:
#   sudo bash elish-migrate.sh
#
# For a local test mirror (for example an HTTP server serving upload/):
#   sudo bash elish-migrate.sh --repo-url http://<host>:8000
set -euo pipefail

REPO="NekoMake/arch4elish"
PACMAN_CONF="/etc/pacman.conf"
MIRRORLIST="/etc/pacman.d/elish-mirrorlist"
KEYRING_DIR="/usr/share/pacman/keyrings"
LOG="/var/log/elish-migrate.log"
KEY_B64="mDMEazYoMxYJKwYBBAHaRw8BAQdAbtsuK+nQsisfQ5asHwk/QhZzoOTHeAPOCdciC74NORS0OWFyY2g0ZWxpc2ggUmVsZWFzZSBTaWduaW5nIEtleSA8cmVsZWFzZUBhcmNoNGVsaXNoLmxvY2FsPoiQBBMWCgA4FiEEA7U5X9yFCq88Jc9bVKg1+bUHjxkFAms2KDMCGwMFCwkIBwIGFQoJCAsCBBYCAwECHgECF4AACgkQVKg1+bUHjxkOcAD9HLxOTe7TczZWY3PDT2qLjegrxUp3zFr7VtP17wajKhkA/jGEzModpMWgt8m9hBC4xXgyUzoGpjYnf0xitue2fsML"
TRUST_LINE="03B5395FDC850AAF3C25CF5B54A835F9B5078F19:4:"
FPR="${TRUST_LINE%%:*}"

REPO_URL=""
TAG=""
DRY_RUN=0
NO_UPGRADE=0

usage() {
    cat <<'USAGE'
Usage: sudo bash elish-migrate.sh [OPTIONS]

Migrate an older arch4elish installation to the signed [elish] repository,
install the elish keyring, and run the same full-upgrade transaction as
elish-update. After this completes, use `sudo elish-update` for future updates.

Options:
  --repo-url URL   Use an explicit [elish] Server URL (for local testing)
  --tag TAG        Pin the mirror to an immutable elish-repo-* GitHub tag
  --dry-run        Show planned actions; do not modify the system
  --no-upgrade     Set up keyring/repository config only; do not run pacman
  -h, --help       Show this help
USAGE
}

die() {
    echo "elish-migrate: $*" >&2
    exit 1
}

say() {
    echo "elish-migrate: $*"
}

log() {
    printf '%s elish-migrate: %s\n' "$(date -Is)" "$*" | tee -a "$LOG"
}

run_logged() {
    "$@" 2>&1 | tee -a "$LOG"
    return "${PIPESTATUS[0]}"
}

validate_tag() {
    case "$1" in
        elish-repo-*) ;;
        *) die "refusing unexpected release tag: $1" ;;
    esac
    if ! printf '%s\n' "$1" | grep -Eq '^elish-repo-[A-Za-z0-9._-]+$'; then
        die "invalid release tag: $1"
    fi
}

write_mirrorlist() {
    local dir tmp
    dir="$(dirname "$MIRRORLIST")"
    install -d -m 0755 "$dir"
    tmp="$(mktemp "$dir/.elish-mirrorlist.XXXXXX")"
    {
        printf '%s\n' "# Managed by elish-update; bootstrap mirror until the first update."
        printf 'Server = %s\n' "$REPO_URL"
    } >"$tmp" || { rm -f "$tmp"; return 1; }
    chmod 0644 "$tmp" || { rm -f "$tmp"; return 1; }
    mv -f "$tmp" "$MIRRORLIST" || { rm -f "$tmp"; return 1; }
}

while [ "$#" -gt 0 ]; do
    case "$1" in
        --repo-url)
            [ "$#" -ge 2 ] || die "--repo-url requires a value"
            REPO_URL="$2"
            shift 2
            ;;
        --repo-url=*)
            REPO_URL="${1#*=}"
            shift
            ;;
        --tag)
            [ "$#" -ge 2 ] || die "--tag requires a value"
            TAG="$2"
            shift 2
            ;;
        --tag=*)
            TAG="${1#*=}"
            shift
            ;;
        --dry-run)
            DRY_RUN=1
            shift
            ;;
        --no-upgrade)
            NO_UPGRADE=1
            shift
            ;;
        -h|--help)
            usage
            exit 0
            ;;
        *)
            echo "elish-migrate: unknown argument: $1" >&2
            usage >&2
            exit 2
            ;;
    esac
done

if [ -n "$REPO_URL" ] && [ -n "$TAG" ]; then
    die "--repo-url and --tag cannot be used together"
fi
if [ -n "$TAG" ]; then
    validate_tag "$TAG"
    REPO_URL="https://github.com/${REPO}/releases/download/${TAG}"
elif [ -z "$REPO_URL" ]; then
    REPO_URL="https://github.com/${REPO}/releases/latest/download"
fi
REPO_URL="${REPO_URL%/}"

if [ "$DRY_RUN" -eq 0 ] && [ "$(id -u)" -ne 0 ]; then
    die "must be run as root (use sudo)"
fi
[ "$(uname -m)" = "aarch64" ] || die "this migration script is for aarch64 elish systems"
[ -f "$PACMAN_CONF" ] || die "missing $PACMAN_CONF"

for cmd in pacman pacman-key gpg curl base64 awk mktemp install cmp vercmp; do
    command -v "$cmd" >/dev/null 2>&1 || die "required command not found: $cmd"
done
case "$REPO_URL" in
    http://*|https://*) ;;
    *) die "unsupported repository URL: $REPO_URL" ;;
esac

if [ "$DRY_RUN" -eq 1 ]; then
    echo "elish-migrate: dry-run (no changes will be made)"
    echo "  repository URL: $REPO_URL"
    if grep -q '^\[elish\]' "$PACMAN_CONF"; then
        echo "  pacman.conf: [elish] block already present"
    else
        echo "  pacman.conf: would insert [elish] before [boot] (with backup)"
    fi
    if grep -q '^\[denial-apps-gpui\]' "$PACMAN_CONF"; then
        echo "  pacman.conf: [denial-apps-gpui] block already present"
    else
        echo "  pacman.conf: would insert [denial-apps-gpui] block (with backup)"
    fi
    if [ -f "$KEYRING_DIR/elish.gpg" ] && [ -f "$KEYRING_DIR/elish-trusted" ]; then
        echo "  keyring files: present"
    else
        echo "  keyring files: would install embedded public key under $KEYRING_DIR"
    fi
    if [ -d /etc/pacman.d/gnupg ]; then
        echo "  pacman keyring: present"
    else
        echo "  pacman keyring: would run pacman-key --init and --populate elish"
    fi
    if [ -f "$MIRRORLIST" ]; then
        echo "  mirrorlist: would update $MIRRORLIST"
    else
        echo "  mirrorlist: would create $MIRRORLIST"
    fi
    if [ "$NO_UPGRADE" -eq 1 ]; then
        echo "  packages: --no-upgrade requested"
    else
        echo "  packages: would run pacman -Sy, then preflight and apply pacman -Su"
        echo "            (installing elish-meta and downgrading legacy audio overrides)"
    fi
    exit 0
fi

if [ -x /usr/local/bin/elish-update ] && grep -q '^\[elish\]' "$PACMAN_CONF" &&
   pacman -Q elish-meta >/dev/null 2>&1; then
    say "system is already migrated; use: sudo elish-update"
    exit 0
fi

mkdir -p "$(dirname "$LOG")"
touch "$LOG"

log "starting old-system migration (repository: $REPO_URL)"

# Fail before modifying the system if the repository database is unavailable.
if ! curl -fsSIL --max-time 20 "${REPO_URL}/elish.db" >/dev/null; then
    die "repository database is not reachable: ${REPO_URL}/elish.db"
fi

# 1. Install the embedded public key/trust entry before pacman can verify
#    the [elish] database. The elish-keyring package will later own these
#    exact files and re-run pacman-key --populate elish.
install -d -m 0755 "$KEYRING_DIR"
tmpgpg="$(mktemp)"
tmptrust="$(mktemp)"
cleanup() { rm -f "$tmpgpg" "$tmptrust"; }
trap cleanup EXIT
printf '%s' "$KEY_B64" | base64 -d > "$tmpgpg"
printf '%s\n' "$TRUST_LINE" > "$tmptrust"
install -m 0644 "$tmpgpg" "$KEYRING_DIR/elish.gpg"
install -m 0644 "$tmptrust" "$KEYRING_DIR/elish-trusted"
rm -f "$tmpgpg" "$tmptrust"
trap - EXIT

if [ ! -d /etc/pacman.d/gnupg ]; then
    log "initializing pacman keyring"
    pacman-key --init >>"$LOG" 2>&1
fi
if ! pacman-key --list-keys "$FPR" >/dev/null 2>&1; then
    log "populating elish keyring"
    run_logged pacman-key --populate elish
fi

# 2. Add [elish] before [boot] so it takes precedence over kupfer prebuilts
#    for same-name packages. Keep a timestamped backup for rollback.
if grep -q '^\[elish\]' "$PACMAN_CONF"; then
    log "$PACMAN_CONF already contains [elish]"
else
    backup="${PACMAN_CONF}.elish-backup.$(date +%Y%m%d-%H%M%S)"
    cp -a "$PACMAN_CONF" "$backup"
    log "backed up $PACMAN_CONF to $backup"
    tmpconf="$(mktemp "${PACMAN_CONF}.XXXXXX")"
    ELISH_BLOCK=$(cat <<'EOF'
# arch4elish signed package repository (immutable GitHub Releases).
# The keyring is provided by elish-keyring; elish-update pins the mirrorlist.
[elish]
SigLevel = Required DatabaseRequired
Include = /etc/pacman.d/elish-mirrorlist
EOF
)
    ELISH_BLOCK="$ELISH_BLOCK" awk '
        BEGIN { block = ENVIRON["ELISH_BLOCK"]; inserted = 0 }
        !inserted && /^\[boot\]/ { print block; print ""; inserted = 1 }
        { print }
        END { if (!inserted) { print ""; print block } }
    ' "$PACMAN_CONF" > "$tmpconf"
    chmod 0644 "$tmpconf"
    chown root:root "$tmpconf" 2>/dev/null || true
    mv -f "$tmpconf" "$PACMAN_CONF"
    log "inserted [elish] repository block into $PACMAN_CONF"
fi

ensure_denial_apps_repo() {
    if grep -q '^\[denial-apps-gpui\]' "$PACMAN_CONF"; then
        log "$PACMAN_CONF already contains [denial-apps-gpui]"
        return 0
    fi
    local backup tmpconf block
    backup="${PACMAN_CONF}.denial-apps-gpui-backup.$(date +%Y%m%d-%H%M%S)"
    cp -a "$PACMAN_CONF" "$backup"
    log "backed up $PACMAN_CONF to $backup"
    block=$(cat <<'EOF'
# Upstream prebuilt denial-oobe / denial-oobe-service / denial-panel packages
# (unsigned rolling GitHub Release repository per architecture).
[denial-apps-gpui]
SigLevel = Optional TrustAll
Server = https://github.com/minecraft1024a/denial-apps-gpui/releases/download/pacman-$arch
EOF
)
    tmpconf="$(mktemp "${PACMAN_CONF}.XXXXXX")"
    if ! DENIAL_BLOCK="$block" awk '
        BEGIN { block = ENVIRON["DENIAL_BLOCK"]; inserted = 0 }
        !inserted && /^\[core\]/ { print block; print ""; inserted = 1 }
        { print }
        END { if (!inserted) { print ""; print block } }
    ' "$PACMAN_CONF" > "$tmpconf"; then
        rm -f "$tmpconf"
        die "failed to rewrite $PACMAN_CONF"
    fi
    chmod 0644 "$tmpconf"
    chown root:root "$tmpconf" 2>/dev/null || true
    mv -f "$tmpconf" "$PACMAN_CONF"
    log "inserted [denial-apps-gpui] repository block into $PACMAN_CONF"
}

ensure_denial_apps_repo

# 3. Write the bootstrap mirrorlist. elish-update will later replace this with
#    an immutable release tag URL after resolving releases/latest.
write_mirrorlist
log "wrote $MIRRORLIST (Server = $REPO_URL)"

if [ "$NO_UPGRADE" -eq 1 ]; then
    log "repository setup complete; --no-upgrade requested"
    exit 0
fi

# 4. Refresh databases and migrate in one full transaction. Explicitly target
#    elish-meta so the component stack and elish-update are installed even if
#    no installed package pulls them.
log "refreshing sync databases"
run_logged pacman -Sy --noconfirm

legacy=()
for pkg in pipewire-pulse wireplumber libpulse; do
    if ! pacman -Q "$pkg" >/dev/null 2>&1; then
        continue
    fi
    local_ver="$(LC_ALL=C pacman -Q "$pkg" | awk '{print $2}')"
    sync_ver="$(LC_ALL=C pacman -Si "$pkg" 2>/dev/null | awk -F': ' '/^Version/{print $2; exit}')"
    if [ -n "$sync_ver" ] && [ "$local_ver" != "$sync_ver" ] &&
       [ "$(vercmp "$local_ver" "$sync_ver")" -gt 0 ]; then
        legacy+=("$pkg")
    fi
done
if [ "${#legacy[@]}" -gt 0 ]; then
    log "including retired audio override downgrades in the full transaction: ${legacy[*]}"
fi

overwrite=()
if ! pacman -Q elish-meta >/dev/null 2>&1; then
    log "first component-package migration: allowing packages to replace untracked rootfs files under /etc and /usr"
    overwrite=(--overwrite '/etc/*' --overwrite '/usr/*')
fi

log "preflighting full upgrade (pacman -Su --print ${legacy[*]:-} elish-meta)"
if ! run_logged pacman -Su --print "${overwrite[@]}" "${legacy[@]}" elish-meta; then
    log "preflight failed; no packages upgraded. Fix the reported issue and retry."
    exit 1
fi

log "applying full upgrade (pacman -Su)"
run_logged pacman -Su --noconfirm "${overwrite[@]}" "${legacy[@]}" elish-meta

# elish-update owns the default mirrorlist file in its package payload and may
# overwrite the bootstrap URL during the transaction. Restore the selected URL
# so --tag / --repo-url remains effective until the first elish-update run.
write_mirrorlist
log "restored mirrorlist after package installation (Server = $REPO_URL)"

for pkg in elish-meta elish-keyring elish-update pipewire-elish-pulse \
           wireplumber-elish-mixer libpulse-elish-preload; do
    pacman -Q "$pkg" >/dev/null 2>&1 || die "expected package missing after migration: $pkg"
done
log "migration complete; future updates: sudo elish-update"
