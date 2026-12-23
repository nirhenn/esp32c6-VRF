# Electra command optimization workflow

Status: **persistent HTTPS software lifecycle implemented; hardware acceptance
for issue #38 remains open**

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

### Stage D — adaptive telemetry readback (`#40`)

Open implementation only after Stage C evidence is accepted. Derive bounded
intervals from the observed distribution. Change telemetry reads only—not the
HVAC write. Enforce a minimum interval, request cap, total deadline, serialized
account budget, and backoff on service/transport failure.

Gate: fixture/fault evidence and attended hardware evidence show a material
median or p90 improvement without more failures, indeterminate outcomes,
service load, or unsafe device behavior. Otherwise retain the existing
`1 s / 2 s / 3 s` schedule.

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
