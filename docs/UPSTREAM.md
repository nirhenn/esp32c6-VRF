# Upstream provenance

- Repository: `https://github.com/waveshareteam/ESP32-C6-Touch-AMOLED-2.16`
- Upstream commit: `294543798f1a44e2f2c4d2976522323f2beee11d`
- Source imported from: `02_Example/ESP-IDF-v5.5.3/09_LVGL_V9_Test`
- Vendor firmware source: `03_Firmware/01_Fac-v1.0.0.bin`
- Imported: 2026-12-03

The vendor recovery image is intentionally ignored by this repository. Its
expected checksum is committed in `factory-reference/SHA256SUMS`; obtain the
binary from the upstream repository when a generic recovery image is needed.

Waveshare does not publish application source matching the factory binary.
The LVGL v9 example is the closest complete editable ESP-IDF display/touch
starting point. The exact full-flash image captured from this development board
remains local and ignored as described in [recovery documentation](RECOVERY_AND_ROLLBACK.md).
