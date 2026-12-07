# Phase 5 validation record

Status: **software and rollback gates green; target flash pending**

This record separates automated evidence from direct target observation. It
contains no Wi-Fi credentials, commissioning payload, board MAC address,
network identifier, controller URL, or unsanitized serial capture.

## Implemented product flows

- retained Home, two-page 2×2 zone dashboard, zone detail, Setup Hub, and eight
  subsystem screens;
- profile-aware, checksummed, non-secret onboarding resume for Matter, HAP, and
  probe builds;
- explicit bounded CCM scan/cancel/manual-candidate/confirm flow using the
  Phase 4 simulator contract and the six-zone reference inventory;
- live Wi-Fi, Zigbee, and Matter status with typed scan/pair actions;
- sanitized diagnostics and measured scoped-reset holds;
- 30-second Active-to-Dim glance view, consumed wake tap, deliberate favorite
  zone hold, ±2-pixel shift, brightness control, and wallpaper preference;
- safe Dim fallback. AMOLED Off is disabled until CST92xx wake is proven.

## Automated evidence

| Gate | Result |
|---|---|
| Host, ASan/UBSan, simulator, and profile composition | passed; four simulator scenarios and UI core passed |
| Repository and secret preflight | passed; no credential, backup, generated-toolchain, or oversized artifact staged |
| Shell syntax checks | passed |
| `zigbee-matter` build | passed; 2,660,400 bytes; SHA-256 `5874925d134819e326d22824def7492ccc6ef14d49ca6ea79f2675f941278944` |
| `zigbee-hap` build | passed; 1,971,184 bytes; SHA-256 `893728e019d76eceb84a2c37d896f8c94dde3a99370d33f0051bf584d961b8e0` |
| `zigbee-probe` build | passed; 1,969,328 bytes; SHA-256 `d89c0017027a284feb4556cb9b7762fdb2c35178e97c549b44c7450581b7e69c` |
| Matter wallpaper partition | passed; 3,145,728 bytes; SHA-256 `a7331bf9db3109ffa85492b663006db13e1ab528769268fd688da5387343c747` |
| Exact-board rollback image | passed; 16,777,216 bytes; documented SHA-256 matched |
| Factory application rollback image | passed; 6,291,456 bytes; documented SHA-256 matched |
| Generic Waveshare recovery image | passed against `factory-reference/SHA256SUMS` |
| Read-only eFuse preflight | passed; HMAC key state unchanged, Secure Boot and flash encryption disabled, ROM download mode available |

The existing Phase 4 host matrix covers 0/1/6/8/9/64 discovery inventories,
malformed responses, cancellation, stable identities, missing/return, and the
eight-enabled-zone ceiling. Phase 5 reuses that contract; it does not create a
second parser or discovery state machine.

## Rollback and target gate

Before flashing, independently verify the ignored 16 MiB full-flash backup and
its documented SHA-256, run the read-only security/eFuse preflight, and confirm
the detected device path. Flash the reviewed `zigbee-matter` image without an
erase or eFuse write.

After flashing, directly observe and record:

1. one stable boot with no reset loop, watchdog, allocation failure, or protocol
   startup failure;
2. Home, both zone pages, detail, Setup Hub, and all subsystem routes;
3. scan/cancel/confirm state, pairing state text, and disabled unsafe full reset;
4. Dim at 30 seconds, pixel movement, consumed wake tap, and favorite-zone hold;
5. Wi-Fi/Matter/Zigbee continuity and acceptable sanitized heap/stack telemetry.

Do not exercise a destructive scoped reset solely for this visual acceptance;
their previously validated subsystem contracts and hold routing are reviewed
separately. A real CCM validation remains a later hardware compatibility gate.

## Residual limits

- Physical CCM compatibility is unclaimed without a real CCM controller.
- Native HAP production certification and Tuya-module compatibility remain
  separate release gates.
- Full factory reset stays disabled until a coordinated erase API can prove
  ownership and preservation rules across every protocol.
- Panel Off stays disabled until the CST92xx interrupt can wake the target
  reliably; Dim is the Phase 5 shipping behavior.
