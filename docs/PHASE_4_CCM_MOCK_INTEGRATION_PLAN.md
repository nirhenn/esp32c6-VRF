# Phase 4 — CCM discovery and mock integration

Status: **complete (2026-12-07)** — PR `#19` merged to `main` as `a3e8be8`;
issues `#14`–`#18` are closed.

Tracking: umbrella issue `#14`; worker `#15`; parser `#16`; discovery `#17`;
verification `#18`.

## 1. Outcome and boundary

Phase 4 introduces the CCM-15 software boundary using bounded parsing,
deterministic mock transport, explicit controller discovery, and one serialized
worker. It connects mock status and command/readback cycles to the Phase 3
zone-state core without enabling evidence-free physical control.

The simulator and discovery path support two strictly separated dialects:
`legacy-elvcci` (`p00`–`p63`, fixed 16-hex records) and the pinned Midea CCM15
reference (`a0`–`a63`, `-` empty markers, seven-byte comma-terminated records).
Detection is read-only, requires two identical valid responses, and rejects
ambiguous or changing dialects. Protocol provenance and confidence are recorded
in [CCM15_PROTOCOL_PROVENANCE.md](CCM15_PROTOCOL_PROVENANCE.md).

Live ELVCCI-015 empty-slot sentinels, record nibbles, mode and fan encodings,
read/write asymmetry, authentication behavior, supported advertisements, and
safe production timing remain Phase 7 evidence gates. Mock success is never
reported as live CCM compatibility.

No Phase 4 task requires a firmware flash, commissioning reset, NVS erase, or
eFuse operation.

## 2. Fixed bounds and invariants

- A status response is at most 8,192 bytes.
- A valid structural document contains each slot `p00` through `p63` exactly
  once, with one exact 16-hex-character record per slot.
- Parsing uses caller-provided input and fixed-capacity output; failure never
  exposes a partial result.
- Discovery retains at most eight controller candidates, uses at most four
  concurrent read-only probes, and never leaves the directly connected IPv4
  subnet.
- Explicit scan attempts are separated by at least 30 seconds. Each probe has
  a two-second deadline and the complete scan has a 30-second deadline. These
  conservative development values remain adjustable only through reviewed
  constants and live validation.
- Exactly one worker owns all CCM HTTP operations. UI and ecosystem callbacks
  perform no CCM network I/O.
- New slots require two identical valid records from consecutive successful
  inventory reads before admission.
- A write transport success is not command success. Only a later matching
  status readback confirms a command.
- All queues, candidates, slots, histories, response buffers, and retry counts
  have compile-time limits; the steady-state CCM path performs no unbounded
  allocation.

## 3. Delivery slices

### 4A — structural status parser

Add a host-buildable `ccm15` component with an allocation-free parser. Reject
null/empty/oversized input, malformed or trailing XML, unknown slot names,
missing or duplicate slots, mismatched closing tags, record-length errors, and
non-hex records. Do not interpret occupancy or HVAC fields.

Gate: deterministic valid, boundary, malformed, truncated, duplicate,
missing-slot, and oversized fixtures pass; sanitizers report no issue.

### 4B — inventory stabilization

Add a fixed-capacity inventory reconciler. Two consecutive matching records
admit a new slot; inconsistent candidates restart stabilization. Previously
configured missing units retain identity and transition offline/missing rather
than being deleted. Occupancy classification remains injected test policy until
the real empty sentinel is captured.

Gate: 0, 1, 6, 8, 9, and 64 occupied-slot simulations, inconsistent reads,
missing/return behavior, and capacity limits are deterministic.

### 4C — transport and serialized worker

Define a bounded injected transport contract, mock it on the host, and add the
single worker state machine. The worker serializes polling and control, consumes
the Phase 3 fair command queue, performs write-then-readback confirmation, and
uses the dispatch sequence to reject stale completion.

Gate: no request overlap, wrong-zone routing, optimistic confirmation, or
confirmed-state corruption under delay, disconnect, mismatch, timeout,
ambiguous completion, reconnect, coalescing, or sustained traffic.

### 4D — explicit discovery and manual fallback

Try the saved endpoint first, then evidence-backed hostnames or advertisements.
Only explicit user action can start the bounded subnet scan. Every probe calls
only `/status.xml`, validates the complete document, supports cancellation, and
redacts sensitive URLs. Candidate selection always requires user confirmation.
Manual IPv4 or hostname input passes the same validator.

Gate: host tests prove subnet boundaries, candidate limits, deadlines, rate
limits, cancellation, ambiguity handling, and read-only behavior.

### 4D.1 — dual-dialect simulator

Add a deterministic Python HTTP simulator for both supported dialects. It
serves status and control endpoints, preserves 64 stable slot identities, and
supports synthetic 0, 1, 6, 8, 9, and 64-unit scenarios. Fault controls cover
delay, timeout, disconnect, malformed/truncated/oversized XML, sparse slots,
accepted writes without state change, delayed readback, wrong-password return,
wrong-zone mutation, and restart. Shared golden vectors prevent the simulator
and firmware from independently implementing the same mistake.

Gate: host and CI tests drive discovery and repeated write/readback cycles
against the simulator for each dialect. Passing this gate is software evidence,
not physical ELVCCI/Midea compatibility evidence.

### 4E — review and verification

Run host suites, ASan/UBSan, shell syntax, profile composition, repository
preflight, code/security review, and all affected firmware builds. Record image
hashes, flash/RAM margins, and any remaining live-only gates in this document.

## 4. Security review focus

- XML framing, integer bounds, duplicate handling, atomic output, and parser
  worst-case behavior;
- SSRF prevention through subnet enforcement and prohibition of arbitrary
  production endpoint overrides;
- cancellation, retry, and rate-limit bypasses;
- log redaction and absence of credentials or authenticated URLs;
- stale callback, sequence, timeout, and wrong-zone state-machine behavior;
- no second Wi-Fi driver or network interface in the Matter profile.

Plain HTTP to the CCM is acceptable only on the explicitly trusted local IoT
network described by the canonical DDD.

## 5. Commit and PR workflow

Use independently testable commits for the plan, parser, inventory, transport,
worker, discovery, faults, and verification evidence. Open a draft PR after the
plan and parser slice. Every push requires staged-diff inspection, repository
preflight, host tests, and affected build checks. The PR stays draft while any
software gate is open. The repository owner's documented single-engineer
approval exception may be recorded when GitHub prevents formal self-approval.

## 6. Exit criteria

Phase 4 is complete only when repeatable mock read/control/confirm cycles prove
there is no overlap, leak, unsafe parsing, wrong-zone routing, unbounded
allocation, or optimistic confirmation; all documented fault scenarios pass;
all profiles retain acceptable resource margin; code/security review has no
open finding; CI is green; and the reviewed PR is merged.

## 7. Verification record

Software verification completed on 2026-12-07 for clean commit `ce5253b`:

- the complete host suite, loopback HTTP simulator suite, repository preflight,
  shell syntax checks, and profile-composition checks passed;
- focused AddressSanitizer and UndefinedBehaviorSanitizer runs passed for the
  parser, inventory, worker, discovery, and sustained worker paths;
- deterministic inventory scenarios cover 0, 1, 6, 8, 9, and 64 units,
  capacity overflow, sparse high slots, missing units, and inconsistent reads;
- malformed, truncated, oversized, duplicate, invalid-record, timeout,
  disconnect/reconnect, ambiguous, stale, accepted-without-state,
  delayed-readback, wrong-password, wrong-zone, and restart paths passed;
- the sustained worker gate completed 247 serialized writes across six zones,
  including same-zone coalescing, a replacement submitted while its earlier
  command was in flight, round-robin fairness, and a forced read disconnect and
  retry. Maximum observed mock transport concurrency remained one;
- final review found no unresolved code or security issue in the Phase 4
  software boundary.

Clean ESP-IDF 5.5.6 profile artifacts were:

| Profile | Bytes | OTA free | SHA-256 |
| --- | ---: | ---: | --- |
| `zigbee-matter` | 2,436,384 (`0x252d20`) | 54% | `aa23188e2cb40356cb85ee4fd096cd136371fcdc1200446d0f56163e6afc4416` |
| `zigbee-hap` | 1,722,176 (`0x1a4740`) | 67% | `6c4ce20b604d588e36862a81c640cbe0287c89b9bbb660f2b065eb0c616d34a4` |
| `zigbee-probe` | 1,720,320 (`0x1a4000`) | 67% | `1cd9f4d89c1891febe6fddfe4fff00cb17853c176b653ffad6a7751c7fb60de0` |

These results validate the bounded software model and simulator only. They do
not validate a physical ELVCCI-015/Midea controller, electrical integration,
empty-slot sentinels, record nibbles, mode/fan mappings, command encoding,
authentication, advertisements, or production timing. Those remain Phase 7
hardware gates. No firmware flash, NVS erase, commissioning reset, eFuse
write, or live CCM control was performed for Phase 4.
