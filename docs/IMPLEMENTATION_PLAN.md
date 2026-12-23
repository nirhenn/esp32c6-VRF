# Implementation plan

This plan is governed by the invariants and acceptance criteria in
[the canonical DDD](DDD_ESP32-C6_VRF_Multi-Zone_Bridge.md). A phase does not
advance until its gate passes. Failures and evidence are recorded before the
design is changed.

## Phase 0 — repository, design baseline, and recovery safety

Status: **complete (2026-12-03)**

Deliverables:

- Establish the source baseline on public GitHub `nirhenn/esp32c6-VRF`.
- Store all authoritative designs under `docs/` and mark historical input.
- Verify exact-board and generic-vendor recovery artifacts without flashing.
- Verify the connected board's security/eFuse state read-only.
- Build the unmodified baseline and exclude secrets/generated artifacts.

Recorded evidence:

- Full 16 MB backup: 16,777,216 bytes, SHA-256
  `e8ce1a7173f743632b96d776b52a9fd500d6f8c2ec1130eedaa33bf65e344bf1`.
- Active factory application: 6,291,456 bytes, SHA-256
  `6cede8dd1f735d1b7111ae8d9be8ba7d7630fb2b7f16f358caf4c34b729b5bf6`.
- Generic vendor image: 15,859,712 bytes, SHA-256
  `1dd2be304bec964831eec8484c67c97d7b56934343defc4ebcab63ed84d32c33`.
- All shell scripts passed `sh -n` syntax checks.
- Restore script requires an existing serial port plus the exact phrase
  `RESTORE_BOARD_BACKUP` and verifies the image checksum before writing.
- Read-only eFuse inspection: block 0 is `HMAC_UP` and unreadable; Secure Boot
  and flash encryption are disabled; ROM and USB download modes remain enabled.
- ESP-IDF 5.5.3 baseline build passed. Application size is `0x193b00`; each
  5 MB OTA slot has `0x36c500` bytes (68%) free.
- No flash write, restore, or eFuse write was performed in Phase 0.

Gate: repository and remote verification, documentation link checking, staged
secret/large-file scan, and both Phase 0 commits pushed to `origin/main`.

## Phase 1 — profiles, toolchains, and resource baseline

Status: **complete (2026-12-04)**

1. Pin ESP-IDF 5.5.6, ESP Zigbee SDK 2.1.0, ESP-Matter release/v1.5, and a
   tested Espressif HomeKit SDK release/v5.x commit.
2. Add `zigbee-matter`, `zigbee-hap`, and `zigbee-probe` build profiles without
   placing credentials or setup codes in defaults.
3. Validate Matter's recommended IDF version against 5.5.6 before integration.
4. Replace demo assets with a minimal production UI shell and instrument free/
   minimum heap, largest block, task stacks, reset reason, and watchdogs.

Gate: all profiles build reproducibly; baseline display/touch/Wi-Fi behavior is
unchanged; measured memory budgets leave documented margins.

Recorded evidence:

- All three profiles build successfully with the project-local ESP-IDF v5.5.6
  toolchain and the ESP32-C6 target. Each profile produces a `0x164360` byte
  application, leaving `0x39bca0` bytes (72%) free in a 5 MiB OTA slot.
- Static size analysis reports 228,994 bytes of DIRAM used (50.65%) and 223,118
  bytes free. The inherited option that put LVGL fast code in internal RAM was
  disabled after live measurement showed insufficient protocol headroom. The
  detailed baseline and future budget policy are recorded in
  [the Phase 1 resource baseline](PHASE_1_RESOURCE_BASELINE.md).
- The production shell retains the existing display, touch, Wi-Fi setup,
  encrypted credential storage, hostname, and OTA-validation paths. It replaces
  the LVGL widget demo and reports heap, minimum heap, largest internal block,
  telemetry-task stack high-water mark, reset reason, uptime, and task-watchdog
  health.
- The task watchdog is serviced every second independently of the configurable
  telemetry reporting interval, preventing a reporting interval from causing a
  watchdog reboot loop.
- SDK selections and immutable revisions are recorded in
  [the dependency pins](DEPENDENCY_PINS.md). ESP-Matter v1.5 recommends IDF
  5.5.5; the board baseline passes on 5.5.6, while the real Matter stack remains
  subject to the isolated Phase 2 compile, commission, and interoperability
  gate.
- The optimized `zigbee-probe` profile was flashed only after the exact 16 MiB
  rollback image and current eFuse state were reverified. A 61-second hardware
  soak initialized the PMIC, AMOLED, CST9217 touch IRQ, LVGL, encrypted NVS,
  Wi-Fi station, touchscreen setup path, and `esp32c6` hostname without a
  reboot. At 61 seconds it reported 144,324 bytes free heap, a 140,200-byte
  minimum, a 124,928-byte largest internal block, 2,436 bytes of telemetry-task
  stack reserve, and a healthy watchdog. No eFuse was changed.

## Phase 2 — independent protocol probes

Status: **complete** — PR `#5` was squash-merged as
`01b1efbdd3675ba193fd10d2df19b1dc6bb9b212` after exact-hardware acceptance,
final review, passing CI, and the repository owner's documented
single-engineer approval exception.

1. Pair a minimal multi-endpoint thermostat ZED with the exact Zemismart M6.
2. Record interview data, clusters, endpoint presentation, writes, and reports.
3. Prove whether six standard thermostat endpoints appear independently.
4. Audit the custom Tuya product's hardware/authorization path, gateway
   conversion editor, and panel support without releasing the product.
5. Prove the minimal custom-DP path before expanding to the then-current
   60-DP portal export. This is historical Phase 2 evidence; the approved
   release contract is now six zones and 46 active DPs.
6. Build isolated HAP and Matter bridge probes with simulated six-zone state.
7. Validate native Matter directly with iPhone plus Apple Home hub. Keep native
   HAP as an optional follow-up.

Gate: native Matter commissions directly into Apple Home as six independent
thermostats, persists through reboot, survives scoped reset/recommissioning,
and passes its soak. Zigbee radio/network admission must be observed. Tuya
module interoperability and optional HAP remain separate release/backlog
items; Tuya `0xEF00` or product mappings are added only from authorized,
captured evidence.

Current implementation evidence:

- The real ESP Zigbee SDK 2.1.0 stack builds for ESP32-C6 with six thermostat
  endpoints (10–15), bounded writes, join/reset UI, structured write/join/report
  logs, and deterministic simulated zone state. The application is `0x1a35d0`
  bytes and leaves `0x35ca30` bytes (67%) free in each 5 MiB OTA slot.
- The dual-stack Zigbee plus Matter profile builds an aggregator plus six
  persistent dynamic bridged thermostat endpoints. Its application is
  `0x252d20` bytes and leaves `0x2ad2e0` bytes (54%) free. Wi-Fi is mandatory
  for both Matter and CCM. Matter/CHIP exclusively owns the driver, station
  interface, and retry lifecycle; the CCM/touchscreen manager attaches to that
  station and never creates a second interface. It deliberately uses
  development example DAC and commissioning data, so it is not a production
  image. It now exposes a
  commissioning/fabric/endpoint snapshot and a Matter-only status/reset panel;
  reset requires a three-second hold and clears both Matter's endpoint
  allocator and bridge metadata before the Matter fabric/Wi-Fi reset. Zigbee
  and application NVS remain outside that scope. Startup can repair split
  metadata left by older firmware only when no Matter fabric exists.
- The first exact-hardware Matter start exposed ESP-Matter v1.5's assumption
  that encrypted NVS always uses a legacy `nvs_keys` partition. The project
  uses HMAC-backed NVS instead. Pinned, reproducible ESP-Matter and CHIP
  compatibility patches now use ESP-IDF's registered security-scheme API
  without disabling encryption, changing the partition table, or writing
  eFuses on this board.
- After storage initialization succeeded, exact hardware exposed persisted
  APSTA mode from earlier firmware. Starting an unused SoftAP exhausted
  internal RAM and rebooted. The Matter profile now excludes SoftAP and the
  pinned CHIP station helper discards legacy AP/APSTA state; Matter continues
  to commission over BLE into Wi-Fi station mode.
- Station-only startup exposed a second internal-RAM limit in AES DMA setup.
  Dynamic Wi-Fi transmit buffers, one BLE commissioning link, and a smaller
  display DMA buffer allowed Matter to start, but exact hardware then aborted
  in Zigbee `mm_calloc`; image `8b45fea` is therefore rejected. The concurrent
  profile now also right-sizes Wi-Fi receive buffers, LVGL memory, Matter event
  logs, and protocol task stacks; starts passive Zigbee workers only after the
  Zigbee core; and fails worker allocation without aborting. The validation
  image embeds source revision `d44dca6`, is `0x24dc00` bytes, and has SHA-256
  `fb3a2d57ecb16ef25c2266ea5dbe5e6ca518b3519480e73dc95ea1f9dcce96fb`.
  Exact-hardware testing reached both protocol-ready markers, restored Zigbee
  state, completed two 60-second report cycles, and remained stable for 122
  seconds with a 21,484-byte minimum free heap and healthy watchdog. The
  reboot-loop gate is closed.
- Development image `d250448` securely imports the developer SSID/password from
  the ignored root `sdkconfig` into each ignored profile configuration. Release
  builds reject embedded credentials, and removing developer mode clears a
  previous generated import. Its application is `0x251b60` bytes with SHA-256
  `2c027d544b5da6c6fb26099c14b5e54b3943b7c66195c592858eb0dc2a145e30`.
  Exact-hardware validation automatically associated on 2.4 GHz, obtained IPv4
  and IPv6, advertised hostname `esp32c6`, started six Matter endpoints, and
  completed the first 60-second Matter report cycle without a reset. Minimum
  observed free heap was 11,556 bytes and the watchdog remained healthy. The
  current Zigbee storage reported factory-new before the final admission and
  reset tests.
- The dual-stack Zigbee plus HAP profile builds a bridge plus six stable-AID
  thermostat accessories. Its application is `0x1a3d00` bytes and leaves
  `0x35c300` bytes (67%) free. Runtime startup fails closed unless a valid,
  non-prohibited setup code and uppercase alphanumeric setup ID exist only in
  the ignored profile `sdkconfig`.
- Host tests cover six stable endpoint identities plus temperature, setpoint,
  deadband, HVAC-mode, fan-mode, endpoint, index, and null-output boundaries.
- Code and security review remediation now gates OTA acceptance on UI and
  protocol readiness, separates device-originated Matter reports from remote
  write authorization, clears transient Wi-Fi password buffers, and checks
  profile composition in CI. All three profiles build after these changes.
- The exact board joined the Zemismart M6 on channel 15, passing the Zigbee
  radio/network-admission check. Tuya did not create a subdevice, as expected
  without an authorized Tuya module; that product-compatibility issue does not
  block Phase 3. Native HAP is optional.
- On 2026-12-06, the exact board passed the complete native Matter exit suite
  directly with Apple Home. Apple exposed six independently controlled
  thermostats; writes remained zone-local; simulated reports reached all six;
  fabric, names, and endpoint identities survived reboot; the confirmed scoped
  reset removed the Matter fabric and Matter-managed Wi-Fi while preserving
  Zigbee channel-15 membership and unrelated settings; recommissioning passed;
  and the minimum 15-minute post-commission soak completed without reboot,
  watchdog, or allocation failure. The tested application was 2,436,384 bytes
  with SHA-256
  `e605af789dfcddc47e1c3116f9f4de27fb1f6c7a92b678f284d69b01c15b3e92`.
  Commissioning payloads and unsanitized logs remain local and uncommitted.
- Apple Home currently discovers two nearby temperature accessories while the
  Zemismart M6 is connected. They remain visible when the ESP32-C6 is powered
  off and cannot be paired individually, so they are not evidence for this
  firmware. Their investigation is closed as out of scope. The Phase 2 gate
  requires direct native Matter commissioning and must not depend on M6 Matter
  bridging.
- Tuya product `esp32c6-vrf` (PID `v8k4nfzy`) is defined in Developing state
  with 60 custom DPs. Its exported IDs, types, directions, ranges, scales, and
  enums are recorded in
  [the Tuya product design](TUYA_ZIGBEE_PRODUCT_DESIGN.md). The portal audit
  confirms an MCU SDK product with supported Tuya Zigbee modules and generated
  serial DP protocol, but no ESP32-C6 access hardware or Zigbee conversion
  editor. Module selection, hardware integration, authorization, panel
  behavior, and the required 60-function stability test remain open release
  gates, not dependencies of the Phase 3 protocol-neutral state core.
- Work is tracked through issue `#1` and focused issues `#2`–`#4` and `#7`; branch,
  verification, PR review, and merge requirements are defined in
  [the development workflow](DEVELOPMENT_WORKFLOW.md).

## Phase 3 — bounded multi-zone state core

Detailed execution contract: [Phase 3 zone-state-core plan](PHASE_3_ZONE_STATE_CORE_PLAN.md).

Status: **complete (2026-12-06)** — PR `#13` was merged as `d096ff3` after
passing host, repository, profile-composition, sanitizer, all-profile build,
code/security review, CI, and the repository owner's documented single-engineer
approval exception. Issues `#8`–`#12` are closed.

1. Implement `ZoneRegistry` for 64 discovered and eight enabled zones. This is
   historical Phase 3 evidence; the approved six-zone product decision is a
   Phase 6 migration that reduces the enabled capacity and rejects a seventh.
2. Persist stable `ZoneId`, names, rooms, capabilities, controller binding,
   and protocol endpoint/accessory assignments in encrypted NVS.
3. Implement immutable snapshots, freshness rules, requested-command state,
   a bounded command queue, per-zone coalescing, and fair scheduling.
4. Provide deterministic simulators for 0, 1, 6, 8, 9, and 64 CCM slots.

Gate: host tests prove identity stability, fair routing, offline retention,
capacity enforcement, and requested/confirmed separation.

Verification on 2026-12-06 passed the complete host scenario matrix,
repository preflight, shell checks, profile composition, and all three
firmware profile builds. The Matter, HAP, and probe applications use
2,436,384, 1,722,176, and 1,720,320 bytes respectively, leaving 54%, 67%, and
67% of their 5 MiB OTA slots. Detailed hashes and static D/IRAM margins are
recorded in the Phase 3 plan. No board flash or device-state operation was
performed. Review findings were resolved with regression coverage before
merge.

## Phase 4 — CCM discovery and mock integration

Detailed execution contract:
[Phase 4 CCM mock-integration plan](PHASE_4_CCM_MOCK_INTEGRATION_PLAN.md).

Status: **complete (2026-12-07)** — PR `#19` was merged as `a3e8be8` after
all software, simulator, sanitizer, resource-margin, code-review, and security
gates passed. Umbrella issue `#14` and focused issues `#15`–`#18` are closed.
Physical CCM interoperability remains a later hardware-validation gate and was
not represented by the simulator result.

1. Implement explicit, rate-limited local-subnet discovery plus manual fallback.
2. Implement bounded `/status.xml` parsing and read-only auto-detection for
   both the legacy `p00`–`p63` dialect and the pinned Midea CCM15 `a0`–`a63`
   dialect. Reject ambiguous or changed dialects.
3. Require two consistent reads before adding a new unit.
4. Implement the single serialized CCM worker and separate read/write mappings.
5. Exercise malformed XML, oversize/truncated data, delay, disconnect, bad
   enums, missing units, ambiguous completion, and reconnect behavior.
6. Provide a deterministic Python CCM simulator for both dialects, including
   sparse slots, complete-state writes, delayed readback, authentication
   failure, malformed responses, disconnects, and controller restart.

Gate: repeatable mock read/control/confirm cycles have no overlap, leak, unsafe
parsing, wrong-zone routing, or unbounded allocation.

## Phase 5 — production UI and setup

Detailed execution contract:
[Phase 5 production UI plan](PHASE_5_PRODUCTION_UI_PLAN.md).

Status: **closeout approved with overall-QA deferrals** on
`phase/5-production-ui`.

Design inputs are the authoritative [UI/UX design](UI_UX_DESIGN.md) and the
accepted [UI/UX implementation guide](UI_UX_DESIGN_GUIDE.md), including its
versioned wireframes and LVGL mapping. The resolved Phase 5 adaptations in
section 14 are superseded where they refer to an eight-zone product limit. The
authoritative limit is now six; the Phase 5 two-page layout remains unchanged.

1. Implement the profile-aware onboarding flows and Setup Hub.
2. Implement controller discovery, zone review, names, rooms, six-zone
   selection, missing-unit handling, and endpoint-change consequences.
3. Implement paged 2×2 dashboard, zone controls, pending/confirmed/stale/offline
   states, pairing screens, diagnostics, and AMOLED glance mode.
4. Connect UI actions only through typed queues and update only changed widgets.

Gate: every acceptance task in `UI_UX_DESIGN.md` and the accepted items in the
guide's review checklist pass with simulated faults, without blocking LVGL or
exhausting heap. Wireframes are regenerated after every accepted design delta.

Accepted closeout exception (2026-12-14): issue `#31` retains the dedicated
Wi-Fi connection-progress/failure/success screens, in-progress rollback, and
extended fault/persistence/soak matrix for overall QA. The implemented scan,
selection, masked password, Back, and Cancel path is part of Phase 5. Deferred
items remain open requirements and are not claimed as tested.

## Phase 6 — Zigbee and native ecosystem integration

Detailed execution contract:
[Phase 6 ecosystem/backend integration plan](PHASE_6_ECOSYSTEM_BACKEND_INTEGRATION_PLAN.md).

Status: **in progress** — umbrella issue `#32`, with focused issues `#33`–`#36`.

1. Migrate the implementation ceiling from eight enabled zones to six, reject
   a seventh atomically, and retain 64-slot discovery plus the existing
   historical 8/9/64 parser stress fixtures.
2. Route Zigbee endpoints 10–15 to stable zones and report confirmed state.
3. In `zigbee-matter`, expose a Matter aggregator and stable bridged thermostat
   endpoints after commissioning and BLE memory release.
4. In `zigbee-hap`, expose one stable bridged HAP accessory per zone after Wi-Fi
   and zone configuration.
5. Implement independent reset scopes and prohibit cross-profile OTA.
6. Validate CCM-backed integration against the deterministic Phase 4 emulator
   while physical CCM hardware is unavailable. No emulator result may be
   represented as live ELVCCI-015 interoperability.
7. Build the optional `electra-cloud` backend against the production Electra
   Smart service, but initiate authentication only during an explicit,
   attended manual test. The target account is expected to discover three AC
   units; phone number, OTP, token, SID, and unsanitized responses remain local
   and must never enter source control, CI, or ordinary logs.

Gate: six zones remain independently controllable through the selected native
ecosystem and Zemismart while local UI and confirmed backend state converge.
The CCM build passes the full deterministic-emulator suite without being
misrepresented as physical CCM validation. After a deliberate attended login,
the Electra build discovers the expected three production-account AC units and
proves stable, non-crossing identity and read-only status without exposing
credentials or private payloads. Physical CCM interoperability remains Phase 7.

## Phase 7 — live CCM validation

1. Capture sanitized live status vectors and establish occupied-slot sentinels.
2. Validate each status nibble and command code against the ELVCCI-015.
3. Validate discovery, DHCP changes, six-zone control, offline/return behavior,
   timing, rate limits, and recovery from CCM restart.
4. Freeze protocol maps as tests and update only evidence-backed documentation.

Gate: all six installed units are discovered automatically and survive mixed
local/remote control without wrong-zone commands or optimistic reporting.

## Phase 8 — release hardening

1. Define signed HTTPS OTA transport and exercise valid, invalid, interrupted,
   rollback, and version-policy cases.
2. Run parser fuzzing, malformed-input, credential-redaction, dependency, and
   protocol reset tests.
3. Run a 72-hour six-zone mixed-load soak with radio and network fault
   injection while monitoring heap, stack, watchdog, and task progress.
4. Complete field commissioning, recovery, compatibility, and diagnostics docs.
5. Keep Secure Boot/full flash encryption deferred until the production key and
   recovery requirements in `SECURITY_HARDENING_TODO.md` are approved.

Gate: canonical DDD acceptance criteria pass and every residual risk has an
owner, severity, evidence, and disposition.
