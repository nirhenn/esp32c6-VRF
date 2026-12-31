# Electra command optimization workflow

Status: **persistent HTTPS and the bounded benchmark runner are implemented;
the final 30-command and recovery evidence remains open**

Tracking: parent `#35`; persistent HTTPS session `#38`; latency benchmark
`#39`; adaptive confirmation polling `#40`; per-zone pending UI `#41`.

## 1. Goal and safety boundary

Reduce perceived and measured Electra command latency while preserving the
confirmed-state model. Cloud acceptance is not proof that the A/C acted. No
optimization may introduce a blind command retry, optimistic confirmation,
cross-zone write, credential exposure, or rapid compressor power cycling.

The initial exact-hardware sample measured approximately 100 ms from UI
injection to worker pickup, 1.3 seconds for cloud acceptance, and 7.1--7.3
seconds to authoritative confirmation. This makes transport reuse and
post-command readback the primary research targets. UI work addresses perceived
responsiveness independently of network latency.

## 2. Dependency and delivery order

```text
#39-A measurement contract + repeatable baseline
                  |
                  v
#38 persistent HTTPS session -----> #39-B candidate comparison
                                              |
                                              v
                                  decision gate for #40

#41 per-zone pending UI runs in parallel, then rebases on the final
command-state contract before merge.
```

The Phase 6 draft PR `#37` remains the integration PR. Each issue uses a
focused branch from the latest `codex/phase-6-ecosystem-integration` and a
small PR targeting that Phase 6 branch. After review, the focused PR is merged
into the Phase 6 branch and `#37` receives the combined regression evidence.

## 3. Stage workflow

### Stage A — freeze the measurement contract (`#39-A`)

1. Define monotonic timestamps and result classifications before changing the
   transport or polling schedule.
2. Keep the development runner compile-time disabled in release builds and
   guarded by a persisted one-shot run ID.
3. Select exactly one unique zone through ignored local configuration; do not
   log or commit its name or cloud identifier.
4. Record queue pickup, token validation, command acknowledgement, every
   telemetry request, total confirmation, request/reconnect counts, heap
   minimum, largest block, stack reserve, reset reason, and watchdog state.
5. Capture a repeatable baseline. Prefer mode, fan, and setpoint commands;
   limit power changes and enforce owner-approved compressor-safe dwell time.

Gate: the same test produces a secret-free summary, cannot replay after reset,
and distinguishes local, TLS/network, cloud-acceptance, and telemetry-settle
time.

#### Frozen Stage A measurement contract

The development image reports the fixed strategy label
`production_persistent_https_fixed_5s_readback`. It measures the production
policy compiled into the image and does not expose a user-selectable transport
or polling strategy. D2 deliberately retains the existing single readback five
seconds after cloud acknowledgement.

Each command sample contains monotonic action-enqueue, worker-dequeue,
command-start, cloud-acknowledgement, and completion timestamps. It also
contains wall-clock validation duration; HTTPS clock-check, client-init,
open/DNS/TCP/TLS, write, response-header, body-read, and total durations for
the command and readback; exact request, connection, reuse, reconnect,
local/precondition-failure, transport-failure, and HTTP-response-rejection
counters; result classification; heap/stack minima; reset reason; and watchdog
state. Reconnect remains recovery behavior, never an automatic write replay.

The default attended run contains 30 alternating fan and setpoint writes. Each
field is returned to its original value by the next command. The matrix never
turns a unit on, stops immediately after an error or indeterminate outcome, and
does not send an inverse field command after that stop. If the unit was already
running when the test began, the runner sends exactly one final Power Off
request; if it began off, it sends no redundant power write. The persisted run
ID is claimed before any HVAC write, and an equal or newer stored ID consumes
an older image's configured run.

Before claiming that run ID, the runner requires one unique exact-name target
whose per-device telemetry is selected, online, not updating, and no older than
75 seconds. It revalidates the stable cloud identity immediately before the
claim. Queued commands carry that identity instead of trusting a mutable array
index, and each result must match the exact injected action timestamp. The
one-shot guard is available only with encrypted, HMAC-protected NVS.

Local arming values (`APP_RELEASE_BUILD=n`, `APP_ELECTRA_E2E_TEST=y`, a new
`APP_ELECTRA_E2E_RUN_ID`, and the unique target name) belong only in ignored
local `sdkconfig`. Raw logs remain local. Repository evidence contains only
sanitized timings, counters, outcomes, and resource values.

### Stage B — reuse the worker-owned HTTPS session (`#38`)

Implementation status: the serialized Electra worker owns one persistent HTTPS
client behind a host-testable lifecycle seam. Complete server-approved
responses may reuse it. Server close, incomplete/rejected response,
transport/TLS failure, account reset, cancellation, and worker shutdown destroy
the handle. The next request creates a new handle; failed requests are never
replayed. Diagnostics contain only monotonic durations, booleans, and counters.
Hardware comparison and recovery evidence are still required before closing
`#38`.

1. Keep one client handle inside the serialized Electra worker.
2. Reuse it only after a complete request and only while the server permits a
   persistent connection.
3. Recreate it after server close, transport/TLS error, Wi-Fi loss, account
   reset, or worker shutdown.
4. Preserve certificate validation, synchronized-time requirement, response
   bounds, payload clearing, and existing failure semantics.
5. Exercise reuse and forced-reconnect paths with injected transport tests
   before production-cloud traffic.

Gate: no concurrent handle use, leak, stale response reuse, automatic HVAC
write retry, or secret-bearing diagnostic. Repository, host, profile build,
security, and exact-hardware stability checks pass.

### Stage C — compare and decide (`#39-B`)

Run the same command mix and conditions against the baseline and persistent
session candidate. Report sample count, median, p90, maximum, failures,
indeterminate outcomes, HTTP requests, reconnects, and resource minima.

Gate: accept transport reuse only if reliability is unchanged or better and
latency/resource results justify it. A neutral latency result can still pass if
measured CPU/network/resource behavior improves without added complexity or
risk; otherwise revert it.

#### Historical Stage C evidence — 2026-12-20 to 2026-12-21

The connected-board baseline run exposed and fixed a development-runner stack
failure before any HVAC write or run claim. The bounded `CommandTiming` sample
buffer now lives on the heap. The disposable runner uses a 16 KiB stack; the
completed baseline measured a 552-byte high-water margin, so this must not be
reduced without a new hardware measurement.

Restoring an older baseline image also exposed a one-shot rollback edge case:
the guard originally skipped only an equal run ID. Run IDs are now monotonic
safety epochs, so an image skips when the persisted ID is equal to or newer
than its configured ID. A connected-board rollback check confirmed that the
restored run reports `already consumed` and performs no HVAC write.

The valid ten-command fresh-connection baseline began with the unit Off and
completed 10/10 confirmed commands with zero indeterminate outcomes or errors:
32 requests, 32 new connections, zero reuses or reconnects, 64 ms median queue
time, 1,653 ms median cloud acknowledgement, 8,364 ms median total, 12,556 ms
p90 total, and 12,872 ms maximum total. Initial/final free heap was
77,876/75,592 bytes; minimum free heap was 34,260 bytes, minimum largest block
was 25,600 bytes, minimum stack margin was 552 bytes, and the watchdog remained
healthy.

After correcting a local Wi-Fi configuration mismatch, the persistent-session
candidate reached Ready and confirmed five commands before command six became
telemetry-indeterminate after the bounded readbacks, stopping safely. The
sanitized partial result was five confirmed and one indeterminate, zero errors,
21 requests, 21 reuses, zero reconnects or transport failures, 63 ms median
queue time, 383 ms median acknowledgement, 4,194 ms median total, and 7,760 ms
p90/maximum total. Minimum heap was 40,660 bytes, minimum largest block was
28,160 bytes, minimum stack margin was 588 bytes, heap loss was 16 bytes, and
the watchdog remained healthy. The unit began and remained Off.

Those partial latency results do not satisfy the final reliability gate. The
production architecture decision nevertheless makes persistent HTTPS the only
production transport; fresh connections are retained as historical evidence,
not an alternate promotion candidate. Issue `#39` remains open until the final
30-command same-strategy reliability/resource evidence is recorded.

### Stage D — adaptive telemetry readback (`#40`)

D3 schedules at most four reads at 1, 3.5, 7.5 and 12 seconds after
acknowledgement, with 1.5 seconds between starts. A response after 15 seconds
cannot confirm. An in-flight HTTP call may finish later. Freshness assumes
whole-second timeDelta and conservatively uses request start. A matching
baseline requires a fresh departure and return. Failures after acknowledgement
are indeterminate. Writes are never repeated by confirmation.

Run `./scripts/test-electra-stage-d.sh` for the strict and sanitized host gate.
Saved inventory retries only transport failures and missing selections after
1 and 2 seconds. Empty accounts complete immediately.

Keep APP_ELECTRA_PERSISTENT_HTTP enabled until attended acceptance. For the
separate recovery build enable APP_ELECTRA_RECOVERY_PROBE in development with
a new APP_ELECTRA_RECOVERY_RUN_ID. This excludes the HVAC matrix. After the
baseline read, follow RECOVERY_WINDOW_DISABLE_WIFI and RECOVERY_WINDOW_RESTORE_WIFI
within 45 seconds each. The worker checks one failed request, one reconnect
and one reuse. Remain present throughout. Never commit raw logs.

Issue #40 remains open for 30 consecutive confirmations, real recovery,
resource measurements and latency comparison. Revert D3 to restore D2 polling
if the attended gate fails.

### Stage E — responsive per-zone UI (`#41`)

Represent pending work per zone and field/sequence. Navigation, Setup, status,
and other zones remain interactive. The affected zone shows requested versus
confirmed state and elapsed time. Suppress duplicate same-value taps and apply
the documented coalesce/reject rule to conflicts without silently reordering
power, mode, or setpoint writes.

Gate: one pending zone cannot disable another; duplicate taps cause at most one
cloud write; timeouts and late telemetry recover without reboot, false success,
or LVGL growth.

## 4. Required checks for every focused PR

- Inspect status, staged file list, and staged diff.
- Run host tests, repository preflight, shell syntax checks, profile-composition
  checks, and the affected Electra firmware build.
- Record application size and partition margin.
- Run code and security review, including credential lifetime, payload clearing,
  TLS validation, reconnect behavior, denial-of-service/rate concerns, and log
  redaction.
- Verify the rollback backup and read-only eFuse state before hardware writes.
- Flash application-only unless the reviewed change requires another partition;
  preserve NVS and do not change eFuses.
- Keep raw serial/cloud captures local and ignored; commit only sanitized
  aggregate evidence.

## 5. Final mitigation and rollback gates

- A transport regression reverts `#38` without changing polling or UI behavior.
- A polling regression restores the previous fixed schedule without reverting
  the persistent transport.
- A UI regression restores the prior pending presentation without changing
  command confirmation semantics.
- Any wrong-zone write, false confirmation, secret exposure, watchdog, reboot,
  progressive heap loss, or scoped-state loss blocks merge and Phase 6 closeout.
- After all accepted PRs merge, run a 30-minute coexistence soak and the Phase 6
  review/security gate in `#36`, then update parent `#35` and draft PR `#37`.
