# Phase 5 — production UI and setup

Status: **closeout approved on `phase/5-production-ui`; deferred QA recorded**

Tracking: umbrella issue `#22`; UI model `#24`; production shell `#25`;
onboarding `#27`; CCM/zone setup `#29`; pairing/recovery `#23`; AMOLED/hardware
UX `#28`; verification and closeout `#26`.

## 1. Outcome and boundary

Phase 5 replaces the development status overlays with a production touchscreen
experience for normal control, onboarding, setup, pairing status, diagnostics,
and scoped recovery. It consumes the Phase 3 zone-state contract and the Phase
4 CCM discovery/worker boundaries without duplicating their state machines.

The screen composition, visual system, navigation, and interaction baseline is
the detailed [UI/UX design guide](UI_UX_DESIGN_GUIDE.md) together with its
versioned [`ui/` wireframes](ui/README.md). The behavioral safety contract is
defined by [UI_UX_DESIGN.md](UI_UX_DESIGN.md) and the canonical DDD. Where the
wireframes conflict with a hard product invariant, Phase 5 adapts the
wireframe explicitly instead of inventing a different visual design.

Phase 5 does not claim physical CCM compatibility, Tuya product conversion,
native ecosystem completion, or release hardening. Those remain later phase
gates. Firmware flashing and hardware acceptance occur only after software,
security, rollback, and image checks pass and are recorded separately.

Closeout decision (2026-12-14): the product owner accepted the implemented
Wi-Fi scan, selection, password, Back, and Cancel flow and deferred the remaining
connection-transaction screens and extended Wi-Fi fault/persistence matrix to
overall QA. The deferral is recorded in `PHASE_5_VALIDATION.md` and issue `#31`;
the deferred items are not represented as passing Phase 5 evidence.

## 2. Accepted design decisions

The open deltas in section 14 of the proposed guide are resolved for Phase 5:

1. The guide and wireframes use **six enabled zones** and 64 discoverable slots.
   Six zones occupy two pages of the existing four-card layout. Earlier
   eight-zone Phase 5 evidence is historical; Phase 6 migrates the persisted
   product ceiling and rejects a seventh selection.
2. Adopt Active → Dim at 30 seconds → Off at 60 seconds, with user-adjustable
   timing. Off ships only if target-hardware testing proves that CST92xx remains
   powered and reliably wakes the panel; otherwise the reviewed safety fallback
   is Dim without changing the rest of the wireframe implementation.
3. Adopt the guide's wake rule: the first touch is always consumed; an Off
   interval under five minutes returns to the previous screen and a longer
   interval returns Home.
4. Adopt the visible `Setup · Hold 2 s` control from the wireframes.
5. Adopt the supplied darkened sunset wallpaper on the screens shown in the
   wireframes, with the Display toggle. It must pass image-size, decode-memory,
   contrast, and AMOLED-retention gates; setup/pairing screens remain black.
6. Adopt the 0.6-second Idle long press to open the displayed zone, while
   retaining its visible navigation alternative.

Version 1 is English and Celsius, with strings isolated for later localization.
Fahrenheit, Hebrew/RTL, and all-zone commands remain backlog work because the
wireframes do not fully specify their state and validation behavior.

## 3. Architecture and invariants

### 3.1 UI domain boundary

Add a host-buildable `ui_core` component containing:

- a fixed-capacity immutable `UiModel` snapshot;
- profile, screen, setup, subsystem, zone-presentation, and fault states;
- typed `UiAction` values with no credentials or arbitrary pointers;
- a bounded FIFO action queue with explicit full/empty results;
- pure model derivation and change-mask functions used by the LVGL presenter.

The model owns no LVGL object, task, network client, NVS handle, or protocol
stack object. Strings use fixed-capacity arrays. The steady-state model/action
path performs no dynamic allocation.

### 3.2 Runtime ownership

- LVGL callbacks enqueue typed actions and return immediately.
- A controller task is the sole consumer and routes actions to existing typed
  zone, Wi-Fi, CCM, Zigbee, Matter, HAP, and recovery boundaries.
- Protocol callbacks publish bounded snapshots; they never touch LVGL.
- The presenter runs only under the existing LVGL lock and updates widgets only
  when the relevant model change bit is set.
- Screen trees are created once per retained screen and reused. Navigation does
  not rebuild unrelated protocol widgets.
- Wi-Fi passwords and commissioning codes never enter `UiModel`, diagnostics,
  telemetry, logs, screenshots, or host fixtures.

### 3.3 Fixed bounds

- 64 discoverable zones and six enabled zones;
- four dashboard cards per page and two pages maximum;
- eight CCM candidates and bounded Wi-Fi results matching their existing
  subsystem limits;
- 16 queued UI actions, with queue-full feedback instead of silent loss;
- 32-byte zone/room labels and bounded user-visible fault text selected from
  identifiers rather than copied arbitrary backend strings;
- 48 × 48 pixel minimum primary targets;
- no timer faster than 100 ms for UI state reconciliation and no full-screen
  fixed-period redraw.

## 4. Delivery slices

### 5A — UI model and typed action boundary

Implement `ui_core`, host tests, action validation, bounded queue behavior,
zone presentation derivation, page bounds, pending/confirmed distinction, and
field-level model change masks.

Gate: host tests cover 0, 1, 4, and 6 enabled zones; reject a seventh; preserve
zone identity; distinguish waiting, confirmed, sending, timeout, stale,
offline, and missing; prove queue ordering/capacity and sanitizer cleanliness.

### 5B — production shell and zone dashboard

Replace the development status list with the reusable black production shell,
visible `Hold for Setup` status area, 2 × 2 zone dashboard, paging, connectivity
summary, and zone detail screen. Retain the last confirmed value while a
request is pending and provide visible Previous/Next/Back controls.

Gate: every primary target is at least 48 × 48 px; six zones occupy two stable
pages; page and zone actions are typed; unavailable controls are disabled; no
touch callback performs subsystem I/O.

### 5C — profile-aware onboarding and Setup Hub

Implement restart-resumable setup progress, Matter and HAP profile-specific
steps, Network, CCM & Zones, Zigbee, Matter/HAP, Display, Device, Diagnostics,
and Recovery cards. The compiled profile/backend are displayed and cannot be
changed on screen.

Gate: Matter and HAP paths can be traversed without serial input using injected
snapshots; deferring an unavailable subsystem leads to the dashboard with an
actionable banner; reboot resumes at a safe step.

Implementation status (2026-12-07): complete in software on PR `#30`. The
Home Setup target uses a measured two-second hold; the eight-card Setup Hub and
all subsystem routes are navigable; Matter and HAP use different ordered setup
paths; and a versioned, checksummed, profile-bound NVS record resumes only
non-secret progress. Invalid, corrupt, or cross-profile records restart at the
Welcome step. Deferral returns to Home with an actionable setup banner. Host
tests cover Matter/HAP ordering, interrupted resume, completion, corruption,
and profile mismatch. Physical touchscreen traversal remains part of the final
Phase 5 hardware matrix and is not claimed by this software gate.

### 5D — CCM discovery and zone configuration UI

Present the Phase 4 explicit discovery contract: saved endpoint first, bounded
read-only scan only after user action, cancel/manual entry, candidate
confirmation, two-pass inventory, names/rooms, missing zones, and up to six
enabled selections. Never expose authenticated URLs or raw protocol records.

Gate: 0/1/6/8/9/64-unit discovery simulations, malformed responses, cancellation,
controller change, missing/return, and seventh-zone rejection have deterministic
screens and safe next actions.

Implementation status (2026-12-07): complete for the simulator-backed product
flow. The retained HVAC screen requires an explicit user scan, presents both
bounded inventory passes, permits cancellation and manual-candidate selection,
requires controller confirmation, reports detected/online/enabled/missing
counts, and states the six-zone limit. The Phase 4 host matrix remains the
authoritative evidence for 0/1/6/8/9/64 discovery inventories and malformed
input. Its eight/ninth enabled-zone behavior is historical and must be replaced
by six/seventh capacity tests before Phase 6 closes. A physical
CCM endpoint is deliberately not claimed by this phase.

### 5E — pairing, diagnostics, and scoped recovery

Integrate existing Zigbee/Matter/Wi-Fi probe snapshots and HAP state into full
screens. Add sanitized diagnostics and consequence screens with 3-second holds
for scoped destructive actions and 5 seconds for full reset. Reset actions
remain independently routed and never broaden their erase scope.

Gate: every status includes text; setup codes disappear after commissioning;
diagnostics contain no secret; interrupted pairing is recoverable; scoped-reset
tests prove unrelated state is preserved.

Implementation status (2026-12-07): complete. Wi-Fi scan and Zigbee steering
are routed from typed controller-task actions; Matter/HAP status stays owned by
the compiled protocol profile. Diagnostics expose only bounded health and
state summaries and explicitly omit SSID, IP, PAN, controller URL, raw payload,
credentials, and setup codes. Wi-Fi, Matter, and Zigbee resets require measured
three-second holds and call only their existing scoped APIs. Full reset is
visible but disabled because no coordinated all-owner erase contract exists;
the UI directs users to scoped recovery instead of silently broadening erase
scope.

### 5F — AMOLED behavior, accessibility, and hardware validation

Implement configurable active-to-dim timing, glance view, favorite zone, pixel
shift, wake-touch consumption, contrast tokens, and changed-widget rendering.
Run the acceptance matrix on the Waveshare display for both firmware profiles.

Gate: dim at the configured timeout; first wake touch activates nothing; pixel
shift is observed; required contrast and touch sizes pass; no watchdog,
allocation failure, input lag, or unsafe heap/stack regression occurs.

Implementation status (2026-12-07): software complete, target evidence tracked
in [the Phase 5 validation record](PHASE_5_VALIDATION.md). Active mode enters a
10% brightness glance screen after 30 seconds; a short first touch is consumed
and returns to the previous screen; a deliberate 0.6-second hold opens the
favorite zone. Glance content shifts by ±2 pixels each minute. Brightness,
wallpaper state, favorite-zone selection, and a glance preview use typed
actions. The second idle threshold now sends the AMOLED Display Off command at
60 seconds while leaving the CST9217 interrupt path powered. A touch from Off
turns the panel on and is always consumed; unlike Dim, holding that wake touch
cannot open a zone. Shipping remains gated on the target test in the Phase 5
validation record; Dim remains the fallback if that test fails.

### 5G — review and closeout

Run repository, host, simulator, sanitizer, shell, profile-composition, and all
profile builds. Record image hashes, app/IRAM/DRAM margins, runtime heap/stack,
screenshots, reset effects, and residual hardware-only risks. Complete code and
security review before marking the PR ready.

## 5. Security and privacy review focus

- password/setup-code lifetime, masking, zeroization, and screenshot/log paths;
- typed-action validation and queue exhaustion behavior;
- no direct network/radio/storage work on LVGL callbacks;
- bounded scan lists, labels, diagnostics, and backend-originated text;
- scoped reset routing, hold completion, cancellation, and repeated-event races;
- stale callbacks, screen destruction, timer lifetime, and LVGL lock ownership;
- controller address validation and redaction;
- no second Wi-Fi station/interface in the Matter profile.

## 6. Verification strategy

Every slice receives host tests for pure state logic and fault transitions.
ASan/UBSan covers all host-buildable code. Firmware builds cover
`zigbee-matter`, `zigbee-hap`, and `zigbee-probe`. Hardware work uses the
verified rollback image and read-only eFuse/security preflight before flashing.

The hardware acceptance record must distinguish direct observation from mock
evidence. A screenshot is evidence of layout only, not protocol or reset
correctness. Serial captures remain local and sanitized summaries alone enter
the public repository.

## 7. Git and review workflow

Use an umbrella issue plus focused issues for 5A through 5G. Work remains on
`phase/5-production-ui`; open a draft PR after this plan and the first green
5A commit. Each push requires staged-diff inspection, repository preflight,
host tests, shell checks, profile composition, and affected firmware builds.
Review findings are fixed in additive commits. The repository owner's approved
single-engineer review exception may be recorded when formal self-approval is
unavailable.

## 8. Exit criteria

Phase 5 is complete only when the accepted UI flows work on the target display
for the Matter and HAP profiles; all authoritative UX acceptance tasks pass;
requested state never appears confirmed before readback; setup and recovery
need no serial console; all lists and queues remain bounded; secret handling
and reset scopes pass review; resource and soak evidence is acceptable; CI and
all profile builds are green; and the reviewed PR is merged.

Passing Phase 5 does not close the later physical CCM, Tuya module, native
ecosystem, OTA, production-key, or release-soak gates.
