# Detailed Design: ESP32-C6 Multi-Zone VRF Bridge

Status: **authoritative**

Target: Waveshare ESP32-C6-Touch-AMOLED-2.16, 16 MB flash, 480×480 AMOLED,
512 KB SRAM, no PSRAM

HVAC backends: Electra ELVCCI-015 / Midea CCM-15 over local HTTP/XML, or an
optional build-time-exclusive Electra Smart cloud backend

## 1. Product definition

The device is a local multi-zone thermostat panel and protocol bridge. It
discovers a CCM controller and its indoor VRF units, presents up to six
enabled zones on the touchscreen, and exposes each enabled zone independently
through Zigbee plus one native Wi-Fi ecosystem.

Three validated firmware profiles are built from the same source:

- `zigbee-matter`: Zemismart-compatible Zigbee end device plus native Matter
  bridge over Wi-Fi.
- `zigbee-hap`: Zemismart-compatible Zigbee end device plus native HomeKit HAP
  bridge over Wi-Fi.
- `zigbee-probe`: diagnostic Zigbee image used to capture and validate the
  gateway's interview, attributes, reports, and any required Tuya behavior.

The product-default Apple ecosystem path is `zigbee-matter`: the ESP32-C6 is
commissioned directly into Apple Home as a native Matter-over-Wi-Fi bridge.
The Zemismart M6 is used only as the Zigbee coordinator and is not an Apple
Home or Matter bridge for this product. `zigbee-hap` remains an optional
alternative firmware profile, not the default Apple integration.

Matter and HAP are separate builds because simultaneous Matter, HAP, Zigbee,
Wi-Fi, CCM, and LVGL operation does not provide a safe RAM margin on this
no-PSRAM ESP32-C6. Switching profiles requires serial flashing and an explicit
reset of protocol-specific commissioning state. Cross-profile OTA is not
supported.

This device is not a Zigbee coordinator or router. The Zemismart M6 remains
the coordinator and the ESP32-C6 is a mains-powered, non-sleepy Zigbee End
Device.

## 2. Scope and limits

The CCM status model contains slots `p00` through `p63`. Firmware discovers
and records all 64 slots but exposes at most six enabled zones in version 1.
The target installation contains six indoor units and must be configured by
discovery rather than manually entering six indexes.

Version 1 includes:

- automatic, read-only CCM discovery with manual IP/hostname fallback;
- indoor-unit enumeration, review, naming, room assignment, and selection;
- local control and confirmed status for six enabled zones;
- independent thermostat exposure per enabled zone over Zigbee and either
  Matter or HAP;
- Wi-Fi, CCM, Zigbee, Matter/HAP setup, diagnostics, and scoped recovery;
- two OTA application slots with rollback.

Version 1 does not include multiple display coordination, ESP-NOW, local voice
control, or more than six active zones. The default CCM image contains no cloud
control. An optional cloud-dependent Electra Smart image is governed by
[ELECTRA_SMART_SUPPORT_PLAN.md](ELECTRA_SMART_SUPPORT_PLAN.md) and requires its
own security, live-account, resource, and release gates.

## 3. Safety and resource invariants

1. Reuse the verified Waveshare BSP for PMIC, display, and touch.
2. LVGL uses partial rendering. A full 480×480 RGB565 framebuffer is forbidden.
3. Every LVGL call follows the existing `Lvgl_lock` ownership contract.
4. UI, Zigbee, Matter, and HAP callbacks never perform CCM network I/O.
5. Exactly one `Ccm15Worker` owns all CCM HTTP traffic.
6. All network input is length-bounded and validated before conversion.
7. Confirmed state is separate from requested state. No transport reports a
   requested value as actual until CCM readback confirms it.
8. Queues, zone registries, scan results, parsers, and event histories have
   compile-time bounds.
9. Production images never contain developer Wi-Fi credentials or shared
   commissioning secrets.
10. Secure Boot and flash encryption remain deferred until a production key
    and recovery design is approved.

## 4. Architecture

```text
Touch UI ───────┐
Zigbee endpoints├── HvacCommandQueue ── Ccm15Worker ── CCM-15
Matter endpoints│                              │
HAP accessories ┘                              ▼
                         ZoneRegistry / confirmed state
                           │       │       │       │
                           UI    Zigbee  Matter    HAP
```

Only the adapter compiled for the selected native Wi-Fi profile is started.
All adapters consume the same immutable confirmed-state snapshots and submit
typed commands through the same bounded queue.

### 4.1 Boot order

Common boot performs board initialization, encrypted NVS initialization,
profile validation, LVGL startup, and the minimal setup/status UI.

For `zigbee-hap`:

1. Start touchscreen Wi-Fi provisioning or reconnect saved Wi-Fi.
2. Discover CCM and configure zones.
3. Start HAP and its bridged accessories.
4. Start Zigbee and CCM control services.

For `zigbee-matter`:

1. Start minimal UI and Matter BLE commissioning.
2. Attach CCM and touchscreen setup to Matter/CHIP's existing Wi-Fi station.
3. Connect using an existing touchscreen/development network or let Matter
   commissioning provision the station and add the first fabric.
4. Stop commissioning BLE and release its memory.
5. Discover CCM and configure zones.
6. Create Matter bridged endpoints, then start Zigbee and CCM control.

CCM or ecosystem setup may be deferred. Unconfigured control paths remain
disabled and no fabricated HVAC state is exposed.

## 5. CCM discovery and protocol

### 5.1 Controller discovery

After Wi-Fi is available, setup tries the saved endpoint first, then supported
local advertisements or known hostnames. An explicit user action may start a
rate-limited scan of the directly connected IPv4 subnet. The scanner uses a
small fixed concurrency limit, short deadlines, and only read-only status
requests. A candidate is accepted only when its XML and `pXX` records pass the
CCM validator. The user must confirm the selected controller. Manual validated
IPv4 or hostname entry is always available.

Discovery never calls a control endpoint, never crosses the local subnet, is
cancellable, and never logs credentials or authenticated URLs. Plaintext CCM
HTTP is trusted only on an isolated or otherwise trusted local IoT network.

### 5.2 Indoor-unit enumeration

The initial contract is:

```text
GET /status.xml
GET /ctrl.xml?id=<XX>&p=<0|1>&t=<17..30>&m=<mode>&f=<fan>
```

The status response contains `p00` through `p63`, each expected to contain one
exact-length 16-hex-character record. The parser rejects oversized responses,
invalid XML, duplicate fields, invalid hex, wrong record lengths, and values
outside verified ranges.

Empty-slot sentinels and every used record nibble must be verified against the
physical ELVCCI-015. A new slot requires two consistent successful reads before
it becomes discovered. The UI classifies records as new, enabled, discovered
but disabled, previously configured but missing, or invalid.

Status-to-internal mode mapping and internal-to-command mode mapping are
separate tables because CCM read and write codes may not be symmetric. Both
tables require live test vectors before control is enabled.

### 5.3 Serialized worker

One FreeRTOS worker owns reads and writes. A normal status request updates all
zones. The worker prefers pending commands but schedules fairly so one zone
cannot starve another. Pending commands are coalesced per zone and field. After
a successful write, the worker reads status and only confirms completion when
the target zone reflects the request. Timeouts and mismatches publish failure
without altering confirmed state.

### 5.4 Development validation environment

A physical CCM controller is not currently available. CCM discovery, parsing,
control, confirmation, timeout, and recovery work therefore uses the
deterministic Phase 4 Python emulator for both supported dialects. The emulator
is the required development and CI backend, not evidence of physical
ELVCCI-015 interoperability. Phase 7 remains blocked on live hardware and must
repeat the protocol-map, timing, sentinel, and six-zone acceptance gates before
release.

The optional Electra Smart backend may be developed against the production
service only through an explicit, attended login. The current validation
account is expected to enumerate three AC units. No phone number, OTP, token,
SID, device identifier, or unsanitized response may enter source control, CI,
or ordinary logs; deterministic automation uses sanitized fixtures.

## 6. Zone model and persistence

`ZoneRegistry` has fixed capacity for 64 discovered slots and six enabled
zones. Each enabled zone has a stable, generated `ZoneId` and stores:

```cpp
struct ZoneState {
    ZoneId id;
    uint8_t ccm_index;
    bool enabled;
    bool initialized;
    bool online;
    bool stale;
    bool missing;
    bool power;
    HvacMode confirmed_mode;
    FanMode confirmed_fan;
    int16_t confirmed_setpoint_centi_c;
    int16_t local_temperature_centi_c;
    uint32_t confirmed_version;
    int64_t last_success_us;
    esp_err_t last_error;
};
```

Requested fields, command ID, origin, deadline, and result are stored
separately. `HvacCommand` always carries a `ZoneId`, monotonic sequence number,
origin (`Ui`, `Zigbee`, `Matter`, or `Hap`), field mask, and requested values.

Encrypted application NVS persists controller binding, zone IDs, CCM indexes,
names, rooms, enabled selections, favorite zone, and protocol endpoint/accessory
assignments. A DHCP address change never changes identities. Selecting another
physical CCM starts an explicit review/remapping flow. A configured slot that
disappears stays registered and offline until explicitly removed.

## 7. Protocol exposure

### 7.1 Zigbee

One Zigbee ZED exposes one persisted HA thermostat endpoint per enabled zone,
initially from endpoint range 10–15. Candidate clusters are Basic `0x0000`,
Identify `0x0003`, Time `0x000A`, OTA client `0x0019`, Thermostat `0x0201`,
Fan Control `0x0202`, and Thermostat UI Configuration `0x0204`.

Endpoint writes map to a single `ZoneId`; reports use confirmed state only.
Zone selection is completed before initial pairing. Endpoint-set changes after
pairing require an explicit apply-and-recommission flow unless testing proves
the Zemismart gateway reliably re-interviews dynamic changes.

The mandatory compatibility gate pairs six endpoints with the exact Zemismart
M6 and proves that Smart Life exposes six independently controllable zones. If
the hub only exposes the first endpoint, capture the interview and traffic and
evaluate the supported Tuya module/coprocessor product path. Never invent
`0xEF00` frames, DP numbers, or silently reduce the product to one Zigbee zone.

Tuya product `esp32c6-vrf` (PID `v8k4nfzy`) uses custom DP IDs 101–146:
four global inventory/CCM DPs and seven DPs for each of six stable zone
slots. The previously exported IDs 147–160 are legacy definitions and must be
removed before release where the portal permits, or kept inactive and reserved
if PID compatibility prevents removal. The allocation, portal configuration, pairing, authorization, gateway
conversion, panel behavior, and release gates are normative in
[TUYA_ZIGBEE_PRODUCT_DESIGN.md](TUYA_ZIGBEE_PRODUCT_DESIGN.md). The DP model is
approved. The portal audit selects MCU SDK and offers supported Tuya Zigbee
modules with a generated serial DP protocol; it offers no ESP32-C6 access
hardware or gateway DP↔ZCL editor. The module/coprocessor path is not considered
implemented until its exact M6 hardware gate passes.

### 7.2 Matter

The Matter build is a native Matter bridge: endpoint 0 is the root, endpoint 1
is the aggregator/bridge, and each enabled zone is a stable bridged thermostat
endpoint. Dynamic endpoint IDs are persisted and never reassigned. Missing
zones remain present but unavailable. The descriptor parts list is updated
when the user explicitly adds or removes a zone.

The Zemismart M6 may independently bridge paired Zigbee subdevices into Apple
Home, and a 2026-12-04 field observation found two nearby temperature
accessories while the M6 was connected. They remained visible with the
ESP32-C6 powered off and could not be paired individually, excluding this
firmware as their live source. Any M6 path is not a supported product
integration, and investigation of the unidentified accessories is out of
scope. Acceptance requires commissioning this ESP32-C6 directly, verifying
its Matter node and six bridged zones in Apple Home, and proving operation
without relying on an M6-provided Matter bridge.

Wi-Fi is mandatory in this profile because it carries both Matter and CCM
traffic. Matter/CHIP is the sole owner of the station driver, network interface,
and retry lifecycle. The touchscreen and optional ignored developer credentials
reuse that station; they do not initialize another stack or enable SoftAP.
Matter commissioning through BLE may add or replace the station network. Setup
codes are per device, shown only during commissioning, and excluded from logs
and diagnostics.

### 7.3 HomeKit HAP

The HAP build is a HomeKit bridge with one stable bridged accessory per enabled
zone. Each zone exposes Heater/Cooler, temperatures, current/target HVAC state,
active state, availability, and the fan characteristic validated during Apple
testing. Dry mode remains accurate on the panel; it is not silently mapped to
an incorrect HAP mode.

Initial development uses Espressif's open HomeKit SDK and is explicitly
uncertified. Commercial distribution requires the later Apple MFi workstream.

## 8. UI, status, and recovery

The touchscreen provides first-run wizards, a Setup Hub, a paged 2×2 zone
dashboard, per-zone thermostat controls, protocol pairing, diagnostics, and
scoped resets. The full behavior is normative in [UI_UX_DESIGN.md](UI_UX_DESIGN.md).

Confirmed, requested, waiting, stale, offline, and error states are visibly
distinct and never rely on color alone. Controls are disabled before the first
valid snapshot and while a zone is stale or offline. Values may remain visible
with their age.

Reset scopes are independent: restart, CCM settings, HAP Wi-Fi, Matter fabric
and network, HAP pairings, Zigbee network, and complete factory reset. Settings
requires a two-second long press. Scoped destructive actions require a
three-second hold; full reset requires five seconds and a consequence screen.

## 9. Security and update policy

Wi-Fi and CCM credentials live only in encrypted NVS. Logs redact passwords,
setup codes, Zigbee keys, full URLs containing credentials, and private network
payloads. Release builds fail if developer credentials are compiled in.

The two 5 MB OTA slots and bootloader rollback remain. A new image is marked
valid after local board, display, NVS, and profile initialization; external CCM
or gateway availability must not cause endless rollback. Product OTA transport,
signature policy, and production trust provisioning remain gated by
[SECURITY_HARDENING_TODO.md](SECURITY_HARDENING_TODO.md).

## 10. Diagnostics and observability

Expose sanitized firmware/profile information, uptime/reset reason, IP and
hostname, RSSI, CCM latency and last result, zone counts, Zigbee join/channel/
link state, Matter fabric count or HAP paired state, free/minimum heap, largest
block, and stack high-water marks. Never expose setup codes, passwords, keys,
or raw authenticated requests.

Counters distinguish transport, HTTP, XML, validation, confirmation, queue,
and protocol errors. Long-lived tests monitor watchdogs, allocation failures,
progressive heap loss, and radio reconnect behavior.

## 11. Acceptance criteria

- The target CCM is automatically located or manually configured.
- The installation's six indoor units are discovered without manual indexes.
- Up to six zones can be enabled; excess discovered slots remain discoverable
  but cannot be enabled until another zone is disabled.
- Zone identities and names survive reboot, DHCP changes, and CCM outages.
- Missing units stay exposed as offline and recover without recreation.
- Every UI or ecosystem command reaches the correct CCM index and is confirmed
  by a later read.
- Six independent accessories appear in HAP or Matter.
- The Zemismart M6 exposes six independent Zigbee zones, or the compatibility
  gate records the precise evidenced Tuya work required. For the custom Tuya
  product, the selected Tuya module must present the PID, the M6 must create the
  subdevice, and the MCU serial adapter must pass the minimal and multi-zone
  gates in the Tuya product design.
- UI and protocol callbacks never block on CCM I/O.
- Wi-Fi, CCM, or gateway loss does not reset or freeze the panel.
- No secrets appear in normal, debug, crash, or commissioning logs.
- Six-zone mixed-load tests retain documented heap and stack margins.
- OTA rollback and the checksum-verified development-board restore remain
  viable until a later irreversible security phase replaces them.
