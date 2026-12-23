# Electra Smart cloud backend support plan

Status: **implementation started; E1 boundary and build isolation in progress**
Recorded: **2026-12-06**

Implementation update (2026-12-14): the mutually exclusive Kconfig/build axis,
backend-neutral boundary, selected-backend identity, isolated build directory,
and complete CCM component exclusion are implemented on the Phase 6 branch.
The `zigbee-probe / electra-cloud` image builds successfully and identifies
itself as cloud-dependent. No Electra authentication, production API traffic,
credential persistence, inventory, or commands are implemented by this E1
slice; those remain behind the attended E2/E3 gates.

This plan defines an optional Electra Smart HVAC backend for the ESP32-C6 VRF
bridge. It supplements the canonical
[detailed design](DDD_ESP32-C6_VRF_Multi-Zone_Bridge.md); it does not silently
replace the CCM-15 product path or relax any confirmed-state, security,
resource, or release gate in that design.

## 1. Decision

The firmware may support two mutually exclusive HVAC backends:

- `ccm15`: local Electra ELVCCI-015 / Midea CCM-15 HTTP/XML control;
- `electra-cloud`: Electra Smart HTTPS/JSON cloud control, based on the
  behavior documented by the Apache-2.0 `pyElectra` client.

Exactly one backend is compiled into a deployable image. Runtime switching,
simultaneous CCM and Electra Cloud operation, and automatic fallback between
them are out of scope. The existing Zigbee/Matter/HAP ecosystem profile is a
separate build axis from the HVAC backend selection.

The ESP32 implementation is an ESP-IDF C++ client. It does not embed Python or
run `pyElectra`; `pyElectra` is the behavioral reference and fixture source.
The implementation and distribution must retain the required Apache-2.0
attribution.

## 2. Motivation and constraints

Electra Smart air conditioners do not expose the CCM-15 `/status.xml`
contract. The tested Electra Wi-Fi device at `192.168.68.64` was present on
the LAN but exposed no TCP listener, including the Midea LAN port `6444`.
Electra Smart control therefore cannot be treated as local CCM or Midea LAN
traffic.

The Electra backend has materially different availability and trust
properties:

- CCM is local and can remain functional without internet access.
- Electra Cloud requires working Wi-Fi, DNS, wall-clock synchronization, TLS,
  internet access, and the Electra service.
- A cloud-accepted command is not proof that the physical HVAC applied it.
- The cloud API is not a documented product contract and can change without a
  firmware release under this project's control.

The UI and ecosystem transports must expose the selected backend honestly.
Electra Cloud must never be described as local control or as a direct
connection to the air conditioner's LAN address.

### 2.1 Development and production-account policy

Development may target the production Electra Smart service because no
equivalent development environment is available. Every live authentication is
an explicit, attended, manual opt-in: the firmware must not initiate OTP login
from CI, an unattended test, or compiled developer credentials. The owner
enters the registered phone number and OTP at test time.

The current validation account is expected to enumerate three AC units. Tests
must verify three distinct stable device identities and prevent cross-device
commands; this expected count is not a credential and does not replace bounded
handling of other valid inventory sizes. Phone numbers, OTPs, IMEIs, tokens,
SIDs, device IDs, and unsanitized production responses remain local and must
not be committed, attached to issues, or written to ordinary logs. Deterministic
host and CI tests use reviewed, sanitized fixtures or an injected transport.

## 3. Build composition

Add an HVAC-backend Kconfig choice independent of `APP_BUILD_PROFILE`:

```text
choice APP_HVAC_BACKEND
    default APP_HVAC_BACKEND_CCM15

config APP_HVAC_BACKEND_CCM15
    bool "Local CCM-15"

config APP_HVAC_BACKEND_ELECTRA_CLOUD
    bool "Electra Smart cloud"
endchoice
```

The profile build script must accept and validate both axes and use isolated
build directories, generated SDK configurations, dependency locks, and image
identities. Intended commands are:

```sh
./scripts/build-profile.sh zigbee-matter ccm15 build
./scripts/build-profile.sh zigbee-matter electra-cloud build
```

Equivalent HAP and diagnostic combinations remain subject to their existing
resource and hardware gates. Existing profile commands may default to `ccm15`
for a documented migration period, but an image must always report both its
ecosystem profile and HVAC backend in logs, diagnostics, and OTA metadata.

Compile-time checks and composition tests must fail if both backends, or
neither backend, are selected. Backend-specific source files and dependencies
must not be linked into the other image.

## 4. Backend-neutral architecture

Introduce a bounded backend contract used by the zone registry and the single
HVAC command queue. The contract covers:

- initialization and readiness;
- bounded discovery or account inventory refresh;
- stable zone identity and backend capabilities;
- confirmed state snapshots and staleness;
- queued commands with sequence numbers and deadlines;
- command outcomes: confirmed, rejected, timed out, or indeterminate;
- scoped backend reset and redacted diagnostics.

The build selects one concrete worker:

```text
UI / Zigbee / Matter / HAP
            |
     HvacCommandQueue
            |
       HvacBackend
        /        \
 Ccm15Worker   ElectraCloudWorker
```

Only the compiled worker exists in a deployable image. UI and protocol
callbacks never perform cloud or CCM network I/O. They enqueue commands and
consume snapshots from the zone-state core.

## 5. Electra Cloud protocol contract

The behavioral reference posts JSON to:

```text
https://app.ecpiot.co.il/mobile/mobilecommand
```

The minimum implementation uses these commands:

| Command | Purpose |
| --- | --- |
| `SEND_OTP` | Ask Electra to send an SMS code to the registered phone |
| `CHECK_OTP` | Validate the SMS code and obtain the persistent token |
| `VALIDATE_TOKEN` | Exchange the IMEI and token for a short-lived SID |
| `GET_DEVICES` | Enumerate air conditioners on the Electra account |
| `GET_LAST_TELEMETRY` | Read `OPER` state and `DIAG_L2` measurements |
| `SEND_COMMAND` | Submit a complete modified `OPER` state |

Version 1 does not implement Electra timers or scheduled events. They are
separate cloud resources and are not needed for thermostat control.

The client must:

- use `esp_http_client`, verified TLS, and the ESP certificate bundle;
- synchronize time before authenticated HTTPS requests;
- bound HTTP bodies, JSON depth, string lengths, device counts, and telemetry
  fields before allocation or conversion;
- accept JSON content only after checking transport and HTTP results;
- serialize requests through one worker;
- set explicit connect, send, receive, and total-operation deadlines;
- redact phone numbers, tokens, SIDs, OTPs, and complete payloads from logs;
- preserve unknown `OPER` fields received from the device.

The C++ port is pinned to upstream `pyElectra` revision
`2a9fa77bd4a0043755d30b2a76c8bb2cd430b2ed` (reviewed 2026-12-14). It ports
authentication, SID, inventory, telemetry and whole-`OPER` command behavior
into `components/electra_cloud`; Python is not embedded in the firmware.
Device records tolerate a missing `deviceToken`, and temperature fields accept
both normalized and x256 representations, matching the reviewed upstream
compatibility behavior.

The reference example disables TLS certificate verification. The firmware
must not reproduce that behavior. Certificate-validation failure is a hard
connectivity failure and must not trigger an insecure retry.

## 6. Authentication and persistence

First-time Electra setup is an explicit touchscreen flow:

1. Explain that the backend uses Electra's internet service.
2. Collect the phone number already registered in Electra Smart.
3. Generate one stable client IMEI and request an SMS OTP.
4. Collect and validate the OTP.
5. Store the returned token and stable IMEI in encrypted application NVS.
6. Fetch the account inventory and let the user select up to six devices. The
   current production-account validation expects three AC units.
7. Persist selected device IDs, names, and stable zone assignments.

The phone number and OTP are ephemeral unless the API proves the phone number
is required after token issuance. The SID is held in RAM only. The client
refreshes it before its approximately 15-minute lifetime expires, while
respecting the reference client's minimum five-minute interval between token
validation attempts. Repeated validation must use bounded exponential backoff
because aggressive retries can cause an Electra `Intruder lockout`.

An `Electra account reset` erases only Electra IMEI/token/device bindings and
runtime session data. It does not erase Wi-Fi, Zigbee, Matter, HAP, CCM, or
user-interface settings. Release builds never contain a developer account,
phone number, token, OTP, SID, or captured live payload.

## 7. Device and state mapping

Each selected Electra device is one logical zone. Its cloud device ID is the
stable physical identity; list position, display name, IP address, and MAC
address are not identities. Account inventory changes require the same
explicit review and remapping discipline as changing a physical CCM.

Initial mappings are:

| Internal value | Electra telemetry/command field |
| --- | --- |
| Power | `TURN_ON_OFF`; otherwise `AC_MODE=STBY` for models without it |
| HVAC mode | `AC_MODE`: `AUTO`, `COOL`, `HEAT`, `DRY`, `FAN` |
| Setpoint | `SPT`, 17-30 degrees Celsius |
| Fan | `FANSPD`: `AUTO`, `LOW`, `MED`, `HIGH` |
| Vertical swing | optional `VSWING` |
| Horizontal swing | optional `HSWING` |
| Current temperature | `DIAG_L2.I_RAT` or `I_CALC_AT` |
| Availability | successful fresh telemetry plus reported `timeDelta` |

Some temperature telemetry is encoded as an integer shifted left by eight
bits while other devices report an already normalized value. Decoding must be
covered by captured fixtures for every supported model and must reject values
outside the internal temperature range.

Capabilities are per device. An absent optional field is unsupported, not
false. Electra setpoints use whole-degree steps, so the UI and ecosystem
adapters must not advertise the CCM half-degree behavior in an Electra image.

Every command begins with the last complete confirmed `OPER` map, modifies
only the intended supported fields, sets the command source when that field is
present, and sends the complete map. Constructing a reduced map is forbidden
because it could clear model-specific settings the firmware does not yet
understand.

## 8. Requested and confirmed state

Electra Cloud preserves the canonical separation between requested and
confirmed state:

```text
typed command accepted by local validation
    -> queued by sequence number
    -> SEND_COMMAND accepted by the cloud
    -> bounded telemetry polling
    -> matching fresh GET_LAST_TELEMETRY state
    -> confirmed state published
```

`SEND_COMMAND` success means only that the cloud accepted the write. It does
not complete the command. A command completes successfully only after fresh
telemetry matches the requested fields. A refusal restores the previous
confirmed state. A timeout or unreadable response produces an indeterminate
outcome and triggers reconciliation; it must not blindly send the inverse
command because the original command may have reached the HVAC.

Remote control, the Electra app, and the physical infrared remote may change
state independently. Every telemetry poll is therefore authoritative and may
supersede an older request after the corresponding command has completed or
failed.

## 9. Scheduling, availability, and recovery

The initial normal telemetry interval is 30 seconds, adjustable only within a
documented safe range. Command confirmation may use a short bounded polling
window followed by the normal interval. Requests are coalesced per zone and
field, while fair scheduling prevents one device from starving another.

The worker distinguishes at least:

- Wi-Fi unavailable;
- DNS failure;
- time not synchronized;
- TLS or certificate failure;
- transport timeout;
- HTTP failure;
- malformed or oversized JSON;
- token invalid or account locked;
- Electra service refusal;
- device absent from the account;
- device telemetry stale or offline;
- command accepted but not confirmed.

Cloud loss never resets or freezes the panel. Last confirmed values may remain
visible with an explicit stale/unavailable state, but they are never presented
as fresh. Reconnection uses bounded backoff and jitter. Authentication errors
that require a new OTP stop automatic retries and request user action.

## 10. Security and privacy requirements

- Verify the server certificate and hostname on every TLS connection.
- Use encrypted NVS for the persistent IMEI and account token.
- Keep SIDs, OTPs, and command payloads out of persistent logs.
- Show only redacted account and device identifiers in diagnostics.
- Do not expose the Electra API or account token through a local unauthenticated
  HTTP endpoint.
- Do not accept cloud endpoint overrides in production builds.
- Treat all cloud strings and nested JSON strings as untrusted input.
- Record the `pyElectra` revision used for fixtures and behavior, and review
  upstream changes deliberately rather than floating a runtime dependency.
- Include attribution and license notices required by the behavioral source.

## 11. Delivery phases and gates

### E0 - evidence and fixtures

- Pin the reviewed `pyElectra` revision and license.
- Capture sanitized success and failure fixtures without credentials, stable
  personal identifiers, or private telemetry history.
- Document response-size bounds and every field required for the target model.

Gate: host tests reproduce token, SID, inventory, telemetry, write-result, and
malformed-response behavior from sanitized fixtures.

### E1 - backend boundary and build isolation

- Add the backend-neutral interface and capability model.
- Add the mutually exclusive Kconfig choice and two-axis build script.
- Compile only the selected worker and identify the backend in diagnostics.

Gate: all supported profile/backend combinations build reproducibly; negative
composition tests reject both/neither backend; existing zone-core tests pass.

### E2 - read-only Electra client

- Implement verified HTTPS, bounded JSON, SID management, device inventory,
  telemetry decoding, staleness, and redacted diagnostics.
- Use injected transport fixtures for deterministic host tests.

Gate: after an explicit attended login, the production account enumerates the
expected three AC units with distinct stable identities and polls them for at
least one hour without a lockout, leak, reset, secret exposure, or optimistic
state update.

Implementation status (2026-12-14): the C++ verified-HTTPS client, bounded
16 KiB response handling, token/SID exchange, A/C-only inventory, telemetry
decoder and 60-second polling worker are implemented and build successfully.
The attended production-account and one-hour polling gate remains open.

### E3 - touchscreen provisioning

- Implement phone, OTP, device-selection, reset, and failure-recovery screens.
- Store only the minimum persistent credentials in encrypted NVS.

Gate: fresh setup, reboot, token reuse, invalid OTP, expired token, account
lockout, and scoped reset behave correctly without logging secrets.

Implementation status (2026-12-14): phone entry, SMS request, OTP entry,
60-second resend guard, discovery, six-device selection, encrypted-NVS
persistence, failure recovery, Back/Cancel and three-second Electra-only reset
are implemented. Phone and OTP buffers are erased after enqueue and never
enter the shared UI model or logs. Live owner-attended validation remains open.

### E4 - commands and confirmation

- Map power, temperature, HVAC mode, fan, and supported swing fields.
- Preserve the complete unknown-field set and confirm every command by fresh
  telemetry.
- Reconcile indeterminate outcomes without unsafe inverse writes.

Gate: repeated local UI and ecosystem commands plus app/remote-originated
changes converge without wrong-zone writes or false confirmation.

Implementation status (2026-12-14): power, mode, fan and whole-degree
setpoint writes preserve unknown `OPER` fields, serialize on the cloud worker,
wait for the upstream settle interval, and report success only after fresh
telemetry. The live three-device non-crossing command gate remains open.

Attended hardware evidence (2026-12-16): a development-only, one-shot test
injected the same typed actions used by the touchscreen into one uniquely
selected zone. Auto On and Power Off both passed without a retry or a
cross-zone write. Auto was confirmed in 7.09 seconds and Off in 7.32 seconds.
The local UI-to-worker queue contribution was approximately 100 ms; cloud
acceptance took 1.33--1.37 seconds, and authoritative telemetry changed on the
second bounded readback. This also verified that a pre-command matching cloud
snapshot is not accepted as proof of physical execution. The remaining live
three-device non-crossing matrix is still open.

### E5 - system and resource validation

- Run Wi-Fi/cloud/UI/Zigbee and Matter or HAP concurrently.
- Measure heap, largest internal block, task stack reserve, request latency,
  watchdog health, and recovery from router and cloud outages.
- Exercise OTA rollback with valid credentials already stored.

Gate: every selected product profile maintains its documented memory margin,
survives the soak interval, and remains controllable after bounded recovery.

Initial hardware evidence (2026-12-14): the `zigbee-probe/electra-cloud`
image booted on the ESP32-C6-Touch-AMOLED-2.16, restored the development Wi-Fi
connection, obtained DHCP, initialized the wallpaper UI, and registered six
Zigbee endpoints. An initial stack-protection reset was traced to the bounded
Electra snapshot and initial LVGL construction sharing the 3584-byte ESP-IDF
main-task stack. The six-zone snapshot was moved to static storage and the
Electra backend alone now selects an 8192-byte main stack. The corrected image
ran for the observed 62-second boot check with a 2444-byte main-stack reserve,
healthy watchdog, stable heap minimum of 93064 bytes, and no reboot. This is
boot validation only; the attended login, 30-minute coexistence soak, one-hour
poll, outage recovery, and OTA gates remain open.

The 2026-12-16 command test remained stable for a 180-second observation:
watchdog health stayed good, no panic or reboot occurred, free heap recovered
to approximately 99 KB, and the observed minimum was 53,216 bytes during the
two HTTPS command/readback sequences. This is historical evidence only; the
final 30-command same-strategy run and separate recovery scenario remain open.

### E6 - release decision

- Update the canonical DDD, UI/UX design, implementation plan, recovery guide,
  privacy disclosure, and support diagnostics.
- Record the supported Electra models and exact live test evidence.

Gate: Electra Cloud images are clearly labeled cloud-dependent, contain no
credentials, pass security review, and meet every backend-independent product
acceptance criterion.

## 12. Acceptance criteria

Electra Smart support is complete only when:

- an Electra image contains no CCM client and a CCM image contains no Electra
  client;
- first-time OTP provisioning and post-reboot token reuse succeed;
- up to six selected account devices receive stable, non-crossing zones, and
  the attended production-account gate discovers the expected three AC units;
- supported controls work and are reported only after telemetry confirmation;
- whole-degree setpoint and per-device capability limits reach every UI and
  ecosystem transport;
- Wi-Fi, DNS, TLS, API, authentication, device-offline, malformed-response,
  and command-timeout failures are distinguishable and recover safely;
- no phone number, token, SID, OTP, authenticated URL, or private payload is
  exposed in firmware artifacts or logs;
- the target ecosystem profile passes measured memory, soak, OTA, and exact
  hardware gates with Electra Cloud active;
- the release documentation states that operation depends on Electra's cloud
  and that the external API may change.

## 13. Upstream references

- [`jafar-atili/pyElectra`](https://github.com/jafar-atili/pyElectra/) -
  behavioral reference and Apache-2.0 source.
- [Home Assistant Electra Smart integration](https://www.home-assistant.io/integrations/electrasmart) -
  cloud dependency, supported features, polling behavior, and known limits.
- [Electra Smart product description](https://www.electra-air.co.il/smart/) -
  vendor description of Wi-Fi and cloud-based operation.
