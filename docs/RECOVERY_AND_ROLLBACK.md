# Recovery and rollback

This document records the recoverable development state for the connected
Waveshare ESP32-C6-Touch-AMOLED-2.16. Device-specific binaries are deliberately
ignored by Git because full flash may contain credentials, NVS state, and other
private material.

## Exact board backup

The authoritative rollback image is the complete 16 MB flash dump captured
before custom firmware was written:

```text
Local file: factory-backups/waveshare-esp32c6-16MB-20261203-115711.bin
Size:       16,777,216 bytes
SHA-256:    e8ce1a7173f743632b96d776b52a9fd500d6f8c2ec1130eedaa33bf65e344bf1
```

The extracted active factory application is a convenience artifact, not a
replacement for the full image:

```text
Local file: factory-backups/01_Fac-active-ota0-6MB-20261203.bin
Offset:     0x20000
Size:       6,291,456 bytes
SHA-256:    6cede8dd1f735d1b7111ae8d9be8ba7d7630fb2b7f16f358caf4c34b729b5bf6
```

The full dump includes bootloader, partition table, NVS, applications, and
assets and is therefore the only byte-for-byte restore point for this board.

## Generic vendor fallback

Waveshare's downloadable image is retained locally as a secondary fallback:

```text
Local file: factory-reference/01_Fac-v1.0.0.bin
Size:       15,859,712 bytes
SHA-256:    1dd2be304bec964831eec8484c67c97d7b56934343defc4ebcab63ed84d32c33
```

Its checksum remains committed in `factory-reference/SHA256SUMS`; the binary is
ignored. Obtain it from the upstream source recorded in [UPSTREAM.md](UPSTREAM.md).
The vendor binary is not byte-identical to the connected board's deployed
image, so prefer the exact full dump.

## Current eFuse and recovery state

Read-only inspection on 2026-12-03 confirmed:

- eFuse key block 0 purpose is `HMAC_UP`; the key is read/write protected.
- Secure Boot is disabled.
- SPI boot flash encryption is disabled.
- ROM download mode is enabled.
- USB Serial/JTAG download mode is enabled.

The additional HMAC key is irreversible but does not prevent the original
factory application from booting because that application does not depend on
the encrypted application NVS. With Secure Boot and flash encryption disabled,
the full-flash restore remains viable.

No MAC address, unique ID, or historical serial-device path is recorded in
this public document.

## Verification

Before any destructive restore, independently verify:

```sh
wc -c factory-backups/waveshare-esp32c6-16MB-20261203-115711.bin
shasum -a 256 factory-backups/waveshare-esp32c6-16MB-20261203-115711.bin
```

The restore script performs the checksum check again and refuses to proceed on
a mismatch. Phase 0 verified all recovery checksums and shell-script syntax but
did not write flash or eFuses.

## Exact restore procedure

Restoring is destructive. Put the board in download mode if necessary, detect
the current port, then run:

```sh
./scripts/detect-board.sh
./scripts/restore-board-backup.sh /dev/cu.usbmodemXXXX RESTORE_BOARD_BACKUP
```

The script requires exactly two arguments, an existing serial path, the exact
confirmation phrase, and the expected SHA-256 before invoking `esptool` for a
16 MB write at offset `0x0`.

For generic vendor fallback only:

```sh
./scripts/restore-factory.sh /dev/cu.usbmodemXXXX RESTORE
```

## Future security boundary

After Secure Boot or full flash encryption is provisioned, this plaintext
factory restore model may no longer boot or may violate the production threat
model. That later phase must replace it with signed/encrypted recovery, retained
key custody, and at least one unprovisioned development board before irreversible
eFuses are committed.
