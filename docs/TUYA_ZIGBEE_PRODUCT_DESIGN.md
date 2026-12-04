# Tuya Zigbee product design

Status: **authoritative product model; transport integration gated by Phase 2**

This document defines the Tuya Developer Platform product, its data points,
gateway behavior, panel requirements, provisioning rules, and verification
gates for the ESP32-C6 VRF bridge. The system architecture and cross-protocol
state rules remain normative in
[the multi-zone bridge design](DDD_ESP32-C6_VRF_Multi-Zone_Bridge.md).

The source export reviewed for this revision is
`esp32c6-vrf(v8k4nfzy)_12_04.xlsx`, SHA-256
`c5eff3bb1de3ff115be58029ce8f7af21562e28e275397d135316d7721f28487`.
It was reviewed on 2026-12-04.
The workbook is source data, not an instruction document, and is not committed
to the repository. The tables below are the repository-owned specification.

## 1. Product record

| Setting | Value | Status |
| --- | --- | --- |
| Product name | `esp32c6-vrf` | Confirmed in Tuya portal |
| Product ID (PID) | `v8k4nfzy` | Confirmed; product identity, not a device secret |
| Category | Others | Confirmed |
| Protocol | Zigbee | Confirmed |
| Development solution | Custom | Confirmed |
| Lifecycle state | Developing | Must remain unreleased until the gates in this document pass |
| Active zones | Up to 8 | Product limit |
| Discovered CCM slots | Up to 64 | Reported inventory limit |

The PID is stored in the Basic cluster manufacturer-name attribute as required
by Tuya's
[Zigbee connectivity specification](https://developer.tuya.com/en/docs/iot-device-dev/tuya-endtocloud-logic?id=Kav5tfxsbsncf).
The exact Basic-cluster model identifier, application version, manufacturer
code, and any additional matching fields are not frozen until the Zemismart M6
downloads and applies the intended product configuration successfully.

The portal smart-mode, SDK, hardware, and authorization selections must not be
treated as resolved by the product record alone. Tuya's published
[Zigbee sub-device framework](https://developer.tuya.com/en/docs/iot-device-dev/TuyaOS-frame_dev_Zigbee?id=Kc6f834uhpetq)
does not currently list ESP32-C6 as a supported platform. Phase 2 must prove a
documented third-party-chip authorization and transport route. If that route
is unavailable, the supported fallback is a Tuya-compatible Zigbee module used
as a coprocessor; protocol fields must not be reverse-engineered for a release.

## 2. Product function model

The product export defines 60 unique custom DPs, IDs 101 through 160. Four are
global and seven are reserved for each of eight stable zone slots. A typical
six-zone installation uses zone slots 1 through 6; slots 7 and 8 remain
defined so adding a zone does not change the product schema.

Tuya recommends no more than 40 combined standard and custom functions. This
product exceeds that recommendation and therefore requires explicit stability
testing before release. The count is not silently reduced because doing so
would remove required multi-zone behavior. Any later compact schema is a new
versioned design decision and must preserve stable identities and automation
semantics. See Tuya's
[custom-function guidance](https://developer.tuya.com/en/docs/iot/custom-functions?id=K937y38137c64).

### 2.1 Global DPs

| DP | Identifier | Name | Direction | Type | Properties | Operation |
| ---: | --- | --- | --- | --- | --- | --- |
| 101 | `zone_count` | Discovered Zone Count | Report only | Value | 0–64, step 1, scale 0, zones | Number of valid CCM slots discovered, including disabled slots |
| 102 | `enabled_zone_count` | Enabled Zone Count | Report only | Value | 0–8, step 1, scale 0, zones | Number of zones selected for control and protocol exposure |
| 103 | `ccm_online` | CCM Online | Report only | Boolean | — | True only while the bound CCM has a fresh, valid status path |
| 104 | `refresh_zones` | Refresh Zones | Send and report | Boolean | — | Writing true requests bounded read-only rediscovery; false is a no-op; the device reports false when the request completes or is rejected |

`refresh_zones` is an edge-triggered action represented by a Boolean DP. The
firmware must not start overlapping scans. It acknowledges a valid request,
runs the same safe discovery path as the local UI, publishes updated counts,
and returns DP 104 to false. It never calls a CCM control endpoint.

### 2.2 Zone DP allocation

| Zone | Name | Available | Power | Setpoint | Temperature | Mode | Fan |
| ---: | ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 1 | 105 | 106 | 107 | 108 | 109 | 110 | 111 |
| 2 | 112 | 113 | 114 | 115 | 116 | 117 | 118 |
| 3 | 119 | 120 | 121 | 122 | 123 | 124 | 125 |
| 4 | 126 | 127 | 128 | 129 | 130 | 131 | 132 |
| 5 | 133 | 134 | 135 | 136 | 137 | 138 | 139 |
| 6 | 140 | 141 | 142 | 143 | 144 | 145 | 146 |
| 7 | 147 | 148 | 149 | 150 | 151 | 152 | 153 |
| 8 | 154 | 155 | 156 | 157 | 158 | 159 | 160 |

For zone number `n`, the base DP is `105 + 7 × (n - 1)`. The identifiers and
semantics are identical for every zone:

| Offset | Identifier pattern | Direction | Type | Properties | Meaning |
| ---: | --- | --- | --- | --- | --- |
| +0 | `zone_n_name` | Report only | String | Application limit: 32 UTF-8 bytes | Persisted user-facing zone name |
| +1 | `zone_n_available` | Report only | Boolean | — | Zone is enabled, initialized, online, and not stale |
| +2 | `zone_n_switch` | Send and report | Boolean | — | Requested and confirmed HVAC power |
| +3 | `zone_n_target_temp` | Send and report | Value | 170–300, step 5, scale 1, °C | Setpoint from 17.0 °C to 30.0 °C in 0.5 °C steps |
| +4 | `zone_n_current_temp` | Report only | Value | -400–1250, step 1, scale 1, °C | Confirmed temperature from -40.0 °C to 125.0 °C |
| +5 | `zone_n_mode` | Send and report | Enum | `auto`, `cool`, `heat`, `dry`, `fan` | Requested and confirmed HVAC mode; off is represented by power false |
| +6 | `zone_n_fan` | Send and report | Enum | `auto`, `low`, `medium`, `high` | Requested and confirmed fan setting |

The DP integer for a scale-1 temperature represents tenths of a degree. The
internal state uses hundredths of a degree, so a validated DP temperature is
multiplied by 10 on ingress and divided by 10 only after exact range and step
validation on egress. A gateway conversion rule between a ZCL thermostat
attribute and a DP must preserve this precision explicitly.

### 2.3 State rules

- Reported values always come from confirmed CCM readback. A requested value
  is never reported as actual while the CCM command is pending.
- A write to an unavailable zone is rejected. The last confirmed values may
  remain visible, but `zone_n_available` stays false.
- Names and zone-slot assignments remain stable across reboot, DHCP changes,
  CCM outages, and Zigbee rejoin.
- A missing configured zone retains its DP allocation and reports unavailable;
  another physical unit is never moved into that slot automatically.
- Unsupported enum values, malformed lengths, off-step temperatures, and
  out-of-range writes are rejected without changing confirmed state.
- Fault DPs remain deferred until physical CCM fault codes and Tuya panel
  behavior are evidenced. Do not encode guessed faults into a Boolean or enum.

## 3. Zigbee and Tuya gateway mapping

### 3.1 Preferred integration

The preferred feasibility path keeps the ESP32-C6 Zigbee implementation on
standard ZCL clusters and uses a Tuya sub-device configuration file in the
gateway to translate between custom DPs and ZCL attributes or commands. Tuya
documents that a custom solution can edit conversion configuration for custom
DPs. The gateway matches upstream endpoint, cluster, and sub-ID information to
a DP and matches downstream DP IDs to ZCL operations. See the
[Zigbee sub-device configuration](https://developer.tuya.com/en/docs/connect-subdevices-to-gateways/tuyaos-gateway-datapoint-engine?id=Kcmcxnbf5p6wr)
and
[DP Engine design](https://developer.tuya.com/en/docs/connect-subdevices-to-gateways/tuyaos-gateway-datapoint-engine?id=Kcws8swbbxxr7).

Zone slots use persisted endpoints 10 through 17. The intended standard
cluster sources are:

| Tuya field | Candidate Zigbee source | Required proof |
| --- | --- | --- |
| Power | Thermostat System Mode or an evidenced On/Off mapping | M6 write and report round trip |
| Setpoint | Thermostat occupied heating/cooling setpoint selected by mode | Correct mode-specific write and CCM confirmation |
| Current temperature | Thermostat local temperature | Signed scale conversion and report |
| Mode | Thermostat System Mode | Exact enum conversion including dry and fan behavior |
| Fan | Fan Control Fan Mode | Exact enum conversion and report |
| Available | Evidenced standard or manufacturer-specific availability attribute | M6 panel behavior when false |
| Name | Evidenced string attribute or cloud-side metadata | UTF-8 length and rename behavior |

Global inventory and refresh DPs do not have an assumed standard thermostat
mapping. Their endpoint, cluster, attribute, command, and conversion rules stay
unassigned until the Tuya configuration editor and M6 behavior provide
repeatable evidence.

No `0xEF00` command or manufacturer-specific field is approved by this
document. A direct Tuya-DP transport becomes an option only after a sanitized
capture or an official product-specific specification proves the exact frame,
sequence, acknowledgement, retry, and value encoding.

### 3.2 Gateway configuration lifecycle

1. Define and freeze the product functions in the Tuya portal.
2. Open **Product Configuration → Zigbee Configuration**.
3. Create the custom DP conversion rules using only verified endpoint,
   cluster, command, attribute, type, direction, scale, and enum mappings.
4. Review the generated configuration and save it as an official version only
   for the controlled test product.
5. Remove any earlier test instance from the M6 before retesting a materially
   changed product mapping.
6. Restart the test gateway or wait for its documented configuration refresh;
   record which version the gateway actually uses.
7. Pair, exercise every mapped write/report path, and retain sanitized evidence.

Tuya documents that compatible gateways download the product conversion file
from the cloud and can refresh it on restart or periodically. Support by the
exact Zemismart M6 is therefore a hardware gate, not an assumption.

## 4. Device identity, authorization, and firmware

The Zigbee Basic cluster exposes the PID in the manufacturer-name attribute
before the gateway can bind the physical device to the Tuya product. Device
authentication also requires Tuya production authorization. A firmware key is
associated with a firmware record and PID in the platform.

The following values are confidential and device- or product-controlled:

- production licenses and authorization payloads;
- private keys, signing material, tokens, and activation credentials;
- production-test credentials and exported license lists;
- Zigbee network keys and captured payloads that contain credentials.

They must never appear in Git, `sdkconfig`, source, build logs, crash output,
screenshots, or public diagnostics. Development provisioning uses an ignored
local input and a documented tool that redacts its output. Production storage
and key custody remain blocked by
[the security hardening plan](SECURITY_HARDENING_TODO.md). No eFuse is changed
as part of the Phase 2 Tuya probe.

Before firmware implementation continues, the portal audit must identify one
of these supported routes:

1. a documented ESP32-C6 or third-party-chip authorization path compatible
   with ESP-IDF and the required Zigbee behavior; or
2. a supported Tuya Zigbee module acting as a coprocessor while ESP32-C6 owns
   the display, Wi-Fi, CCM, Matter, and HAP functions.

The product must not be released on an unsupported or inferred authorization
path.

## 5. Pairing and operation

### 5.1 Prerequisites

- CCM discovery and zone selection are complete, or the device is explicitly
  in a simulated-zone protocol test.
- Stable slots and Zigbee endpoints are persisted before first pairing.
- The exact test firmware, product function version, gateway configuration
  version, M6 firmware, and Tuya application version are recorded.
- Rollback preflight passes before flashing the probe.

### 5.2 Pairing sequence

1. In Tuya or Smart Life, open the Zemismart M6 and choose **Add sub-device**.
2. On the display, open Zigbee pairing and start network steering.
3. The device joins as a non-sleepy Zigbee end device and exposes its Basic
   cluster identity, including PID.
4. The gateway identifies the product and obtains the applicable conversion
   configuration.
5. The app creates one subdevice for the bridge and loads its configured panel.
6. The device publishes global inventory and the confirmed state of each
   enabled zone.
7. Pairing is complete only when the app presents the intended zones and a
   command/report round trip succeeds. Radio join by itself is not success.

If the app does not create a subdevice, capture the Basic-cluster interview,
join logs, gateway/product versions, and authorization state. Do not repeatedly
change PID, model identifier, endpoints, or DP frames without isolating one
test variable.

### 5.3 Runtime behavior

- A Tuya downlink is validated, converted to a typed `HvacCommand`, and queued
  for the single CCM worker. Zigbee callbacks never perform network I/O.
- Accepted commands remain pending until CCM readback confirms them. On
  success, the matching DP reports the confirmed value. On timeout or
  mismatch, the prior confirmed value remains and the diagnostic counter is
  updated.
- CCM state changes originating from the touchscreen, Matter, HAP, another
  client, or the physical system follow the same confirmed-state reporting
  path back to Tuya.
- Reports are coalesced and bounded. The initial test policy allows no more
  than one ordinary report per DP per second, with immediate availability and
  command-result reports and a configurable joined-state heartbeat. Exact
  gateway reporting intervals are finalized from M6 evidence.
- Reconnect and rejoin never reassign zone slots. A gateway or cloud outage
  does not block local UI or CCM operation.

## 6. Tuya panel design

The product uses category **Others** and custom functions, so panel behavior
must be verified rather than assumed. The required panel presents:

- CCM online status plus discovered and enabled zone counts;
- six typical and up to eight possible zone cards;
- zone name, availability, power, current temperature, setpoint, mode, and fan;
- unavailable and stale states without showing a pending value as confirmed;
- a deliberate refresh-zones action with progress and completion feedback;
- diagnostics or support information without credentials or private payloads.

Controls for an unavailable zone are disabled. The panel must not collapse all
zone DPs into one thermostat or imply that absent zones are online. If Tuya's
generic panel cannot express this model, a custom panel is required before
release. Panel work starts after the minimal transport probe succeeds so UI
configuration cannot hide a protocol failure.

The export also lists the advanced **Jumping page** function with billing by
device. It is not required for HVAC control. Keep it unconfigured or remove it
before release unless a reviewed product requirement supplies an approved
HTTPS destination, privacy treatment, and cost acceptance.

## 7. Portal release procedure

Complete these stages in order:

1. **Product Functions:** verify exactly 60 unique DPs, IDs 101–160, with the
   names, directions, types, ranges, scales, steps, and enums in this document.
2. **Zigbee Configuration:** install only evidenced DP↔ZCL rules and record the
   configuration version.
3. **Device Interaction:** select or build a panel that represents all enabled
   zones and confirmed/pending/unavailable state correctly.
4. **Hardware Development:** select the proven chip/module path and bind a
   versioned firmware record. Do not select a convenient but incompatible SDK.
5. **Authorization:** provision test devices through the approved secret-
   handling path. Do not embed a shared production credential.
6. **Test:** run functional, interoperability, reconnect, reboot, malformed-
   input, load, and extended coexistence tests on the exact M6.
7. **Review:** attach sanitized evidence to the GitHub issue and pull request,
   then complete code and security review under
   [the development workflow](DEVELOPMENT_WORKFLOW.md).
8. **Release:** release the Tuya product only after all gates below pass and a
   rollback image remains available.

## 8. Verification gates

### Product-definition gate

- The exported product contains 60 unique identifiers and unique IDs 101–160.
- All eight zone blocks match the common seven-DP schema.
- The export checksum and review date are recorded.
- No credential, license, token, or device-specific secret is present.

### Feasibility gate

- A documented authorization and firmware path exists for ESP32-C6, or the
  supported coprocessor design is selected.
- The exact M6 recognizes PID `v8k4nfzy` and creates the Tuya subdevice.
- The gateway configuration version used by the M6 is known.

### Minimal transport gate

- CCM online, zone 1 power, setpoint, current temperature, and mode work in
  both directions.
- Invalid values and writes to unavailable zones are rejected.
- Reboot, rejoin, and gateway restart retain product and zone identity.

### Multi-zone gate

- Six enabled zones are visible and independently controllable in the target
  installation.
- Zone 7 and 8 absence is represented cleanly; simulated eight-zone testing
  proves the product limit.
- No command or report crosses zone boundaries.

### Release gate

- The 60-DP product passes the additional stability testing required by the
  platform warning, including a minimum 24-hour Wi-Fi/Zigbee/CCM/UI soak.
- Panel, automations, reporting, offline behavior, and reset behavior match
  this design.
- Code and security review find no unresolved release blocker.
- No secret enters source control or ordinary logs.
- Firmware rollback and the guarded full-flash recovery path remain viable.

Until these gates pass, the Tuya product remains in **Developing** state and
the Tuya integration remains a Phase 2 protocol probe.
