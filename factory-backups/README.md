# Connected-board factory backup

This directory contains the authoritative pre-modification flash image read
from the connected Waveshare ESP32-C6-Touch-AMOLED-2.16.

- File: `waveshare-esp32c6-16MB-20261203-115711.bin`
- Size: 16,777,216 bytes (complete 16 MB flash)
- SHA-256: `e8ce1a7173f743632b96d776b52a9fd500d6f8c2ec1130eedaa33bf65e344bf1`
- Board: ESP32-C6, QFN40, revision 0.2
- Flash: 16 MB
- Captured: 2026-12-03 11:57 Asia/Jerusalem

The board MAC address, unique identifiers, and historical serial-device path
are intentionally excluded from this public metadata.

The dump completed successfully and was independently checked for exact size
and SHA-256 identity. Reading it did not erase or write any flash.

The active factory application partition was also extracted as a convenient
standalone artifact:

- File: `01_Fac-active-ota0-6MB-20261203.bin`
- Flash offset: `0x20000`
- Partition size: 6,291,456 bytes (6 MB)
- SHA-256: `6cede8dd1f735d1b7111ae8d9be8ba7d7630fb2b7f16f358caf4c34b729b5bf6`
- App metadata: project `01_Fac`, ESP-IDF v5.5.3, compiled 2026-07-22 19:15

The full 16 MB dump remains the authoritative rollback because the demo can
also depend on its bootloader, partition table, NVS, and asset partitions.

## Vendor-image comparison

This board's deployed image is not byte-identical to Waveshare's downloadable
`01_Fac-v1.0.0.bin`. Both identify ESP-IDF v5.5.3, but their bootloader build
metadata differs:

- Connected board: `Jul 22 2026 19:16:31`
- Downloadable image: `Mar 31 2026 09:52:51`

The connected-board dump is therefore the preferred exact restore point for
this unit. The Waveshare image in `factory-reference/` remains a generic
vendor recovery fallback.

The `.bin` file is intentionally ignored by Git because it may include
device-specific settings or credentials. Store a second copy securely outside
this repository before overwriting the board.

To restore this exact board image, use the checksum-guarded command below.
It is destructive and requires the explicit confirmation phrase:

```sh
./scripts/restore-board-backup.sh /dev/cu.usbmodemXXXX RESTORE_BOARD_BACKUP
```

## Post-backup eFuse state

The first encrypted-NVS custom firmware boot assigned eFuse key block 0 to
`HMAC_UP`. Secure Boot and flash encryption are still disabled, and ROM
download mode is still enabled. This irreversible extra HMAC key does not
prevent flashing or booting this original factory image because the factory
firmware does not use encrypted NVS. The guarded restore command therefore
remains the authoritative rollback procedure for this board.
