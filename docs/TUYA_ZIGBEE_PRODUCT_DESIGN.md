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
| Cloud access mode | MCU SDK | Confirmed by portal audit |
| Lifecycle state | Developing | Must remain unreleased until the gates in this document pass |
| Active zones | Up to 6 | Product limit |
| Discovered CCM slots | Up to 64 | Reported inventory limit |

For a native Tuya Zigbee implementation, the PID is stored in the Basic cluster
manufacturer-name attribute as required by Tuya's
[Zigbee connectivity specification](https://developer.tuya.com/en/docs/iot-device-dev/tuya-endtocloud-logic?id=Kav5tfxsbsncf).
Under this product's selected MCU SDK route, the Tuya Zigbee module owns the
Zigbee identity and product binding while the ESP32-C6 acts as its host MCU.

The portal smart-mode, SDK, hardware, and authorization selections must not be
treated as resolved by the product record alone. Tuya's published
[Zigbee sub-device framework](https://developer.tuya.com/en/docs/iot-device-dev/TuyaOS-frame_dev_Zigbee?id=Kc6f834uhpetq)
does not currently list ESP32-C6 as a supported platform. The portal audit did
not expose a native ESP32-C6 authorization route. The supported path presented
by the current product is a Tuya-compatible Zigbee module used as a coprocessor;
protocol fields must not be reverse-engineered for a release.

### 1.1 Portal feasibility audit, 2026-12-04

The read-only audit found:

- **Device Interaction** has no selected all-in-one panel. It offers Quick AI,
  self-developed MiniApp, AI panel, and customized-panel paths.
- **Hardware Development** selects **MCU SDK** and offers Tuya Zigbee modules,
  including ZTU/ZTU-IPEX, ZSU/ZSU-IPEX, ZS3L, and ZT3L variants. ESP32-C6 is
  not offered as access hardware.
- **Custom Firmware** fixes the chipset platform to **Others** and states that
  Tuya firmware flashing is unsupported for the chip. The form can upload
  firmware or generate a firmware key, but neither action was performed.
- **Product Configuration** exposes report-frequency and firmware-update
  settings, but no Zigbee Configuration or custom DP-to-ZCL conversion editor.
- The product stayed in **Developing** state. No module, firmware, panel,
  license, key, paid service, product release, or production authorization was
  selected or created.

The generated `MCU SDK Quick Start Guide`, SHA-256
`14afb74f2f9d6f0632031e24d6307b501dcbeb2fbf9c232171c0b522760787ee`,
defines a UART-style `0x55AA` protocol for DPs 101–160. It defines module send
command `0x04`, MCU response `0x05`, MCU active report `0x06`, and non-linkage
active report `0x2C`. These are host-MCU/module serial commands, not Zigbee
frames and not evidence for a native ESP32-C6 `0xEF00` implementation.

## 2. Product function model

The reviewed portal export historically defines 60 unique custom DPs, IDs 101
through 160. The approved product contract now uses 46 DPs: four global DPs
and seven for each of six stable zone slots, IDs 101 through 146. IDs 147
through 160 are legacy zone-7/8 definitions. Remove them before product release
if the portal permits an in-place schema revision; otherwise keep them reserved,
inactive, and hidden. Firmware must never expose more than six enabled zones.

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
| 102 | `enabled_zone_count` | Enabled Zone Count | Report only | Value | 0–6, step 1, scale 0, zones | Number of zones selected for control and protocol exposure |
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

Legacy IDs 147–160 are not zone allocations in the six-zone release model.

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

## 3. Tuya transport architecture

### 3.1 Supported MCU SDK path

The primary supported design is:

```text
Tuya/Smart Life cloud and M6
            │ Zigbee
            ▼
Tuya ZTU/ZSU/ZS3L/ZT3L module
            │ generated 0x55AA MCU serial protocol
            ▼
ESP32-C6 command adapter → bounded HvacCommandQueue → confirmed state
```

The Tuya module owns Zigbee commissioning, product identity, authorization,
network state, and DP transport. The ESP32-C6 owns the display, Wi-Fi, CCM,
Matter/HAP profile, validation, zone registry, and confirmed-state model. The
serial adapter is bounded, non-blocking, checksum-validated, and isolated from
the CCM worker. A module downlink becomes a typed command; an upstream DP is
reported only from confirmed state.

Before choosing a module, verify its UART voltage, pin count, power/current,
antenna clearance, coexistence behavior, production authorization, OTA model,
and availability. The current Waveshare board has no integrated Tuya module,
so this route requires add-on hardware or a board revision.

### 3.2 Native ESP32-C6 path

The existing `zigbee-probe` remains useful for standards-based M6 interview
testing, but it is not the implementation generated for this Tuya product. The
portal offers no ESP32-C6 access module and no DP-to-ZCL conversion editor for
PID `v8k4nfzy`. Uploading a custom firmware record does not by itself supply a
supported Zigbee stack, device authorization, or production test route.

No PID-only firmware change, `0xEF00` command, manufacturer-specific field, or
gateway conversion rule is approved as a direct path. A native ESP32-C6 route
can be reconsidered only if Tuya provides written platform, authorization,
protocol, production, and gateway-support requirements for this exact product.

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

Before Tuya firmware implementation continues, select and obtain a supported
Tuya Zigbee module, or obtain written Tuya confirmation of a native ESP32-C6
authorization and production route. The portal audit currently supports only
the module/coprocessor route.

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
3. For the supported MCU SDK design, the Tuya module joins as the non-sleepy
   Zigbee end device and exposes the product identity associated with its
   authorized firmware.
4. The gateway identifies the product and associates it with PID `v8k4nfzy`.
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

- A Tuya module downlink is parsed from the generated serial protocol,
  validated, converted to a typed `HvacCommand`, and queued for the single CCM
  worker. Serial and Zigbee callbacks never perform network I/O.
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
- up to six zone cards;
- zone name, availability, power, current temperature, setpoint, mode, and fan;
- unavailable and stale states without showing a pending value as confirmed;
- a deliberate refresh-zones action with progress and completion feedback;
- diagnostics or support information without credentials or private payloads.

Controls for an unavailable zone are disabled. The panel must not collapse all
zone DPs into one thermostat or imply that absent zones are online. If Tuya's
generic panel cannot express this model, a custom panel is required before
release. Panel work starts after the minimal transport probe succeeds so UI
configuration cannot hide a protocol failure.

The export lists the advanced **Jumping page** function as billing by device,
while the live portal currently labels it free. It is not required for HVAC
control. Keep it disabled unless a reviewed requirement supplies an approved
HTTPS destination and privacy treatment, and recheck billing before release.

## 7. Portal release procedure

Complete these stages in order:

1. **Product Functions:** revise and verify 46 active DPs, IDs 101–146, with the
   names, directions, types, ranges, scales, steps, and enums in this document.
   If the portal cannot remove IDs 147–160 in place, record them as inactive
   legacy reservations and verify that neither firmware nor panel exposes them.
2. **Hardware Development:** select the approved Tuya Zigbee module and
   generate its MCU SDK documents. Do not generate a firmware key or production
   authorization until the security and provisioning design is approved.
3. **Device Interaction:** select or build a panel that represents all enabled
   zones and confirmed/pending/unavailable state correctly.
4. **Firmware:** bind the versioned module firmware and record module, SDK,
   protocol, and generated-document versions.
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

- The release product contains 46 active identifiers and unique IDs 101–146.
- All six active zone blocks match the common seven-DP schema; any retained
  IDs 147–160 are inactive legacy reservations.
- The export checksum and review date are recorded.
- No credential, license, token, or device-specific secret is present.

### Feasibility gate

- A supported Tuya Zigbee module and ESP32-C6 UART integration design are
  selected, or Tuya supplies a documented native ESP32-C6 authorization route.
- The exact M6 recognizes PID `v8k4nfzy` and creates the Tuya subdevice.
- The module firmware, authorization, generated protocol, and gateway versions
  used by the M6 are known.

### Minimal transport gate

- CCM online, zone 1 power, setpoint, current temperature, and mode work in
  both directions.
- Invalid values and writes to unavailable zones are rejected.
- Reboot, rejoin, and gateway restart retain product and zone identity.

### Multi-zone gate

- Six enabled zones are visible and independently controllable in the target
  installation.
- A seventh enabled zone is rejected and no zone-7/8 control appears in the
  gateway or panel.
- No command or report crosses zone boundaries.

### Release gate

- The active DP model passes the additional stability testing required by the
  platform warning, including a minimum 24-hour Wi-Fi/Zigbee/CCM/UI soak.
- Panel, automations, reporting, offline behavior, and reset behavior match
  this design.
- Code and security review find no unresolved release blocker.
- No secret enters source control or ordinary logs.
- Firmware rollback and the guarded full-flash recovery path remain viable.

Until these gates pass, the Tuya product remains in **Developing** state and
the Tuya integration remains a Phase 2 protocol probe.
