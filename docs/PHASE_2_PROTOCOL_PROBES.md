# Phase 2 protocol probes

Status: **in progress**

Phase 2 evaluates Zigbee alone and two explicit dual-stack builds: Zigbee plus
Matter over Wi-Fi, and Zigbee plus HomeKit HAP over Wi-Fi. They remain separate
firmware profiles before they are connected to the CCM state core. All profiles
use six deterministic simulated zones. No probe controls a real air conditioner.
Native Matter is the required Apple path for the Phase 2 exit. Native HAP is an
optional follow-up and is not a dependency of the Phase 3 state core.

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
hub controls and bidirectional writes/reports remain product-compatibility
evidence, but they do not block the protocol-neutral Phase 3 state core.

On 2026-12-04 the exact board joined the Zemismart M6 on channel 15 and the
touchscreen reported `joined ch 15`. This passes native-radio operation and
network admission. Tuya/Smart Life did not create a subdevice. That result is
expected for this standard-ZCL probe: it has neither an authorized Tuya module
nor the custom product's module firmware and PID path. It must not be treated
as proof of Tuya product presentation and must not be “fixed” with guessed
`0xEF00` frames.

### Unidentified Apple Home nearby accessories

On 2026-12-04, Apple Home's **Add Accessory** flow showed two nearby
temperature accessories while the Zemismart M6 was connected to Apple Home.
They remained visible after the ESP32-C6 was powered off and could not be
paired individually. This excludes the powered-off ESP32-C6 firmware as their
live advertisement source. They may be existing M6-bridged subdevices that are
not commissioned individually, cached discovery candidates, or different
nearby devices; none of those possibilities is validation evidence for this
firmware.

Investigation of these unidentified accessories was dropped by product
decision. No removal or reset is required, and they are excluded from Phase 2
evidence. The selected architecture uses native Matter over Wi-Fi from the
ESP32-C6 directly to Apple Home; Phase 2 Matter acceptance must pass without
relying on an M6 Matter bridge.

## Matter probe

The `zigbee-matter` profile uses ESP-Matter `release/v1.5` and its pinned CHIP
submodule. It creates a Matter root, an aggregator, and six dynamic bridged
thermostat endpoints. Dynamic endpoint IDs are stored and resumed across
reboots; callbacks validate types, ranges, HVAC modes, and a 2 °C setpoint
deadband before updating the simulated model. Structured logs use
`PHASE2_MATTER_ENDPOINT`, `PHASE2_MATTER_WRITE`,
`PHASE2_MATTER_REPORT`, and `PHASE2_MATTER_COMMISSION`. A read-only snapshot
reports commissioning state, fabric count, aggregator endpoint, and all six
zone endpoint IDs. The Matter-only touchscreen panel shows `ready to pair`,
`pairing`, `paired`, or `error`.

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

**Reset Matter** requires a consequence dialog followed by a continuous
three-second hold. It clears the Matter bridge endpoint table and then invokes
`esp_matter::factory_reset()`, clearing Matter fabrics and Matter-managed Wi-Fi
before reboot. The endpoint allocator and bridge table must be
reset together; retaining only the bridge table leaves endpoint restoration in
an inconsistent state. The fixed topology recreates the aggregator and six
zones deterministically as endpoints 1 through 7. Zigbee network state,
CCM/application settings, and unrelated NVS are outside the reset scope. A
one-time startup repair, permitted only before commissioning, clears stale
allocator and bridge metadata left by older firmware. This separation must
remain covered by exact-hardware reset regression testing.

Commissioning QR/manual data is development-only. In a non-release build,
obtain it from the local serial session after `PHASE2_MATTER_READY`; the
firmware prints it only while the node has no Matter fabric. Release builds do
not log onboarding credentials. Do not paste them into issues or PR evidence,
and never commit an unsanitized serial capture.

Successful compilation is not interoperability evidence. Issue `#3` reached
its hardware acceptance gate only after this exact board was commissioned
through an iPhone and Apple Home hub, all six zones appeared separately,
writes and reports were exercised, endpoint identity survived reboot, and the
factory-reset scope was verified.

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

Issue `#4` remains an optional backlog item for independent native-HAP
validation. It does not block Phase 3 or substitute for the required native
Matter validation. Commercial native HomeKit distribution remains subject to
Apple's current program and product requirements.

## Build evidence

Recorded with ESP-IDF v5.5.6; the Matter profile was rebuilt after the final
reset and release-log review on 2026-12-06:

| Profile | Application | Free in 5 MiB slot |
| --- | ---: | ---: |
| `zigbee-probe` | `0x1a35d0` | `0x35ca30` (67%) |
| `zigbee-matter` | `0x252d20` | `0x2ad2e0` (54%) |
| `zigbee-hap` | `0x1a3d00` | `0x35c300` (67%) |

Each SDK profile has its own committed dependency lock. Local SDKs, generated
components, build trees, `sdkconfig` files, setup data, and controller state
remain ignored. Compilation completes the software implementation portion of
issues `#2`–`#4`; it does not close their exact-hardware gates.

The prior image with SHA-256 `9b6baab8…` is rejected: exact-hardware startup
showed that both ESP-Matter v1.5 and its CHIP ESP32 layer assumed a legacy
`nvs_keys` partition while this project uses HMAC-backed NVS. No boot loop
occurred and no NVS, eFuse, or rollback data was erased. Corrective pinned SDK
patches use the registered HMAC security scheme's v2 APIs without disabling
encryption or altering the partition table. The corrected clean build embeds
source revision `9ee96bd` and has SHA-256
`d3cb71b7115b2f458ab3edc92541734e8903c02c0910464139b6cc1362c6747b`.
That image is also rejected: after storage initialization succeeded, CHIP
preserved APSTA mode left by earlier firmware, the unused SoftAP exhausted
internal RAM during beacon allocation, and the device rebooted. The corrected
profile removes SoftAP support and the pinned CHIP helper forces station-only
mode before Wi-Fi starts. Matter commissioning remains BLE to Wi-Fi station.
The clean station-only validation image embeds source revision `5ce1440`, is
`0x24d9a0` bytes, and has SHA-256
`72be4e4befaf7c9c09d1933c87f892faf63b54d949ddbf561db5d04693f568e0`.
That image is rejected: station-only startup reached the CHIP server but AES
DMA descriptor allocation exhausted fragmented internal RAM and aborted.
Cryptography remains unchanged. The corrected profile uses dynamic Wi-Fi
transmit buffers as recommended by ESP-IDF on targets without PSRAM, reserves
one BLE commissioning connection, and reduces only the Matter display's DMA
buffer and LVGL task stack. The clean image embeds source revision `8b45fea`,
is `0x24da40` bytes, and has SHA-256
`25fc9456dc758b250b6075e5bdbc64bd7676b72913ac187da699649964ccb7f3`.
That image is rejected: Matter reached `PHASE2_MATTER_READY` with six distinct
endpoints, but Zigbee initialization exhausted internal memory in `mm_calloc`
and aborted. The dual-stack correction reduces only bounded infrastructure
budgets: Wi-Fi static receive buffers match the receive BA window, LVGL uses a
40 KiB pool, Matter retains only its critical 1 KiB event log, and protocol
task stacks are right-sized. Passive Zigbee retry and report workers start only
after the Zigbee core, and worker-allocation failure now shuts the probe down
without aborting. The 2026-12-05 validation image embeds source revision
`d44dca6`, is `0x24dc00` bytes (2,415,616 bytes), and has SHA-256
`fb3a2d57ecb16ef25c2266ea5dbe5e6ca518b3519480e73dc95ea1f9dcce96fb`.
Exact-hardware validation on 2026-12-05 passed the reboot-loop gate. The image
started Matter endpoints 2–7, retained 71,360 bytes free immediately before
Zigbee startup, started Zigbee endpoints 10–15, and restored its saved Zigbee
network state. It then completed two 60-second Matter and Zigbee simulation
cycles and 122 seconds of observation with a 21,484-byte minimum free heap,
healthy watchdog telemetry, and no reboot, panic, or allocation failure. A
Zigbee report return of `EZB_ERR_NOT_FOUND` remains a reporting/binding
validation item; it did not affect stack stability and is not evidence of a
reboot regression.

## Native Matter exit validation

The required native-Matter checks passed on the exact board on 2026-12-06:

1. rollback and read-only eFuse state were verified before flashing without an
   NVS erase;
2. `PHASE2_MATTER_READY`, six distinct endpoint IDs, a stable runtime,
   and Zigbee rejoin on channel 15;
3. direct Apple Home commissioning using only the private local payload;
4. six independently writable thermostats and at least two 60-second
   simulated-temperature report cycles;
5. fabric, names, and endpoint IDs persisted through power-cycle;
6. the scoped touchscreen reset removed Matter fabric/Wi-Fi state while
   Zigbee and unrelated settings remained;
7. recommissioning and the minimum 15-minute post-commission soak; and
8. only sanitized heap, stack, reset-reason, watchdog, endpoint, and
   command/report evidence is published.

Apple Home exposed all six thermostats and zone-local writes did not cross
between accessories. The scoped reset preserved the channel-15 Zigbee network
and unrelated settings. No commissioning payload, Wi-Fi credential, board
identifier, or unsanitized serial capture is committed. The validated image is
2,436,384 bytes with SHA-256
`e605af789dfcddc47e1c3116f9f4de27fb1f6c7a92b678f284d69b01c15b3e92`.
PR `#5` remains open only for final code/security review and non-author
approval; native HAP and Tuya-module interoperability remain separate backlog
and product-compatibility work.

The 2026-12-04 review also verified that both ecosystem profiles compile and
start the native Zigbee stack. Wi-Fi is mandatory for Matter and CCM: Matter/
CHIP exclusively owns the driver, station interface, and retry lifecycle, while
the application Wi-Fi manager and touchscreen attach to that existing station.
Local Matter reports bypass the controller-write authorization callback, and
pending OTA images are accepted only after UI and protocol startup. The Wi-Fi
setup UI clears transient plaintext password buffers after use. CI checks
profile composition so a later change cannot silently remove either stack.

On 2026-12-05 development image `d250448` verified the mandatory shared-station
path on exact hardware: the ignored developer configuration was inherited by
the Matter profile, the station associated automatically on 2.4 GHz, obtained
IPv4 and IPv6, and used hostname `esp32c6`. Matter/CHIP remained the only Wi-Fi
stack owner. The image completed a six-endpoint 60-second Matter report cycle
with a healthy watchdog and no reset. Zigbee was factory-new in this run; the
M6 permit-join window and subsequent report-route validation were subsequently
completed as part of the Phase 2 exit suite.

## Evidence rule

Tuya manufacturer cluster `0xEF00`, data points, or product-specific mappings
must not be added based on expectation. They require a sanitized capture from
the exact Zemismart gateway and a repeatable request/report mapping. Failed or
partial interviews are evidence and remain attached to the relevant issue.

## Tuya custom-product probe

The portal product `esp32c6-vrf` (PID `v8k4nfzy`) had a reviewed 60-DP export
covering four global fields and eight seven-DP zone blocks. This is
historical portal evidence; the approved release contract now uses six active
zone blocks and treats IDs 147–160 as removable or inactive legacy definitions. The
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
5. only then expand to six physical zone slots; retain eight-slot simulation
   solely as historical stress evidence, not as a product capability.

This authorized-module path remains a product compatibility and release gate,
not a Phase 3 dependency. Do not retry PID-only firmware changes or guessed
manufacturer frames.

The product remains unreleased. The 60-function count requires additional
stability testing, and no license, credential, firmware key, direct `0xEF00`
frame, or manufacturer-specific mapping is permitted in source without its
respective authorization or evidence gate. Work is tracked by issue `#7`.
