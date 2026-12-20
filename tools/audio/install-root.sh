#!/usr/bin/env bash
# Run from the reviewed deployment bundle as root, with user audio stopped.
set -euo pipefail
[[ $EUID == 0 ]] || { echo 'Run this installer with sudo.' >&2; exit 1; }
cd -- "$(dirname -- "$(readlink -f -- "$0")")"
sha256sum --check SHA256SUMS
new=device-sm8250-common-0.1-6-aarch64.pkg.tar.zst
old=device-sm8250-common-0.1-1-aarch64.pkg.tar.xz
backup=/var/backups/elish-speaker-$(date +%Y%m%d-%H%M%S)
install -d -m750 "$backup"
install -m600 "$old" "$backup/previous-package.pkg.tar.xz"
files=(usr/share/alsa/ucm2/Xiaomi/elish/HiFi.conf
       usr/share/alsa/ucm2/Xiaomi/elish/elish.conf)
tar -C / -cpf "$backup/previous-ucm.tar" "${files[@]}"
pacman -Q device-sm8250-common > "$backup/previous-version.txt"
baseline=${ELISH_AUDIO_ROLLBACK_BACKUP:-$backup}
if [[ $(pacman -Q device-sm8250-common) != 'device-sm8250-common 0.1-1' && -z ${ELISH_AUDIO_ROLLBACK_BACKUP:-} ]]; then
    echo 'Set ELISH_AUDIO_ROLLBACK_BACKUP to the original 0.1-1 backup when upgrading a test package.' >&2
    exit 1
fi
[[ -f "$baseline/previous-ucm.tar" ]]
rollback() {
    trap - ERR
    echo "Installation failed; restoring the previous package and UCM from $backup" >&2
    systemctl disable --now elish-speaker.service || true
    pacman -U --noconfirm "$backup/previous-package.pkg.tar.xz"
    tar -C / -xpf "$baseline/previous-ucm.tar"
    systemctl daemon-reload
}
trap rollback ERR
pacman -U --noconfirm "$new"
systemctl daemon-reload
systemctl enable elish-speaker.service
systemctl restart elish-speaker.service
ready=0
for ((attempt=0; attempt<40; attempt++)); do
    if timeout 1 /usr/lib/elish-speaker status > "$backup/service-status.json" 2>/dev/null; then
        ready=1
        break
    fi
    sleep 0.2
done
[[ $ready == 1 ]] || { journalctl -u elish-speaker.service -n50 --no-pager; false; }
trap - ERR
printf 'Installed speaker calibration service. Backup: %s\n' "$backup"
echo 'Restart user audio, then run verify-playback.sh. No reboot is needed.'
