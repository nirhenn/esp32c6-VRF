# Phase 5 validation record

Status: **Phase 5 closeout approved with explicitly deferred overall-QA gates**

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
- software-controlled AMOLED Off at 60 seconds with the CST9217 interrupt path
  left active and the first wake touch consumed;
- safe Dim fallback remains available if later durability testing finds a
  CST9217 wake regression.

## Wi-Fi touchscreen integration and accepted deferral

Issue `#31` integrated the bounded 2.4 GHz scan list into the single-resident
production view. Target testing confirmed aligned scan rows, SSID selection,
masked password entry with hold-to-reveal, visible Back and Cancel paths, and
secure transient-buffer clearing. The password-screen Cancel path was corrected
to use a fixed foreground action bar outside page scrolling and was confirmed
on the target display. The implementation attaches to the Matter-owned station;
it does not create a second Wi-Fi interface or erase fabrics.

On 2026-12-14 the product owner explicitly deferred the following items to the
overall QA phase instead of treating them as Phase 5 merge blockers:

- dedicated connection-progress, failure/retry, and success/Done screens;
- user cancellation of an in-progress network switch with automatic rollback;
- wrong-password, unavailable-AP, DHCP-failure, and two-access-point rollback
  hardware scenarios;
- 25 repeated scan/open/cancel/connect cycles, power-cycle persistence, and the
  30-minute Wi-Fi/Matter/Zigbee/UI coexistence soak.

These are unverified deferred requirements, not passing evidence. Issue `#31`
remains the traceability record for overall QA until they are completed.

## Automated evidence

| Gate | Result |
|---|---|
| Host, ASan/UBSan, simulator, and profile composition | passed; four simulator scenarios and UI core passed |
| Repository and secret preflight | passed; no credential, backup, generated-toolchain, or oversized artifact staged |
| Shell syntax checks | passed |
| `zigbee-matter` build | passed; 3,105,872 bytes; SHA-256 `931c8124ebba33e85e99c0f9d1f36b1136addc3dfca5953422db7fc90ef8b6ec` |
| `zigbee-hap` build | passed; 2,403,552 bytes; SHA-256 `7cd35b98a8d41cd212792a5a530aedda70c34803113a5f2c0849a35e83a76553` |
| `zigbee-probe` build | passed; 2,401,696 bytes; SHA-256 `8c232d91e4eb0f3a1c69d1c60cbbe5e02468026f7931cd6ebb4b4265f584deef` |
| Embedded RGB565 wallpaper | passed; 460,800 bytes; SHA-256 `5274187a6ab3982d9b4c9af658989f6ca35ca4b2af02504b3f75c3133dc021b5` |
| Exact-board rollback image | passed; 16,777,216 bytes; documented SHA-256 matched |
| Factory application rollback image | passed; 6,291,456 bytes; documented SHA-256 matched |
| Generic Waveshare recovery image | passed against `factory-reference/SHA256SUMS` |
| Read-only eFuse preflight | passed; HMAC key state unchanged, Secure Boot and flash encryption disabled, ROM download mode available |

The existing Phase 4 host matrix covers 0/1/6/8/9/64 discovery inventories,
malformed responses, cancellation, stable identities, and missing/return. Its
eight-zone capacity result is retained only as historical stress evidence. The
approved shipping ceiling is six, and Phase 6 must prove seventh-zone rejection
without creating a second parser or discovery state machine.

## Rollback and target gate

AMOLED Off passed its initial exact-hardware acceptance on 2026-12-23. The
board entered Dim after 30 seconds and panel Off after 60 seconds while the
CST9217 interrupt remained active. On revision `217bbac`, the first short touch
powered the panel and remained on the Idle view without dispatching a UI
action; a second, separate touch restored the prior Setup view. The serial
trace recorded `WAKE_TOUCH_CONSUMED panel_only=1 second_tap_required=1`, and no
panic, watchdog, allocation, panel-command, or touch-I2C failure was observed
during the acceptance cycle.

This proves the required interaction on the target but is not the full
durability gate. Before release qualification, repeat at least 100 Off/wake
cycles, include a held first touch to prove it cannot open the favorite zone,
and record any panel-command, touch-I2C, watchdog, or allocation failures. If
the CST9217 interrupt does not remain reliable, retain Dim and disable the
second transition.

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

## Visual-fidelity correction

Target photographs showed that the first Phase 5 image rendered the functional
shell but not the specified sunset wallpaper, and that stale profile
configuration reduced the intended temperature and idle typography. The JPEG
decoder required a full 480 by 480 RGB565 output allocation (460,800 bytes),
which cannot succeed within the non-PSRAM dual-stack heap budget. The UI also
did not check whether decoding had succeeded.

Revision `9f239fe` replaces runtime JPEG decoding and SPIFFS mounting with a
design-darkened, flash-resident RGB565 image descriptor. It validates the
embedded asset size before use, emits `UI_ASSET_WALLPAPER_READY`, and aligns
incremental profile configurations with the checked-in 40- and 48-pixel font
defaults. This keeps the large pixel payload in mapped flash and requires no
full-frame decode buffer.

The corrective Matter image was flashed without erasing NVS. Exact-hardware
observation confirmed the clean revision, wallpaper readiness on Home and Idle,
six stable Matter endpoints, both existing fabrics, Wi-Fi recovery, six
successful 60-second reports, and 94 seconds without a reset. At 94 seconds the
system reported 37,152 bytes free, a 27,440-byte low-water mark, a 16,384-byte
largest block, 2,380 bytes telemetry stack reserve, and a healthy watchdog.
Final photographic comparison of the corrected pixels remains pending.

The earlier boot-loop correction image embedded clean source revision `5ff5937`.
A second post-flash check of that image confirmed the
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
- Panel Off and consumed first-touch wake passed one exact-hardware acceptance
  cycle; the 100-cycle durability and held-touch qualification remain release
  gates.
- Complete Wi-Fi network-switch transaction UX and its extended fault/persistence
  matrix are deferred to overall QA under issue `#31`.
