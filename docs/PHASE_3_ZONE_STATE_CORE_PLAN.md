# Phase 3 — bounded multi-zone state core plan

Status: **complete (2026-12-06)** — PR `#13` merged as `d096ff3`

Tracking: umbrella issue `#8`; command scheduler `#9`; deterministic
simulation/resource verification `#10`; zone registry/snapshots `#11`; and
encrypted persistence `#12`.

## 1. Objective and boundaries

Phase 3 creates the protocol-neutral state core for up to 64 discovered CCM
slots and eight enabled zones. This records the original Phase 3 implementation
and verification baseline. The later product decision limits release images to
six enabled zones; Phase 6 must reduce the capacity and reject a seventh while
retaining the historical 8/9/64 fixtures as parser stress tests.
confirmed-versus-requested state, bounded command handling, freshness, and
deterministic simulation before any real CCM network traffic is introduced.

This phase does not implement CCM discovery or HTTP/XML parsing, production UI,
or final Zigbee, Matter, or HAP routing. Those remain Phases 4 through 6. No
flash, NVS erase, commissioning reset, or eFuse operation is required for the
Phase 3 software gate.

## 2. Repository workflow

1. Obtain non-author approval and merge Phase 2 PR `#5` into `main`.
2. Update local `main` with a fast-forward-only pull and rerun repository and
   host checks.
3. Open one Phase 3 umbrella issue and focused issues for the registry,
   command scheduler, persistence, and simulation/resource verification.
4. Create `phase/3-zone-state-core` from the updated `main`; never branch from
   the unmerged Phase 2 branch.
5. Open a draft PR early and keep implementation in small, independently
   testable commits.

## 3. Component and public contracts

Create a host-testable `components/zone_core/` component with fixed-capacity
storage and no dependency on LVGL, Wi-Fi, CCM HTTP, Zigbee, Matter, or HAP
types. The component contains zone types, the registry, the HVAC command
queue, persistence contracts, and deterministic simulation support.

The initial public contract is:

```cpp
constexpr size_t kMaxDiscoveredZones = 64;
constexpr size_t kMaxEnabledZones = 8;

using ZoneId = uint64_t;

struct ZoneConfiguration;
struct ConfirmedZoneState;
struct RequestedZoneState;
struct ZoneSnapshot;
struct HvacCommand;
struct CommandResult;
struct FreshnessPolicy;
```

`ZoneId` is opaque, stable, nonzero, and generated when a CCM slot is first
accepted. Tests inject a deterministic generator; firmware uses the platform
random source. Consumers receive immutable value snapshots. Full-inventory
and enabled-zone enumeration write into caller-provided bounded buffers rather
than allocating unbounded containers or placing a large 64-zone object on a
task stack.

## 4. Zone registry

`ZoneRegistry` shall:

- store at most 64 discovered slots and reject a sixty-fifth without altering
  existing state;
- original Phase 3 behavior: enable at most eight zones and reject a ninth
  atomically; superseded product behavior: enable six and reject a seventh;
- index stable identities by controller binding and CCM slot;
- retain configured but missing zones as offline until explicit removal;
- restore the same identity when a missing slot returns on the same CCM;
- treat a DHCP address change as transport metadata, not a new controller;
- require explicit review/remapping when the physical CCM identity changes;
- store fixed-size validated names, rooms, capability masks, favorite state,
  and protocol endpoint/accessory assignments; and
- maintain monotonic configuration and confirmed-state versions.

The registry exposes per-zone snapshots and an enabled-zone snapshot capped at
eight entries. Inventory enumeration is paged or caller-buffered and capped at
64 entries.

## 5. Confirmed, requested, and freshness state

Confirmed CCM state and pending requested state are separate structures. A
request never modifies confirmed power, mode, fan, setpoint, or temperature.
Only a later simulated or real CCM readback can confirm it.

Requested state records the command sequence, origin, field mask, values,
deadline, and result. A mismatch before the deadline remains pending; timeout,
explicit failure, or supersession updates only the request result. Confirmed
state remains unchanged.

Freshness uses an injectable monotonic clock and `FreshnessPolicy`. A valid
read records `last_success_us`, clears the last error, and increments the
confirmed version. Crossing the stale threshold marks the snapshot stale;
crossing the offline threshold marks it offline. Errors never overwrite the
last confirmed values.

## 6. Bounded fair command scheduler

Use one pending aggregate bucket per enabled zone, for a maximum of eight
active buckets. Submissions validate the zone, enabled state, capabilities,
temperatures, setpoint deadband, modes, fans, and deadline before admission.

Commands carry a monotonic sequence number and origin (`Ui`, `Zigbee`,
`Matter`, `Hap`, or internal test/automation). New values coalesce only
overlapping fields for the same zone; unrelated pending fields remain. The
superseded field receives an explicit bounded result.

Dequeue uses round-robin scheduling across zones. Continuous traffic for one
zone cannot starve another. Completion, rejection, supersession, timeout, and
failure are retained in a fixed-size result ledger with a documented eviction
policy.

## 7. Encrypted NVS persistence

Persist configuration and stable assignments, not volatile confirmed state or
pending commands. The persisted schema contains:

- controller binding and transport-independent controller identity;
- zone IDs and CCM indexes;
- names, rooms, capabilities, and enabled selection;
- favorite zone; and
- Zigbee endpoint, Matter endpoint, and HAP accessory assignments.

Use a versioned, length-checked record with generation number and CRC. Store
two A/B generations so an interrupted write can recover the newest valid
record. Restore validates every count, enum, string boundary, ID, CCM index,
and assignment before applying the record atomically. An unknown schema or two
invalid generations fails safely without erasing the source data.

Firmware storage uses the existing encrypted/HMAC-backed application NVS.
Host tests use an in-memory fake implementing the same storage interface. CRC
detects corruption but is not treated as a substitute for NVS encryption or
authentication.

## 8. Deterministic simulation and tests

Provide injected clocks, ID generation, controller identity, confirmed CCM
updates, and persistence faults. Required scenarios are 0, 1, 6, 8, 9, and 64
discovered slots, plus rejection of a sixty-fifth.

Host tests must prove:

- zero-zone startup and the target six-zone configuration;
- historical evidence accepts eight and rejects a ninth; the Phase 6 migration
  must add release-contract coverage accepting six and rejecting a seventh;
- 64 discovered zones are retained and a sixty-fifth is rejected safely;
- identity and protocol assignments survive save/load and simulated reboot;
- DHCP changes do not alter identity;
- missing zones retain configuration and recover their identity on return;
- a different CCM requires explicit remapping;
- requested values never appear as confirmed before matching readback;
- mismatch, timeout, failure, and supersession do not corrupt confirmed state;
- field-level coalescing behaves deterministically;
- round-robin routing prevents starvation under sustained single-zone load;
- truncated, corrupt, interrupted, and unknown-version persistence records
  fail safely; and
- concurrent snapshot and command access remains within fixed resource bounds.

## 9. Commit and verification sequence

Use the following independently reviewable commit sequence:

1. `feat: define bounded zone state contracts`
2. `feat: add stable multi-zone registry`
3. `feat: add fair coalescing HVAC command queue`
4. `feat: persist zone configuration in encrypted NVS`
5. `test: add deterministic multi-zone scenarios`
6. `docs: record phase 3 verification evidence`

Before every push, inspect status, staged files, and the staged diff. Run host
tests, profile-composition and shell-syntax checks, repository preflight, and
all affected firmware profile builds. Record application, IRAM, DRAM, and OTA
partition margins. Never stage local SDKs, generated builds, `sdkconfig`, Wi-Fi
credentials, Matter or HAP setup data, captures, or flash dumps.

## 10. Verification evidence

Verification was run on 2026-12-06 with ESP-IDF 5.5.6, ESP-Matter 1.5,
ESP HomeKit SDK 1.2.0, and the ESP32-C6 target. No firmware was flashed and no
NVS, commissioning, or eFuse state was changed.

`scripts/test-host.sh` passes the type, registry, command queue, persistence,
profile-composition, simulated-zone, and deterministic scenario suites. The
scenario suite covers 0, 1, 6, 8, 9, and 64 discovered zones; rejection of a
sixty-fifth slot and ninth enabled zone; six-zone concurrent snapshot/command
traffic; DHCP-stable identity; missing/return identity; explicit CCM remap;
and scheduler fairness while a busy zone is continuously replenished.
Persistence tests cover normal six-zone reboot, volatile-state exclusion,
newest-generation corruption fallback, interrupted writes, truncation,
unknown future schemas, and atomic restore failure.

Shell syntax, repository secret/artifact preflight, staged-diff checks, and
all three firmware profiles pass. Each application uses a 5 MiB OTA slot:

| Profile | Binary bytes | SHA-256 | OTA free | Static D/IRAM used | Static D/IRAM free | Flash used |
| --- | ---: | --- | ---: | ---: | ---: | ---: |
| `zigbee-matter` | 2,436,384 | `61bf937e1eca2b787e9b10d38c22bd8472feb773cceec052eaa3e641ccfc0467` | 2,806,496 (54%) | 289,652 | 162,460 | 2,264,744 |
| `zigbee-hap` | 1,722,176 | `ae094a42ae86ac5382dcc2e4d39e79d273613ba6fc23acfd582383fa2c8e0085` | 3,520,704 (67%) | 222,504 | 229,608 | 1,570,354 |
| `zigbee-probe` | 1,720,320 | `dfb2c0818e7dfc68a453ba8a67e764ac4046be0c38233a8834dbc236266f9039` | 3,522,560 (67%) | 220,774 | 231,338 | 1,569,922 |

The Matter profile was additionally rebuilt from an empty ignored
`managed_components/` cache. ESP-IDF first discovers the external CHIP
manifests and requests a configure rerun; a second invocation completes the
clean build. Generated SDKs, caches, build directories, local Wi-Fi defaults,
and binaries remain ignored and are not PR artifacts.

Code and security review identified and resolved seven issues before push:
the queue now releases an in-flight bucket when its final dispatched field
expires; queued work is rejected rather than dispatched if its zone is removed
or disabled before dequeue; and the persistence workspace is serialized across
save/load calls. NVS namespace validation now performs a bounded terminator
check. Disabling a favorite clears the favorite invariant; dispatched fields
retain independent deadlines; dequeue revalidates the effective deadband after
expiry; and completion requires the exact dispatch sequence so a late callback
cannot complete newer work. AddressSanitizer and UndefinedBehaviorSanitizer
runs of the scenario and persistence suites pass. The final profile builds
above include these fixes.

## 11. Exit gate

Phase 3 is complete only when:

- capacity enforcement, stable identity, persistence recovery, freshness,
  requested/confirmed separation, coalescing, and fair routing pass host tests;
- offline and missing zones retain their configuration;
- corrupt persistence fails safely and cannot partially replace live state;
- all three firmware profiles compile with acceptable flash and RAM margins;
- code and security review has no unresolved findings;
- documentation matches the implemented contracts and recorded evidence;
- committed content passes repository secret/artifact preflight; and
- the Phase 3 PR receives non-author approval before merge.
