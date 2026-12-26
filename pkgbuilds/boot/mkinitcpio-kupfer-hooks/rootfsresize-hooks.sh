#!/usr/bin/ash

# Log to the kernel log so initramfs resize results are visible in dmesg/journal
# even with "quiet splash" on the kernel command line.
log() {
  echo "<6>rootfsresize: $*" > /dev/kmsg 2>/dev/null || true
}

run_hook() {
  # rootfsdetect must be run first, or otherwise a root variable must be defined in the boot cmdline
  if [ ! -n $root ]; then
    log "root variable undefined. Aborting..."
    return 1
  fi

  dev="$(readlink -f "$root" 2>/dev/null)"
  size="$(cat "/sys/class/block/${dev##*/}/size" 2>/dev/null)"
  log "start: root=$root dev=$dev size_sectors=$size"

  # Sets $LOOPDEV and $SUBPARTNUMBER
  get_loopdev_partinfo $root

  # Check if root is inside of a nested partition table and fall over to resizing fs if not
  if [ -n $LOOPDEV ] && [ -n $SUBPARTNUMBER ] ; then
    if parted -s "$LOOPDEV" print free | tail -n2 | head -n1 | grep -qi "free space"; then
      log "Found unallocated space on a subpartition. Resizing..."
      parted -s "$LOOPDEV" resizepart "$SUBPARTNUMBER" 100%
      partprobe
    fi
  fi

  unset LOOPDEV
  unset SUBPARTNUMBER

  out="$(e2fsck -fy "$root" 2>&1)"
  rc=$?
  log "e2fsck rc=$rc"
  [ -z "$out" ] || echo "<6>rootfsresize: e2fsck: $out" > /dev/kmsg 2>/dev/null || true
  # Exit codes 0-3 mean the filesystem was checked and is now clean.
  if [ "$rc" -ge 4 ]; then
    log "e2fsck failed (rc=$rc), skipping resize"
    return 1
  fi

  # The initramfs runs before the RTC is probed, so the clock is still in 1970.
  # e2fsck marks the clock as insane and does not update s_lastcheck, leaving
  # s_lastcheck older than the image's s_mtime; resize2fs then refuses to run.
  # The filesystem was just checked by e2fsck, so force the resize past that
  # timestamp check.
  out="$(resize2fs -f "$root" 2>&1)"
  rc=$?
  log "resize2fs rc=$rc"
  [ -z "$out" ] || echo "<6>rootfsresize: resize2fs: $out" > /dev/kmsg 2>/dev/null || true
}
