# Phase 4 — bounded CCM controller discovery design

Status: policy core implemented for issue `#17`; firmware/UI adapter activation
remains outside this reviewable slice.

## 1. Investigation result

The current Wi-Fi manager owns or attaches to the single station interface but
does not expose the numeric IPv4 address and netmask. The CCM component already
contains allocation-free structural validation for the `legacy-elvcci` and
Midea CCM15 status dialects. There is no existing CCM discovery scanner, DNS
resolver, HTTP client, saved endpoint, or production CCM transport to migrate.

Discovery is therefore split into two layers:

1. a host-buildable fixed-capacity policy/state machine in `components/ccm15`;
2. a later thin ESP-IDF adapter that reads `WIFI_STA_DEF`, resolves approved
   hostnames, and performs only the request fixed by the policy.

This separation makes the SSRF boundary and scan behavior testable without a
network or target board. It also prevents the UI, DNS, or HTTP layer from
substituting a path, redirect target, or out-of-subnet address.

## 2. Fixed security contract

- The station IPv4 address and contiguous netmask define the only permitted
  network. The device address, network address, and broadcast address are never
  probed.
- Only RFC1918 or IPv4 link-local station networks are eligible for discovery.
- Every resolved, saved, advertised, and manually entered address passes the
  same subnet and usable-peer validator before a probe can be issued.
- The core emits a numeric destination, port, fixed path `/status.xml`, and
  absolute deadline. It never accepts a URL, credentials, query, fragment,
  redirect target, or alternate path.
- Redirects are not followed. A production HTTP adapter must treat them as a
  protocol failure.
- Hostnames are syntactically bounded before resolution. Resolution output is
  pinned to a validated numeric address for the complete probe, preventing DNS
  rebinding between validation and connection.
- Candidate admission requires two identical complete responses which match
  exactly one CCM dialect. Candidate selection remains a separate explicit
  user-confirmation operation.
- A session retains at most eight candidates, four active probes, sixteen
  queued endpoints, eight verification records, and 1,024 generated scan
  addresses. No discovery collection allocates dynamically.
- Each probe has a two-second deadline. The session has a 30-second deadline.
  Explicit subnet scans are separated by at least 30 seconds.
- Only an explicit user action enables subnet enumeration. Saved endpoints,
  evidence-backed resolved hostnames, and manual entries can be validated
  without enabling a scan.
- Cancellation invalidates every outstanding token. Late completions cannot
  add or modify a candidate.

## 3. Ordering and behavior

The caller starts a session using the current numeric station address and
netmask, then queues endpoints in this order:

1. saved endpoint;
2. evidence-backed hostname or advertisement results;
3. manually entered IPv4 or validated hostname result;
4. generated subnet addresses, only when explicit scanning was requested.

Queued and active endpoints are deduplicated. A first valid response schedules
an immediate confirmation probe for the same pinned endpoint. A changed,
invalid, timed-out, ambiguous, or out-of-subnet response removes that pending
verification. Two identical valid reads publish a candidate containing only
the numeric endpoint, source, detected dialect, and bounded latency. No
credential, URL, response body, or setup secret is retained.

The UI may display sanitized numeric endpoint and dialect information. It calls
the confirmation API to choose a candidate; discovery never persists or starts
control by itself.

## 4. ESP-IDF integration boundary

The production adapter will:

- obtain address and netmask from the existing `WIFI_STA_DEF` interface;
- resolve only a hostname that passed the core syntax validator;
- pass each resolved IPv4 address through the core subnet validator;
- connect to the numeric address emitted in `ProbeRequest`;
- issue exactly `GET /status.xml` with redirects disabled;
- cap the received body at 8,192 bytes and report timeout, disconnect, HTTP,
  oversize, or success back to the core;
- use at most the four tokens issued by the core and stop work on cancellation.

It must not create another Wi-Fi interface, alter Matter-owned Wi-Fi state, log
credentials, or persist a candidate before user confirmation.

## 5. Verification plan

Host tests cover IPv4 parsing, contiguous masks, RFC1918/link-local scope,
network/broadcast/self rejection, manual and resolved-hostname validation,
fixed request path, saved-first ordering, deduplication, four-token concurrency,
eight-candidate capacity, two-read stability, changed response reset, deadlines,
30-second rate limiting, 30-second session expiry, 1,024-probe cap,
cancellation, stale completion, malformed/no-match response, and explicit user
confirmation.

Firmware integration is gated by the host suite, repository preflight, affected
profile builds, and a focused code/security review. No Phase 4 discovery test
requires a flash or a live CCM controller.

## 6. Implementation evidence

On 2026-12-06 the fixed-capacity policy core and deterministic host tests
passed the complete host suite plus a focused AddressSanitizer and Undefined
Behavior Sanitizer run. The `zigbee-matter` ESP-IDF 5.5.6 profile compiled the
new component successfully at 2,436,384 bytes (`0x252d20`), leaving 54% of its
5 MiB OTA slot free. The security review findings for broad subnet masks and
unbounded textual input were resolved with boundary regression tests.

This slice deliberately does not start network work at boot, persist a
controller, or expose an unfinished setup screen. The thin ESP-IDF transport
adapter and Phase 5 UI will consume the reviewed probe contract. Until then,
no firmware path performs a CCM network scan or claims a selected controller.
