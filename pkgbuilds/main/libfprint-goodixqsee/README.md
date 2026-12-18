# Goodix + FPC QSEECOM build

`1.94.100-7` retains the Goodix GF3626 driver and adds an **experimental**
`fpcqsee` backend for elish's `fpcenu` TA. Both backends are present in the same
library. FPC enrollment, verification, cancellation, direct libfprint identify,
deletion and non-empty database restoration have passed on the elish CSOT/FPC
test device. Goodix still requires acceptance on real Goodix hardware.

The unchanged source archive is pinned by SHA-256. Apply the three patches
through `prepare()` on a freshly extracted `src/libfprint`; do not apply them
over the earlier manually edited cache source. The archive remains a local
build input, excluded from Git. No TA firmware or database is included.

- `0001`: platform subtype, sysfs property and discovery. Match the bound
  driver `fpc_qsee_hw` and the complete OF compatible string
  `xiaomi,elish-fpc-qsee` on the device itself. Goodix misc matching is unchanged.
- `0002`: QCBOR source and headers, with one redundant declaration removed
  for libfprint's warning policy. Copyright notices are retained.
- `0003`: FPC backend, QSEECOM adapter, host storage/index, Gatekeeper identity,
  Meson registration and hardware-free discovery/probe and identify
  finalization regression tests. Identify finalization runs after every normal
  identify result, including no-match; authentication HAT is still required for
  a match and no-match never fabricates a scan print.
  The storage/index/identity helpers and initial driver state machine derive
  from `/tmp/opencode/xiaomi-sheng-fingerprint` and `/tmp/opencode/ref-fpc`;
  those temporary reference paths are not build dependencies.

The backend reads `firmware_name` from the discovered platform sysfs path,
accepts `fpcenu`, uses the QSEECOM `/dev/teeN` interface (implementation ID 5),
and stores Linux state below `/var/lib/fprint/fpcqsee`. It does not use the
Mink/QTEE object transport, `device_prepare`, bio command 21 or hw_auth
command 6. The board package/DT must still ensure Goodix and FPC do not bind
to GPIO125/GPIO23 together.

Validation on 2026-12-18:

```sh
meson setup /tmp/elish-libfprint-build /path/to/patched/libfprint \
  -Ddrivers=goodixqsee,fpcqsee -Dudev_rules=disabled -Ddoc=false \
  -Dgtk-examples=false -Dintrospection=false -Dinstalled-tests=false
meson compile -C /tmp/elish-libfprint-build
meson test -C /tmp/elish-libfprint-build --print-errorlogs \
  fpc-qsee-discovery fpc-qsee-finalization goodix-qsee-proto \
  fpi-device fpi-ssm fpi-assembling
```

All six selected tests passed on x86_64 and in the aarch64 `makepkg` check.
The discovery test checks the
UDEV class and IDs, sysfs propagation, probe acceptance of `fpcenu`, rejection
of other firmware names, and unchanged Goodix misc properties. It does not
emulate the kernel's entire udev enumeration or exercise the TA.
The broad test run had a metainfo validation failure (network URL checks and
empty USB provides in a platform-only build); 33 hardware/introspection tests
were skipped. This is not a claim that every libfprint test passed.

Device acceptance on 2026-12-18 (elish CSOT/FPC):

- fprintd enrolled `right-index-finger`; correct and incorrect fingers produced
  real match/no-match results, including correct matches after a rejection.
- Cancellation released the device and subsequent desktop authentication
  matched. Direct `fp_device_identify_sync` returned `matched=1`.
- Deleting only the test finger produced an empty list. Restoring a freshly
  archived non-empty `/var/lib/fprint` state and reloading the TA restored the
  finger and a subsequent real match. Wrapped ciphertext is randomized and is
  not compared byte-for-byte during DB export checks.
- The installed -7 package, with no `/run` library override, survived an fprintd
  restart and matched again. Denial desktop authentication also matched
  repeatedly. Occasional capture retry/no-match remains possible.

Remaining limitations:

1. Intermittent secure-OS `SEND_CMD_NO_THREAD` after TA reload is not proven
   fixed. Client reuse avoids repeating global bio init on device reopen, but
   this is not a cold-boot or secure-OS root-cause fix.
2. Recognition is usable, not infallible: retries and false rejections still
   occur. Do not convert touch/retry events into successful authentication.
3. Goodix hardware acceptance is still pending; FPC test results are not
   evidence that a Goodix board works.
4. Screen-off IRQ wake was not part of this acceptance run.
