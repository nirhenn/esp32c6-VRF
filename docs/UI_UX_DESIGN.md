# UI/UX design: multi-zone VRF bridge

Status: **authoritative**

Display: 480×480 AMOLED with capacitive touch

## 1. Experience goals

The UI must let a resident understand and control six zones without knowing
CCM indexes or protocol terminology. Setup must remain possible without a
serial console. Requested settings must never look confirmed before CCM
readback. Every fault must identify the affected subsystem and a safe next
action.

Initial language is English and temperature is Celsius. Strings remain
localization-ready. Minimum primary touch target is 48×48 pixels. Icons always
have labels or equivalent text; color is never the sole status signal.

## 2. Navigation

The normal home is a paged zone dashboard. Tapping a zone opens its thermostat
detail. Visible Back, Previous, and Next controls provide all primary
navigation; swipe may supplement but never replace them.

The Setup Hub is entered by holding the visible `Setup · Hold 2 s` dashboard
control for two seconds.
It contains Network, CCM & Zones, Zigbee, Matter or HomeKit, Display, Device,
Diagnostics, and Recovery cards. Each card shows `Not configured`,
`Connecting`, `Ready`, `Attention`, or `Offline`, the last successful event,
and one relevant action.

The build profile is visible but cannot be changed on-screen because changing
between HAP and Matter requires another firmware image and protocol reset.

### 2.1 Persistent Wi-Fi status and setup

Every production screen reserves the right side of its existing header for a
labelled Wi-Fi control. It shows Off, Not configured, Scanning, Connecting,
Attention, or connected signal strength (zero through four bars); color is
supplementary. Tapping it opens the Wi-Fi status screen. The Idle screen still
consumes its first wake touch, so the control becomes actionable after wake.

The status screen shows the enabled state, SSID, security, RSSI, hostname,
IPv4 and assigned IPv6 addresses, and a plain-language last error. It provides
Change network, Reconnect, guarded Forget network, and guarded Wi-Fi Off. Off
persists across reboot but retains credentials and all Matter, Zigbee, CCM, and
zone state. Forget clears only the saved station network and prevents compiled
developer fallback credentials from silently reconnecting.

Change network performs a bounded active 2.4 GHz scan, deduplicates SSIDs,
sorts the strongest first, and displays at most 20 rows. WPA1 and WEP remain
visible but disabled. Password entry is masked, reveals only while held, and
always provides Back and Cancel; open networks require an explicit warning and
confirmation. Credentials never enter the shared UI model or logs and their
transient buffers are cleared after submit or cancel. Matter builds perform
station changes on the CHIP work queue and keep Matter fabrics and endpoint
identities outside the Wi-Fi credential lifecycle.

## 3. First-run setup

### 3.1 Matter build

This is the product-default Apple Home profile. Commissioning is directly
between Apple Home and the ESP32-C6 over Matter; the Zemismart M6 remains only
the separately configured Zigbee coordinator.

1. Welcome and profile explanation.
2. Matter QR/manual code and commissioning progress: BLE advertising,
   commissioner connected, Wi-Fi configured, fabric added, operational.
3. Find CCM automatically or enter a validated address manually.
4. Confirm controller and scan all 64 unit slots.
5. Review discovered units, edit names/rooms, and enable up to eight.
6. Create Matter bridged endpoints and show completion/refresh guidance.
7. Pair the multi-endpoint Zigbee device with Zemismart.
8. Review system summary and enter the dashboard.

Wi-Fi is mandatory for both Matter transport and CCM access. Matter/CHIP owns
the single station driver and network interface, while the touchscreen
SSID/password flow attaches to that existing station and remains available in
this profile. Apple commissioning may provision or replace the same station
network. The firmware must never start a second Wi-Fi interface or switch to
AP/APSTA mode. Setup codes are revealed only during commissioning and hidden
afterward.

### 3.2 HAP build

1. Welcome and development-HAP explanation.
2. Scan Wi-Fi, select SSID, enter password, and show IP/hostname result.
3. Find and confirm CCM, then discover and select zones.
4. Show per-device HomeKit QR/manual code and pairing progress.
5. Pair the multi-endpoint Zigbee device with Zemismart.
6. Review system summary and enter the dashboard.

Password entry is masked with temporary press-to-reveal. The password is
cleared from UI memory after submission and never redisplayed. The HAP setup
screen identifies the development implementation as uncertified.

CCM or protocol setup may be deferred. The dashboard then shows an actionable
setup banner and disables unavailable control paths.

## 4. CCM and zone discovery

The `CCM & Zones` flow contains:

1. `Find controller`, progress, Cancel, and `Enter address manually`.
2. Candidate list showing address, response status, and detected-unit count.
3. User confirmation before binding to a controller.
4. Two-pass unit scan and classification.
5. Zone review and activation.

Each discovered row shows CCM slot, generated or edited name, optional room,
current temperature/mode when valid, status, and enabled toggle. Default names
are `AC 01` through `AC 64`. The top summary shows detected, online, enabled,
and missing counts separately.

All valid units are shown. Enabling the ninth unit explains the eight-zone
limit and requires another selection to be disabled. New units require review;
they are not published automatically. A previously configured missing unit
remains in the list as offline. Removal is explicit and explains the effect on
ecosystem room assignments.

Zone selection should finish before Zigbee/HAP pairing. A later endpoint-set
change displays whether Zigbee recommissioning or ecosystem refresh is needed.

## 5. Zone dashboard

Display four cards per page in a 2×2 grid. For six enabled zones there are two
pages. Each card shows:

- zone name;
- confirmed room temperature;
- confirmed target temperature;
- power/mode;
- pending indicator where applicable;
- online, stale, missing, or fault label.

The footer shows page number, enabled/online counts, Previous/Next controls,
and a compact connectivity summary for Wi-Fi, CCM, Zigbee, and Matter/HAP.
There are no all-zone commands in version 1.

## 6. Zone thermostat detail

The detail screen shows confirmed room temperature as the primary value,
confirmed target, power, mode, fan, last CCM update, and connectivity status.
Temperature initially changes in 1 °C steps, matching the known CCM contract.
Finer steps require live capability evidence.

Supported modes are Off, Auto, Cool, Heat, Fan, and Dry. Unsupported controls
are disabled from discovered capability data rather than hidden unexpectedly.

### 6.1 State semantics

- **Waiting:** no valid snapshot; values are placeholders and controls disabled.
- **Confirmed:** normal presentation.
- **Requested:** proposed field is separately accented and labeled `Sending…`;
  the previous confirmed value remains identifiable.
- **Rejected/timeout:** requested styling clears, confirmed value remains, and
  a non-blocking error offers Details/Retry.
- **Stale:** last values remain dimmed with age; controls disabled.
- **Offline/missing:** explicit label, last update, and Details/Retry; no command
  is silently queued.

External changes update the confirmed controls and show a subtle source-neutral
notification. Pending state is scoped to one zone and never changes another
zone's card.

## 7. Pairing screens

### 7.1 Zigbee

Instructions say: open the M6 in Smart Life/Tuya, choose Add Sub-device, then
start joining on the display. Show `Not joined`, `Opening join window`,
`Searching`, `Joined—configuring`, `Ready`, or `Failed/timed out`. Provide
Retry and Cancel. Advanced details include coordinator identity, channel, link
quality, and last report. `Leave network` is a separate destructive action.

If all enabled endpoints do not appear separately, show compatibility status
rather than claiming success merely because the radio joined.

For the custom Tuya product, radio join is also insufficient. Completion
requires the M6 to recognize the configured PID, create the Tuya subdevice,
load the intended conversion configuration, and complete a command/report
round trip. The Tuya/Smart Life panel requirements and unavailable-zone
behavior are defined in
[TUYA_ZIGBEE_PRODUCT_DESIGN.md](TUYA_ZIGBEE_PRODUCT_DESIGN.md).

### 7.2 Matter

Show QR/manual code only in the commissioning flow. Display BLE advertising,
commissioner connection, network provisioning, fabric addition, and operational
states. Completion hides the code. Resetting fabrics/network is separate from
Zigbee, CCM, and full reset.

The UI must not describe or offer Zemismart-mediated Apple Home setup. If
duplicate accessories appear through an M6 Matter bridge, diagnostics directs
the user to isolate that external bridge path while preserving ESP32-C6 Matter
fabrics and Zigbee pairing as separate reset scopes.

### 7.3 HomeKit

Require working Wi-Fi, then show QR/manual code, unpaired/pairing/paired state,
and development certification notice. Removing HAP pairings does not clear
Wi-Fi, CCM, or Zigbee unless full reset is chosen.

## 8. AMOLED idle and accessibility

After 30 seconds without input, dim to approximately 10–15% and show a glance
view. After 60 seconds, turn the display off when target-hardware validation
proves the CST92xx remains powered and reliably wakes it; otherwise remain in
Dim as the safe fallback. The glance displays the favorite zone's
room/target/mode plus aggregate offline or fault count. The favorite is
user-selectable. Static elements shift a few pixels periodically. Backgrounds
are predominantly black and large persistent white areas are avoided.

The first touch wakes the panel and is consumed, so it cannot activate a hidden
control. After less than five minutes Off it returns to the prior screen; after
five minutes it returns Home. Brightness and idle timeout are configurable. A
0.6-second long press on Idle opens the displayed zone, with a visible
alternative always available. Motion is brief and restrained to protect
rendering and memory budgets. The supplied darkened wallpaper is used on the
screens identified by the accepted guide and can be disabled under Display.

## 9. Diagnostics

Read-only diagnostics show firmware/build/profile, uptime/reset reason,
partition state, hostname `esp32c6`, IP/RSSI, CCM endpoint and sanitized result,
detected/enabled/online counts, per-zone last update, Zigbee join/channel/link,
Matter fabric count or HAP paired state, free/minimum heap, largest block, and
task stack health. Never show passwords, setup codes, keys, or authenticated
URLs.

Safe actions include retry CCM and navigation to a scoped recovery flow.

## 10. Reset and recovery interaction

Available actions are restart, reset CCM settings, reset HAP Wi-Fi, reset
Matter fabrics/network, remove HAP pairings, leave Zigbee, remove a zone, and
full factory reset. Each screen states exactly what is cleared and preserved.

Settings requires a two-second long press. A scoped destructive action requires
a consequence screen and three-second press-and-hold confirmation. Full reset
requires a consequence screen and five-second hold. Restart never clears data.

## 11. UI implementation contract

An immutable `UiModel` combines zone snapshots, requested commands, setup,
network, pairing, profile, fault, and timestamp state. LVGL callbacks submit
typed actions to bounded queues; they never call radio, network, NVS, or CCM
APIs. The controller updates only widgets whose model fields changed and does
not recreate screens or refresh all scan rows on a fixed timer.

Widget trees are reused. Wi-Fi and CCM scan results are bounded. Font glyphs
and icons are flash-resident. All LVGL access uses the existing display lock.

## 12. UX acceptance tests

- Complete Matter and HAP setup without a serial console.
- Discover and name the target six units, and reject a ninth enabled selection.
- Distinguish requested from confirmed state without instruction.
- Identify which zone is being controlled on every screen.
- Recover from wrong Wi-Fi, unavailable CCM, malformed scan, interrupted
  pairing, gateway outage, stale state, command timeout, reboot mid-setup, and
  a missing zone.
- Preserve unrelated configuration through every scoped reset.
- Verify 48-pixel targets, wake-touch consumption, high contrast, label-based
  status, page navigation, idle dimming, and pixel shifting on hardware.
