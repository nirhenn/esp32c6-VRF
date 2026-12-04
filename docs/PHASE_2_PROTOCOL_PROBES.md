# Phase 2 protocol probes

Status: **in progress**

Phase 2 evaluates Zigbee, Matter over Wi-Fi, and HomeKit HAP over Wi-Fi in
separate firmware profiles before they are connected to the CCM state core.
All profiles use six deterministic simulated zones. No probe controls a real
air conditioner.

## Zigbee probe

The `zigbee-probe` profile is a mains-powered, non-sleepy Zigbee end device
using the ESP32-C6 native 802.15.4 radio. It exposes endpoints 10 through 15,
one per simulated zone, with these server clusters:

- Basic (`0x0000`)
- Identify (`0x0003`)
- Thermostat (`0x0201`)
- Fan Control (`0x0202`)
- Thermostat UI Configuration (`0x0204`)

Thermostat and fan writes are type-, size-, enum-, range-, and endpoint-checked.
Heating and cooling setpoints maintain a 2 °C deadband. Accepted and rejected
writes are logged with `PHASE2_ZB_WRITE`; simulated temperature reports use
`PHASE2_ZB_REPORT`; join state uses `PHASE2_ZB_JOIN`.

Build and run the host model tests:

```sh
./scripts/test-host.sh
./scripts/build-profile.sh zigbee-probe build
```

After the rollback preflight, flash and monitor with an explicit port:

```sh
./scripts/security-preflight.sh /dev/cu.usbmodemXXXX
./scripts/build-profile.sh zigbee-probe -p /dev/cu.usbmodemXXXX flash monitor
```

Open the Zemismart hub's add-device window, then tap **Pair**. The probe scans
Zigbee channels 11–26 and retries steering at a bounded interval. **Reset**
requires touchscreen confirmation, erases only Zigbee network state, and
reboots; it does not erase Wi-Fi or the application configuration.

For each interview, record the hub model/firmware, endpoint, clusters,
presentation name/type, write request, returned status, resulting attribute
report, and timestamp. Sanitize captures before publication. Six independent
hub controls and bidirectional writes/reports are still an exact-hardware gate.

### Unidentified Apple Home nearby accessories

On 2026-12-04, Apple Home's **Add Accessory** flow showed two nearby
temperature accessories while the Zemismart M6 was connected to Apple Home.
They remained visible after the ESP32-C6 was powered off and could not be
paired individually. This excludes the powered-off ESP32-C6 firmware as their
live advertisement source. They may be existing M6-bridged subdevices that are
not commissioned individually, cached discovery candidates, or different
nearby devices; none of those possibilities is validation evidence for this
firmware.

Close this observation with a correlated test:

1. record the two Apple Home accessory names, serials, vendor/product IDs, and
   visible services without publishing setup codes or fabric credentials;
2. record the M6 subdevice list at the same time;
3. inspect whether the M6 is already present as a Matter bridge in Apple Home;
4. temporarily power down or remove one candidate M6 subdevice and confirm
   which Apple accessory changes availability;
5. change a known temperature or thermostat state and verify the same value,
   units, latency, and direction in both Tuya/Smart Life and Apple Home; and
6. repeat after an M6 reboot to exclude a stale discovery entry.

This observation is diagnostic only. The selected product architecture uses
native Matter over Wi-Fi from the ESP32-C6 directly to Apple Home; it does not
use the M6 as a Matter bridge. Correlation is still useful for identifying and
removing or isolating duplicate accessories. Phase 2 Matter acceptance must
pass with M6 Matter bridging absent or irrelevant to the commissioned device.

## Matter probe

The `zigbee-matter` profile uses ESP-Matter `release/v1.5` and its pinned CHIP
submodule. It creates a Matter root, an aggregator, and six dynamic bridged
thermostat endpoints. Dynamic endpoint IDs are stored and resumed across
reboots; callbacks validate types, ranges, HVAC modes, and a 2 °C setpoint
deadband before updating the simulated model. Structured logs use
`PHASE2_MATTER_ENDPOINT`, `PHASE2_MATTER_WRITE`,
`PHASE2_MATTER_REPORT`, and `PHASE2_MATTER_COMMISSION`.

This is the primary Apple Home path. The iPhone commissions the ESP32-C6
Matter node directly over BLE and Wi-Fi; the Zemismart M6 participates only in
the separate Zigbee path.

```sh
./scripts/build-profile.sh zigbee-matter build
```

The compiled probe uses the upstream example DAC and commissioning-data
providers. These are development credentials and are unsuitable for a shipped
product. Production attestation, commissioning data, certificate custody, and
Secure Cert provisioning remain Phase 8 hardening work. The ESP-Matter v1.5
tree also emits a known duplicate `SEC_CERT_DAC_PROVIDER` Kconfig warning; the
selected build still resolves to the example provider.

Successful compilation is not interoperability evidence. Issue `#3` remains
open until this exact board is commissioned through an iPhone and Apple TV,
all six zones appear separately, writes and reports are exercised, endpoint
identity survives reboot, and factory-reset scope is verified.

## HomeKit HAP probe

The `zigbee-hap` profile uses the pinned Espressif HomeKit SDK. It creates one
bridge and six bridged thermostat accessories with deterministic serials and
stable AIDs. Writes are validated before reaching the simulated model. Target
temperature updates the heating setpoint in heat mode and the cooling setpoint
in off/cool mode; the ambiguous auto-mode target is rejected by this probe.

Configure development credentials only in the ignored profile configuration:

```sh
./scripts/build-profile.sh zigbee-hap menuconfig
./scripts/build-profile.sh zigbee-hap build
```

Under **VRF bridge application**, set a non-prohibited `xxx-xx-xxx` HAP setup
code and a four-character uppercase alphanumeric setup ID. They are embedded
in the local development image and must not be published, logged, committed,
or reused for production. With missing or malformed credentials the HAP stack
does not start. Partial accessory construction also fails closed.

Issue `#4` remains open until native HAP is paired independently in Apple Home,
all six accessories are exercised, AIDs survive reboot, and removal/reset
behavior is recorded. Commercial native HomeKit distribution remains subject
to Apple's current program and product requirements.

## Build evidence

Recorded with ESP-IDF v5.5.6 on 2026-12-04:

| Profile | Application | Free in 5 MiB slot |
| --- | ---: | ---: |
| `zigbee-probe` | `0x1a2e50` | `0x35d1b0` (67%) |
| `zigbee-matter` | `0x2231c0` | `0x2dce40` (57%) |
| `zigbee-hap` | `0x164b20` | `0x39b4e0` (72%) |

Each SDK profile has its own committed dependency lock. Local SDKs, generated
components, build trees, `sdkconfig` files, setup data, and controller state
remain ignored. Compilation completes the software implementation portion of
issues `#2`–`#4`; it does not close their exact-hardware gates.

## Evidence rule

Tuya manufacturer cluster `0xEF00`, data points, or product-specific mappings
must not be added based on expectation. They require a sanitized capture from
the exact Zemismart gateway and a repeatable request/report mapping. Failed or
partial interviews are evidence and remain attached to the relevant issue.

## Tuya custom-product probe

The portal product `esp32c6-vrf` (PID `v8k4nfzy`) has a canonical 60-DP
definition covering four global fields and eight seven-DP zone blocks. The
complete portal, DP, gateway, pairing, panel, authorization, and release design
is [TUYA_ZIGBEE_PRODUCT_DESIGN.md](TUYA_ZIGBEE_PRODUCT_DESIGN.md).

The definition does not by itself make the current standard-ZCL probe a Tuya
device. The 2026-12-04 portal audit selected **MCU SDK**, offered Tuya
ZTU/ZSU/ZS3L/ZT3L modules, and exposed no ESP32-C6 access hardware or Zigbee
DP-to-ZCL configuration editor. Its generated guide defines a `0x55AA` serial
protocol between the host MCU and module. Therefore:

1. keep the native ESP32-C6 probe for standards-based M6 evidence;
2. select and obtain a supported Tuya Zigbee module for the custom product, or
   obtain written Tuya support for a native ESP32-C6 route;
3. implement the minimal MCU serial adapter for CCM online and zone 1 power,
   setpoint, current temperature, and mode;
4. prove that the exact M6 creates a subdevice and passes bidirectional command
   and report tests; and
5. only then expand to six physical and eight simulated zone slots.

The product remains unreleased. The 60-function count requires additional
stability testing, and no license, credential, firmware key, direct `0xEF00`
frame, or manufacturer-specific mapping is permitted in source without its
respective authorization or evidence gate. Work is tracked by issue `#7`.
