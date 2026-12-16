# Phase 6 — six-zone ecosystem and backend integration

Status: **in progress**

Tracking: umbrella issue `#32`; six-zone contract `#33`; CCM-backed protocol
routing `#34`; optional Electra Smart backend `#35`; review and closeout `#36`.
Electra optimization is split into persistent HTTPS `#38`, latency evidence
`#39`, adaptive readback `#40`, and per-zone pending UI `#41`, governed by
`ELECTRA_COMMAND_OPTIMIZATION_WORKFLOW.md`.

## 1. Outcome and boundaries

Phase 6 replaces the remaining Phase 2 simulated protocol path with the shared
Phase 3 zone-state and Phase 4 backend contracts. Zigbee, Matter, HAP, and the
touchscreen submit typed commands and consume confirmed snapshots. The release
product exposes at most six zones while retaining all 64 discoverable CCM
slots.

A physical CCM is unavailable. CCM implementation and automated acceptance use
the deterministic Phase 4 emulator; live ELVCCI-015 compatibility remains the
Phase 7 gate. Electra Smart is a build-time-exclusive alternative backend. It
may use the production service only during explicit, attended manual login.

Tuya module interoperability remains issue `#7`, optional native HAP hardware
validation remains issue `#4`, and deferred Wi-Fi transaction QA remains issue
`#31`. None is silently treated as passing Phase 6 evidence.

## 2. Invariants

- Discover at most 64 physical slots and enable at most six zones.
- Preserve stable `ZoneId` and persisted Zigbee, Matter, and HAP assignments.
- Protocol and UI callbacks perform no backend network I/O.
- Requested state is never reported as confirmed before backend readback.
- Exactly one backend worker is compiled and owns its transport.
- CCM and Electra implementations cannot coexist in one image.
- Reset scopes do not erase unrelated ecosystem, backend, or zone state.
- No Wi-Fi credential, Matter/HAP setup code, Electra phone number, OTP, IMEI,
  token, SID, device ID, or unsanitized payload enters source control or logs.

## 3. Delivery slices

### 6A — six-zone contract and migration

Reduce the enabled capacity to six across the registry, queue, UI model,
persistence validation, tests, endpoint ranges, and documentation. Continue to
exercise 8/9/64 discovered-slot fixtures. A stored configuration with more than
six enabled zones must fail safely with an actionable migration result; it must
not silently discard or remap a zone.

Gate: six zones enable successfully, a seventh is rejected atomically, and all
existing six-zone identities survive save/load.

### 6B — shared protocol routing

Introduce the runtime composition that owns `ZoneRegistry`,
`HvacCommandQueue`, the selected backend worker, and immutable snapshots.
Replace direct `SimulatedZoneStore` mutation in Zigbee, Matter, HAP, and UI
callbacks with typed commands. Persist endpoint/accessory assignments and
publish reports only from confirmed snapshots.

Gate: every transport controls each of six zones independently; delayed,
rejected, and mismatched backend results never become confirmed state.

### 6C — CCM emulator integration

Run discovery, two-read inventory reconciliation, commands, confirmation,
missing/return, controller restart, malformed response, delay, disconnect, and
ambiguous completion through the deterministic CCM emulator. Preserve the
emulator as the CI backend and clearly label all evidence as non-physical.

Gate: the complete emulator matrix passes without overlapping CCM requests,
wrong-zone writes, optimistic reports, unbounded allocation, or identity loss.

### 6D — optional Electra Smart backend

Implement the plan in `ELECTRA_SMART_SUPPORT_PLAN.md` using verified TLS,
bounded JSON, explicit deadlines, one serialized worker, encrypted minimum
credential storage, and redacted diagnostics. Host/CI tests use sanitized
fixtures or an injected transport.

Live validation starts only after manual opt-in with the owner present. The
production account is expected to enumerate three distinct AC units. Begin
read-only; enable commands only after identity and telemetry mapping pass.

Gate: the three expected devices have stable non-crossing identities, telemetry
remains bounded and fresh, and no account data appears in artifacts or logs.

Progress (2026-12-14): E1 build isolation and the E2-E4 implementation slices
are present. A clean `zigbee-probe / electra-cloud` build excludes CCM and
includes the verified-HTTPS C++ client, attended phone/SMS provisioning,
encrypted credential persistence, A/C discovery/selection, telemetry polling,
and confirmed power/mode/fan/setpoint writes. Software gates pass; owner-
attended production-account validation and the E5 coexistence soak remain
required before Electra support is declared complete.

The command-latency and pending-UI follow-up uses issues `#38`--`#41`. Transport
reuse and measurement precede any polling-cadence change; UI responsiveness may
proceed in parallel but must preserve the final confirmed-state contract.

### 6E — review and exact-board closeout

Run host and sanitizer tests, profile composition, repository/secret checks,
all affected firmware builds, code review, and security review. Verify the
rollback image and eFuse state before any flash. Flash only a reviewed image,
then exercise six-zone independence, reboot persistence, scoped resets,
network/backend loss, and coexistence soak while recording sanitized resource
evidence.

Gate: no reboot loop, watchdog, allocation failure, progressive heap loss,
cross-zone action, reset-scope violation, or secret exposure.

## 4. Commit and pull-request workflow

Use small independently testable commits for documentation, six-zone capacity,
runtime composition, protocol adapters, CCM emulator integration, Electra
backend slices, and verification evidence. Push the branch and open a draft PR
after the first tested slice. Every push follows `DEVELOPMENT_WORKFLOW.md`.

The PR remains open while required software gates fail. Physical CCM evidence
is not required to close Phase 6 because it belongs to Phase 7, but the
limitation must remain visible. Electra live testing cannot be automated and
requires the owner's explicit attended login at the E2/E3 gate.

## 5. Exit criteria

- Six is enforced as the product capacity and a seventh is rejected safely.
- Six stable zones route independently through Zigbee and the selected native
  ecosystem using shared confirmed state.
- CCM emulator integration passes the complete fault/convergence matrix.
- The Electra backend either passes its attended three-device gates or remains
  an explicitly incomplete optional slice that is not shipped.
- All builds, reviews, security checks, rollback checks, and exact-board tests
  required for the selected shipping composition pass.
- Issues and documentation separate emulator, production-cloud, and physical
  hardware evidence without overstating compatibility.
