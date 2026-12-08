# Phase 5 validation record

Status: **software, rollback, and boot-stability gates green; final Zigbee
re-admission and complete visual route acceptance pending**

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
| `zigbee-matter` build | passed; 2,661,328 bytes; SHA-256 `d93d9dbc90ff380a131db58bc37ef8229ee332e35f067894aaa25c7265e41775` |
| `zigbee-hap` build | passed; 1,972,224 bytes; SHA-256 `0a5c06ee0fd8838636a917dd1b7b530429ba77cb42617b553633f0cfd135b346` |
| `zigbee-probe` build | passed; 1,970,384 bytes; SHA-256 `214ea1cc5e38d6408e6b4acf79a96b46d0da463708e95f0c5233b7936daf32a4` |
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

## Boot-loop regression and target evidence

The first production-UI target image constructed every screen tree at startup.
It exhausted the fixed 40 KiB LVGL pool while adding styles to a zone-detail
navigation button. With allocation assertions disabled in that image, LVGL
dereferenced the failed style-list allocation, raised a load-access panic, and
software-reset repeatedly.

The correction keeps exactly one view tree resident. Navigation deletes the
previous view before creating Home, Zones, Zone Detail, Idle, Setup, or the
shared subsystem view. It retains the 40 KiB pool required by the dual-radio
memory budget, enables allocation assertions for clean configurations, and
emits sanitized LVGL pool utilization after each view transition.

Exact-hardware validation after the corrective flash observed:

- stable startup through UI, Wi-Fi, Matter, and Zigbee initialization with no
  panic, watchdog, allocation failure, or repeated reset;
- Home at 41% LVGL use with 22,808 bytes free, Setup at 45% with 21,196 bytes
  free, Zones at 41% with 22,568 bytes free, and Zone Detail at 52% with 18,488
  bytes free;
- repeated Home, Setup, subsystem, Idle, Zones, and Zone Detail transitions
  without progressive pool loss or a crash;
- both existing Matter fabrics restored, six stable zone endpoints restored,
  Wi-Fi connected, and all six Matter reports completed after 60 seconds;
- 96 seconds of observation with 22,536 bytes minimum system heap, a 14,592-byte
  largest block, 2,368 bytes telemetry stack reserve, and a healthy watchdog.

Zigbee initialized all six endpoints but reported factory-new admission retries
because the coordinator was not open for joining during this run. Re-admission
to the existing coordinator remains the final radio acceptance action; it is
not a recurrence of the UI boot-loop defect.

The final flashed image embeds clean source revision `5ff5937` and has the
Matter-image checksum recorded above. A second post-flash check confirmed the
same UI utilization, both Matter fabrics, all six Matter and Zigbee endpoints,
Wi-Fi recovery after an initial reconnect, and 33 seconds without a reset. The
current system heap recovered to 31,908 bytes; its transient minimum reached
13,416 bytes during network recovery. That low-water mark is retained as a
Phase 5 hardening measurement even though it caused no allocation failure or
watchdog event.

## Residual limits

- Physical CCM compatibility is unclaimed without a real CCM controller.
- Native HAP production certification and Tuya-module compatibility remain
  separate release gates.
- Full factory reset stays disabled until a coordinated erase API can prove
  ownership and preservation rules across every protocol.
- Panel Off stays disabled until the CST92xx interrupt can wake the target
  reliably; Dim is the Phase 5 shipping behavior.
