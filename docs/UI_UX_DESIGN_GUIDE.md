# UI/UX design guide: multi-zone VRF bridge

Status: **proposed** — implementation guide for the touchscreen UI.
Recorded: **2026-12-06**

This guide supplements the authoritative [UI/UX design](UI_UX_DESIGN.md). It
turns the wireframes in [`ui/`](ui/README.md) and that specification into
rules that design, firmware, and review apply the same way. Where the two
disagree, section 14 lists the delta; until a delta is closed, the
specification wins.

## 1. Purpose and scope

This guide is the single design reference for the 480 × 480 AMOLED
touchscreen. Smart Life, Apple Home, and HomeKit apps are out of scope except
where the panel must explain them.

| Source | What it governs |
| --- | --- |
| [`UI_UX_DESIGN.md`](UI_UX_DESIGN.md) (authoritative) | Experience goals, navigation, state semantics, pairing, reset rules |
| [`DDD_ESP32-C6_VRF_Multi-Zone_Bridge.md`](DDD_ESP32-C6_VRF_Multi-Zone_Bridge.md) | Zone registry limits, confirmed-state contract, protocol scopes |
| [`ELECTRA_SMART_SUPPORT_PLAN.md`](ELECTRA_SMART_SUPPORT_PLAN.md) | How the Electra Cloud backend must be described |
| [`ui/wireframes/`](ui/wireframes/) and [`ui/canvas/`](ui/canvas/) | Layout, visual system, gestures, and copy for eleven screens |

**How to use it.** Designers start from sections 2, 6, and 8. Firmware
engineers start from sections 7, 9, and 12. Reviewers use the checklist in
section 13.

## 2. Design principles

Every screen decision traces back to one of these six principles. When two
conflict, the lower number wins.

1. **Never show a request as a fact.** A setpoint, mode, or fan change is
   shown as *Sending…* until the CCM (or Electra Cloud) reads it back. The last
   confirmed value stays visible beside it.
2. **Safe by default.** Destructive actions need a consequence screen and a
   press-and-hold. One touch never clears data, and the touch that wakes the
   panel never activates anything.
3. **Readable in a glance from two metres.** Room temperature is the largest
   number on any zone screen. Each card answers: which zone, how warm, is it
   doing what I asked.
4. **No hidden navigation.** Every gesture has a visible equivalent. Swipe and
   long-press speed up navigation; Back, Previous, and Next stay on screen.
5. **Status is words, not colour.** Every coloured state carries a label
   (Ready, Sending…, Offline). Colour reinforces; it never carries meaning
   alone.
6. **Respect the panel.** Dark grounds, no large static white areas, timed Dim
   and Off states, and pixel shift on the idle glance.

## 3. Hardware and platform constraints

| Item | Value | Design consequence |
| --- | --- | --- |
| Board | Waveshare ESP32-C6-Touch-AMOLED-2.16, 16 MB flash | One fixed layout; no responsive breakpoints |
| Panel | 480 × 480 px CO5300 AMOLED | Square canvas; black pixels emit no light, so dark grounds save power and burn-in |
| Touch | CST92xx capacitive | Single-finger gestures only; must stay powered in Off to wake the panel |
| Power | AXP2101 PMIC | Keeps the touch rail alive while the panel sleeps |
| UI stack | LVGL v9 under the existing display lock | Flash-resident fonts and icons; no runtime image decoding beyond the wallpaper |
| Radio | ESP32-C6, 2.4 GHz Wi-Fi only; Zigbee on 802.15.4 | Wi-Fi screens filter to 2.4 GHz; one station interface, never AP mode |
| Firmware layout | Two 5 MiB OTA slots; Phase 1 image 0x164360 bytes (72% of a slot free) | Glyph sets and the wallpaper must fit the budget in [`PHASE_1_RESOURCE_BASELINE.md`](PHASE_1_RESOURCE_BASELINE.md) |

The ecosystem profile (Zigbee + Matter or Zigbee + HomeKit) and the HVAC
backend (local Electra ELVCCI-015 / Midea CCM-15, or Electra Smart Cloud) are
fixed at build time. The UI shows both
but never offers to change them.

## 4. Information architecture and navigation

Home is the hub. Everyday control is at most two taps away (Home → Zones →
Zone detail), and configuration sits behind one 2-second hold.

![Navigation map: Idle, Home, Zones and Zone detail on the top row; Setup hub and six setup screens below](ui/diagrams/navigation-map.png)

The top row is the resident's path; the bottom row is the installer's. Device,
Diagnostics, and Recovery share the Setup hub with the protocol screens; only
Recovery is drawn. Back on every screen returns to its parent, and Home tiles
also open Wi-Fi, HVAC, Zigbee, and Matter directly.

## 5. Interaction model

The panel uses five touch inputs. Each has one meaning everywhere and a
visible fallback.

| Input | Meaning | Threshold | Where | Visible fallback |
| --- | --- | --- | --- | --- |
| Tap | Activate a control | Movement under 10 px | Everywhere | — |
| Swipe right → left | Next zone or page | Horizontal travel over 50 px and 1.5× the vertical travel | Zone detail, Idle glance | Next › button |
| Swipe left → right | Previous zone or page | Same | Zone detail, Idle glance | ‹ Previous button |
| Long press | Open the zone shown | 0.6 s, movement under 10 px; a bar fills while held | Idle glance | Wake, then tap the zone |
| Press and hold | Enter Setup, confirm a reset | 2 s for Setup, 3 s for a scoped reset, 5 s for a full reset | Home, Recovery | None: the hold is the confirmation |

- **Targets:** every primary control is at least 48 × 48 px; segmented buttons
  are 48–56 px tall. Keyboard keys (50 px tall, at least 38 px wide) are the
  one accepted exception.
- **Wake touch:** the first touch in Dim or Off only wakes the panel. It is
  consumed on release, so it cannot press, swipe, or long-press anything.
- **Feedback:** a control responds on press within one frame. A command shows
  *Sending…* at once; no spinner appears without a label. Zone paging wraps
  from zone 10 to zone 1.
- **No global gestures:** no edge swipe, two-finger gesture, or swipe-down
  shade. Swipe works only on screens that hold a sequence of zones.

## 6. Visual system

The look is an instrument panel: true-black ground, cool white type, flat
cards, and a small set of meaning-bearing colours. All values are the tokens
used in the wireframes.

### 6.1 Surface and text tokens

| Token | Value | Use |
| --- | --- | --- |
| `bg` | #000000 | Screen ground; setup and pairing screens |
| `surface` | #12161B (on wallpaper: rgba 12,15,20 at 78%) | Cards, tiles, secondary buttons |
| `surface-2` | #1A2028 | Stepper buttons, keyboard keys |
| `border` | #232A33 (on wallpaper #2A313B) | 1 px card and button outlines |
| `text` | #F2F4F7 | Primary text and numbers |
| `text-muted` | #98A2B3 (on wallpaper #B4BCC8) | Labels, captions, secondary lines |
| `primary` | #E8EEF6 fill, #0A0D12 text | The one primary action per screen |

### 6.2 Status palette

Each status is a pill: a dot plus a word, coloured on a dark tint of the same
hue.

| Status | Text | Tint | Used for |
| --- | --- | --- | --- |
| Ready / Online / Connected | #7BE0A3 | #0F2A1C | Healthy subsystem or zone |
| Sending… / Attention | #FFC266 | #3A2A0C | Pending command, needs review |
| In progress / Connecting | #7DB8FF | #0E2238 | Pairing, scanning, joining |
| Offline / Missing / Failed | #FF8A8A | #3A1414 | Lost zone or subsystem; destructive outline |
| Not configured / Scoped | #A7B0BC | #1C2026 | Neutral, not yet set up |

Pending items also get a dashed amber outline; offline cards get a dashed red
outline, a second cue for colour-blind users.

### 6.3 Mode colours

Cool #6CB4FF · Heat #FF9A4D · Auto #B9A6FF · Dry #6FD3C7 · Fan #C9D1DB ·
Off #98A2B3. The selected mode button is filled with its colour and dark text;
the mode word is always printed.

### 6.4 Typography

Inter, with tabular numerals wherever a number can change. Minimum size 12 px.

| Role | Size / weight | Example |
| --- | --- | --- |
| Idle temperature | 112 / 300 | 24.5° |
| Zone room temperature | 72 / 600 | 24.5° |
| Target value | 44 / 600 | 23° |
| Card temperature | 40 / 600 | 25.0° |
| Screen title | 20 / 700 | Zones |
| Card name | 15 / 600 | Living Room |
| Body, list rows | 14–15 / 500 | HomeNet · 2.4 GHz |
| Labels, segments | 13 / 600 | Cool |
| Captions, pills | 12 / 500–600 | −58 dBm |

### 6.5 Layout, shape, and icons

- **Spacing:** 16 px outer padding; 12 px between sections; 6–10 px inside
  groups.
- **Radii:** 16 px cards, 14 px buttons, 12 px segments and rows, full pills.
- **Icons:** 2 px stroke line icons at 18–22 px, always next to a word.
- **Wallpaper:** the sunset photo (from [`image/`](../image/)), darkened by a
  55→78% black gradient on Home, Zones, and Zone detail, and 84→90% on the Dim
  glance. Setup and pairing screens stay pure black. The Display screen can
  switch the wallpaper off.

## 7. State semantics and status vocabulary

A zone value is in exactly one of six states, each with one fixed
presentation. These follow §6.1 of the specification.

| Zone state | Trigger | Values shown | Controls | Presentation |
| --- | --- | --- | --- | --- |
| Waiting | No valid snapshot since boot | Placeholders (—) | Disabled | Muted text, no pill colour |
| Confirmed | Readback matches | Confirmed values | Enabled | Normal; green Online pill |
| Sending… | User changed a field | Requested value in amber, confirmed value labelled beside it | Enabled; a newer request replaces the pending one | Amber dashed outline, *Sending…* label, footer says what is being sent |
| Rejected / timeout | No matching readback in time | Confirmed value only | Enabled | Amber clears; a non-blocking message offers Details and Retry |
| Stale | Snapshot older than the freshness limit | Last values dimmed, with their age | Disabled | Grey *Stale · 2 min* label |
| Offline / missing | Unit stops answering | Last known value, dimmed | Disabled; nothing is queued | Red dashed outline, *Offline · last seen 12 min ago*, Retry |

Pending state belongs to one zone and one field; it never changes another
zone's card. A change made from Apple Home, Smart Life, or the unit's remote
updates the confirmed value and shows a short, source-neutral notice.

**Subsystem vocabulary.** Wi-Fi, HVAC link, Zigbee, Matter / HomeKit, and
Diagnostics cards use exactly five words: Not configured, Connecting, Ready,
Attention, Offline. Pairing steps add In progress and Failed. No other status
words appear on the panel.

**Electra Cloud honesty.** With the Electra backend, the HVAC card reads
*Electra Smart · cloud* and notes that it needs internet and that the cloud
accepting a command is not proof the unit applied it. It never says "local".

## 8. Screen specifications

Eleven screens make up version 1. Every screen has a 48 px header row: Back on
the left, title, and one status or action on the right. Screenshots are
rendered from the canvas sources in [`ui/canvas/`](ui/canvas/); fonts may
differ slightly from the device build.

### 8.1 Home — system status

![Home](ui/wireframes/01-home.png)

**Purpose:** answer "is everything working?" in one look.

- **Header:** product name, build line (*Matter build · CCM-15 local*), clock.
- **Zone summary card:** *9 of 10 zones online*, counts of Sending and
  Offline, and 10 numbered chips (filled = online, amber = sending, dashed
  red = offline). Tapping it opens Zones.
- **Four subsystem tiles (2 × 2):** Wi-Fi, HVAC, Zigbee, Matter or HomeKit,
  each with icon, name, status pill, and two detail lines; each opens its
  screen.
- **Footer:** primary *Open zones*; secondary *Setup*, labelled *Hold 2 s*.

### 8.2 Zones dashboard

| Page 1 | Page 2 |
| --- | --- |
| ![Zones page 1](ui/wireframes/02-zones.png) | ![Zones page 2](ui/wireframes/02b-zones-page2.png) |

**Purpose:** scan all zones and pick one.

- **Header:** Back, *Zones*, compact link status (Wi-Fi, CCM, Zigbee, Matter)
  as dot + word.
- **Grid:** four cards per page (2 × 2); 10 zones = 3 pages. A card shows
  name, status pill, room temperature (40 px), setpoint, and mode.
- **Footer:** Prev and Next (96 × 56 px), *Page 1 / 3*, *9 online · 10
  enabled*.
- **States:** confirmed, Sending… (*Set 24° → 22°*), Off (*Standby*), Offline
  (*Retry*, last-seen time). No all-zone commands in v1.

### 8.3 Zone detail

| Confirmed | Sending… |
| --- | --- |
| ![Zone detail](ui/wireframes/03-zone-detail.png) | ![Zone detail while sending](ui/wireframes/03b-zone-detail-sending.png) |

**Purpose:** control one zone.

- **Header:** Back (or Close when opened from Idle), zone name, *Zone 1 of 10 ·
  CCM slot 03*, power button (On / Off / Offline).
- **Body, left:** room temperature (72 px) and what the unit is doing
  (*Cooling to 23°*).
- **Body, right:** target card with − and + (56 px), value (44 px), and
  *Confirmed by CCM* or *Sending… · confirmed 23°*. Steps are 1 °C, range
  16–30 °C, until capability data allows finer steps.
- **Mode row:** Off, Auto, Cool, Heat, Fan, Dry (six 56 px segments).
  Unsupported modes are disabled, not hidden.
- **Fan row:** Auto, Low, Med, High.
- **Footer:** ‹ and › buttons, 10 position dots (offline zones in red), and
  the status line.
- **Gestures:** swipe changes zone; each zone keeps its own pending state.

### 8.4 Idle glance

| Dim | After a wake tap |
| --- | --- |
| ![Idle glance, dimmed](ui/wireframes/04-idle-dim.png) | ![Idle glance, awake](ui/wireframes/04b-idle-awake.png) |

**Purpose:** the Dim state; useful information at minimum light.

- Clock, zone name, room temperature (112 px light), mode and target, 10
  position dots, offline count, one hint line.
- Starts on the favourite zone. Swipe changes zone; tap wakes to full
  brightness with a Home button; long press opens that zone's detail. See
  section 9.

### 8.5 Setup hub

![Setup hub](ui/wireframes/05-setup.png)

Eight cards in a 2 × 4 grid: Network, HVAC & Zones, Zigbee, Matter or
HomeKit, Display, Device, Diagnostics, Recovery. Each shows its status word
and the last event. The header shows the fixed build (*zigbee-matter · ccm15 ·
reflash to change*).

### 8.6 Wi-Fi

| Connected | Choose network | Password |
| --- | --- | --- |
| ![Wi-Fi connected](ui/wireframes/06-wifi.png) | ![Choose network](ui/wireframes/06b-wifi-choose.png) | ![Password entry](ui/wireframes/06c-wifi-password.png) |

- **Connected view:** SSID, IP, hostname `esp32c6`, signal, security;
  *Change network* and *Forget*.
- **Choose network:** scan list, 48 px rows; the current network is marked;
  WEP and WPA1 networks are listed but disabled as *not supported*.
- **Password:** masked field, hold-to-reveal eye, on-screen keyboard (letters,
  shift, 123, delete, space, Connect). Passwords under 8 or over 63 characters
  are rejected inline.
- **Connecting:** four steps (associate, authenticate, DHCP, save).
  Credentials are saved to encrypted storage only after an IP is assigned;
  the password is cleared from UI memory after submission.
- **Failure:** *Couldn't connect*, reason, *Edit password*; the previous
  network stays connected.

### 8.7 HVAC & Zones

| Local controller | Zone limit reached | Electra Smart Cloud build |
| --- | --- | --- |
| ![HVAC and zones, local](ui/wireframes/07-hvac.png) | ![Zone limit message](ui/wireframes/07b-hvac-limit.png) | ![HVAC and zones, cloud](ui/wireframes/07c-hvac-electra.png) |

- **Backend card:** shows the one backend compiled into this build.
    - Local build: *Electra ELVCCI-015 / CCM-15 · local*, controller address
      and poll age, *works offline*.
    - Cloud build: *Electra Smart Cloud* with the masked account number and
      sync age, and the note that a cloud OK is not proof the unit applied it.
      Tapping it opens Electra setup (8.11).
- **Four counts:** Detected (cloud: *In account*), Online, Enabled (*10/10*),
  Missing.
- **Unit rows:** slot or Electra device, name, status line, enable switch. New
  units need review before enabling. Enabling past the limit shows *Limit is 10
  enabled zones — disable one first*.
- **Header action:** *Rescan 64* (local) or *Refresh list* (cloud).
- Footer note: changing the zone set may need Zigbee re-pairing.

### 8.8 Zigbee pairing

![Zigbee pairing](ui/wireframes/08-zigbee.png)

Instruction card (Smart Life → M6 hub → Add sub-device), then a five-step
stepper: join window, coordinator found, joined, endpoints configured (*7 of
10* with a bar), command round-trip test. Ready is declared only after the
round trip passes. Cancel and Details; *Leave network* lives in Recovery.

### 8.9 Matter commissioning

![Matter commissioning](ui/wireframes/09-matter.png)

QR code and manual code on the left, five steps on the right (BLE
advertising, phone connected, Wi-Fi set, fabric added, operational). The codes
show only during commissioning and hide when it completes. The wireframe shows
placeholders, never a real setup code.

### 8.10 Display

![Display settings](ui/wireframes/10-display.png)

Brightness slider (5–100%), *Active → Dim after* (15 s, 30 s, 1 min, Never),
*Dim → Off after* (1, 2, 5 min, Never; options shorter than Dim are
disabled), *Touch from Off opens* (Last screen, Home, Glance), and switches
for Wallpaper and Pixel shift. A *Preview idle* link opens the glance.

### 8.11 Electra Smart Cloud setup

| 1 · Explanation | 2 · Mobile number | 3 · SMS code |
| --- | --- | --- |
| ![Electra setup explanation](ui/wireframes/11-electra-intro.png) | ![Mobile number entry](ui/wireframes/11b-electra-phone.png) | ![SMS code entry](ui/wireframes/11c-electra-code.png) |

| 4 · Choose zones | Sign-in expired |
| --- | --- |
| ![Choose zones](ui/wireframes/11d-electra-zones.png) | ![Sign-in expired](ui/wireframes/11e-electra-expired.png) |

**Purpose:** link the Electra Smart account in cloud builds only; local
ELVCCI-015 builds never show it. Follows
[`ELECTRA_SMART_SUPPORT_PLAN.md`](ELECTRA_SMART_SUPPORT_PLAN.md) §6.

- **Step 1, explanation:** the build uses Electra's internet service; it
  needs internet; a cloud-accepted command stays *Sending…* until the unit
  reports back; the phone number and SMS code are not stored. A note points
  local-controller owners to the ccm15 build.
- **Step 2, mobile number:** numeric keypad (50 px keys), formatted as
  `05X-XXX-XXXX`, 10 digits required, *Send code*.
- **Step 3, SMS code:** keypad entry and *Verify*; a rejected code clears the
  field and says so. Linking then shows four steps: code verified, sign-in
  token saved, session started, device list fetched.
- **Step 4, choose zones:** the account's devices with a switch each; every
  selected device becomes one zone, numbered in order. Past the zone limit:
  *Limit is 10 zones — turn one off first*. *Save zones* ends on a
  confirmation.
- **Sign-in expired:** an amber card says the bridge stopped retrying to avoid
  an Electra account lockout, shows the last good sync and the zones kept, and
  offers *Get a new SMS code*. Zone names and assignments are kept.

## 9. Display power states

The panel has three power states, Active, Dim, and Off, driven only by time
since the last touch. Defaults are Dim at 30 s and Off at 1 min.

![Display power states: Active to Dim after 30 s, Dim to Off after 30 s more; any touch returns to Active](ui/diagrams/display-power-states.png)

- **Off is a panel command, not a black frame.** The firmware puts the CO5300
  to sleep and pauses LVGL rendering; the AXP2101 keeps the CST92xx touch
  rail powered so a touch can wake it.
- **Wake destination** is set on the Display screen: Last screen (default,
  Home if Off longer than 5 min), Home, or Glance.
- **Dim** shows the idle glance with pixel shift: static elements move a few
  pixels on a slow cycle.
- **Never** is allowed for either timer. Dim-only (Off = Never) matches the
  original specification default.
- Commands in flight continue while the panel is Dim or Off; their result is
  shown on wake.

## 10. Key flows

Every flow can be finished on the panel alone, without a serial console, and
every step can be cancelled without losing earlier configuration.

### 10.1 First run (Matter build)

1. Welcome and build explanation.
2. Matter QR and manual code; commissioning progress until operational. Apple
   Home may set Wi-Fi here.
3. Wi-Fi, if not already set: scan, choose, password, connect (10.2).
4. Find the CCM automatically, or enter its address; confirm the controller.
5. Scan all 64 slots; review units; rename; enable up to the zone limit.
6. Create the Matter bridged endpoints; show the refresh guidance.
7. Pair the Zigbee device with the Zemismart M6 (10.4).
8. Summary, then the Home screen.

The HomeKit build swaps step 2 for Wi-Fi first and moves HomeKit pairing after
zone selection. Skipped setup leaves an actionable banner on Home and disables
the affected controls.

### 10.2 Wi-Fi join

1. Wi-Fi → *Change network* → scan (about 1 s, labelled *Scanning 2.4 GHz
   channels…*).
2. Tap a network. WEP and WPA1 rows cannot be chosen.
3. Type the password; hold the eye to check it.
4. *Connect* → associate → authenticate → DHCP → save.
5. Success shows the new IP and hostname; *Done* returns to the connected
   view.
6. Failure stops at the failed step, keeps the previous network, and offers
   *Edit password*.

### 10.3 HVAC backend and zones

**CCM-15:** find, confirm, scan 64 slots twice, classify, review.

**Electra Smart Cloud** (per [`ELECTRA_SMART_SUPPORT_PLAN.md`](ELECTRA_SMART_SUPPORT_PLAN.md) §6),
all on the Electra Smart Cloud setup screen (8.11):

1. Explain that this backend uses Electra's internet service.
2. Enter the phone number registered in Electra Smart.
3. Request an SMS code; enter and validate it. The phone number and code are
   not stored.
4. Fetch the account's devices; select and name zones.

An expired token stops automatic retries and asks the user for a new SMS code.
Cloud loss shows last values as Stale, never as fresh. *Electra account reset*
clears only the Electra binding.

In both backends, new units wait for review, a missing unit stays listed as
Offline, and removal explains its effect on room assignments in Apple Home and
Smart Life.

### 10.4 Zigbee pairing

The user starts *Add sub-device* in Smart Life, then the panel opens its join
window. Radio join is not success: Ready requires every enabled zone endpoint
and one command/report round trip. Timeout offers Retry; partial endpoints
show a compatibility status, not success.

### 10.5 Recovery

Scoped resets (CCM settings, Wi-Fi, Matter fabrics, HomeKit pairings, Zigbee,
one zone) each show what is cleared and what is kept, then need a 3 s hold.
Full reset needs a 5 s hold. Restart never clears data.

## 11. Accessibility and localization

- **Contrast:** body text at least 4.5:1 against its actual ground, including
  over the darkened wallpaper; large numbers at least 3:1. Dim-state text is
  checked at the dimmed brightness.
- **Not colour alone:** every status has a word; pending and offline also
  differ by outline style (dashed amber, dashed red).
- **Targets:** 48 × 48 px minimum, at least 6 px apart.
- **Gestures have buttons:** see section 5.
- **Motion:** brief and restrained; no looping animation except the labelled
  in-progress spinner.
- **Language:** English first; every string goes through one string table,
  with room for about 30% growth. Numbers, units, and times come from locale
  helpers.
- **Units:** Celsius in v1, whole degrees. Fahrenheit is a later Display
  option, not a per-screen choice.
- **Right-to-left:** Hebrew is a likely market. Layouts use start/end rather
  than left/right so they can mirror; temperatures and clocks stay
  left-to-right inside RTL text.
- **Privacy on screen:** passwords, setup codes, tokens, and SMS codes are
  never redisplayed after entry and never appear in Diagnostics.

## 12. LVGL implementation guidance

The UI renders one immutable `UiModel`; widgets never talk to radios, the
network, NVS, or the CCM (specification §11).

**Data flow.** Workers publish snapshots → the controller builds a new
`UiModel` → only widgets whose fields changed are updated. LVGL callbacks push
typed actions (`SetTarget{zone, value}`, `SetMode`, `JoinWifi`,
`StartZigbeeJoin`) onto bounded queues. All LVGL calls run under the existing
display lock.

| Design element | LVGL v9 building block | Note |
| --- | --- | --- |
| Screen | One `lv_obj` per screen, created once and reused | No screen is recreated on a timer |
| Card, tile | `lv_obj` with a shared style per state | Styles: confirmed, pending, offline, stale |
| Status pill | `lv_label` on a rounded `lv_obj` | Text from the status table, never a raw enum |
| Segmented mode and fan rows | `lv_buttonmatrix` with one checked button | Disabled buttons for unsupported modes |
| Target − / + | Two `lv_button` + `lv_label` | 1 °C steps, 16–30 °C |
| Zone and dashboard paging | Screen-level gesture handler plus visible buttons | Swipe threshold as in section 5 |
| Long press | `LV_EVENT_LONG_PRESSED`, long-press time 600 ms | The fill bar is an `lv_bar` animated during the hold |
| Wi-Fi password | `lv_textarea` (password mode) + `lv_keyboard` | Clear the buffer after submit |
| Brightness | `lv_slider` | Writes go through the PMIC/panel driver, not LVGL |
| Steppers | Column of rows, one style per step state | Spinner = `lv_spinner` with a label |
| QR code | `lv_qrcode` | Shown only while commissioning |
| Wallpaper | One pre-darkened 480 × 480 image in flash | Bake the overlay into the image to avoid per-frame blending |

**Fonts.** Inter converted at the sizes in §6.4; digits-only subsets for 112,
72, and 44 px; Latin plus degree, arrows, and bullet for the rest. Add the
Hebrew range only when RTL ships.

**Performance.** Translucent cards over the wallpaper cost blending on every
redraw. If frame time or memory exceeds the budget, fall back to opaque
`surface` cards on a static pre-darkened wallpaper.

**Power states.** Dim and Off are owned by one display-power module driven by
the last-input timestamp (section 9), not by individual screens.

## 13. Design method and validation

Every UI change follows six steps, matching the
[development workflow](DEVELOPMENT_WORKFLOW.md).

1. **Frame the need.** Open an issue: which screen, which user goal, which
   specification clause or DDD rule it touches.
2. **Prototype on the canvas.** Change or add the artboard in
   [`ui/canvas/`](ui/canvas/); make state, gestures, and timing clickable.
3. **Review against the checklist below** before firmware work.
4. **Record deltas.** If the design departs from
   [`UI_UX_DESIGN.md`](UI_UX_DESIGN.md), update it in the same PR or log the
   delta in section 14.
5. **Implement** to section 12, behind the `UiModel` contract.
6. **Validate on hardware** with the acceptance tests; board screenshots go
   into the PR.

### 13.1 Design review checklist

- [ ] The zone being controlled is named on screen
- [ ] Requested and confirmed values are visibly different; nothing looks
      confirmed before readback
- [ ] Every status has a word, not only a colour
- [ ] Every target is at least 48 × 48 px
- [ ] Every gesture has a visible button
- [ ] Destructive actions have a consequence screen and a hold
- [ ] Text contrast is at least 4.5:1 on its real ground, wallpaper included
- [ ] No secret (password, code, token) is shown after entry
- [ ] The build profile and HVAC backend are shown, not offered as choices
- [ ] Copy uses only the status vocabulary in section 7
- [ ] The screen fits the font and memory budget

### 13.2 Acceptance tests on hardware

| Area | Test | Pass when |
| --- | --- | --- |
| Setup | Complete Matter and HomeKit first run with no serial console | Home reached with all subsystems Ready |
| Zones | Discover, name, and enable the target zones; try one past the limit | Extra zone refused with the limit message |
| State | Change a setpoint; block the CCM reply | *Sending…* shows, then times out to the confirmed value with Retry |
| Recovery | Wrong Wi-Fi password, CCM down, interrupted pairing, reboot mid-setup, missing zone | Each shows a scoped message and a safe next action |
| Gestures | Swipe across all zones on Zone detail and Idle; long-press on Idle | Right zone each time; no accidental control activation |
| Power | Leave the panel alone for 30 s and 60 s; touch from Off | Dim at 30 s, Off at 60 s; the wake touch activates nothing |
| Panel care | Run the idle glance for 24 h | Pixel shift observed; no visible retention |
| Contrast | Measure key text on wallpaper screens | At least 4.5:1 |
| Reset | Each scoped reset | Unrelated configuration preserved |

## 14. Open decisions and specification deltas

Six places where the wireframes depart from the current specification. Each
needs a decision before implementation; until then the specification wins.

| # | Topic | Specification today | Wireframe proposal | Decision needed |
| --- | --- | --- | --- | --- |
| 1 | Zone limit | 8 enabled zones (DDD §6, ZoneRegistry; Electra plan §6 also says 8) | 10 zones, 3 dashboard pages | Raise the limit in the DDD, Zigbee endpoint plan, NVS layout, and Electra plan, or design for 8 |
| 2 | Display Off | Default dims and never turns fully off (§8) | Active → Dim at 30 s → Off at 1 min, user-adjustable | Accept Off as default and confirm the CST92xx can wake the panel from sleep |
| 3 | Wake destination | Not specified | Last screen if Off under 5 min, else Home | Confirm the 5-minute rule |
| 4 | Setup entry | Hidden 2 s press on the status area | Visible Setup button labelled *Hold 2 s* | Keep the button, or return to the hidden press |
| 5 | Wallpaper | Mostly black backgrounds; avoid large static bright areas | Darkened sunset photo on Home, Zones, Zone detail, and Idle | Keep it on, default it off, or limit it to Active screens |
| 6 | Long-press on Idle | Not specified | 0.6 s long-press opens the zone shown | Accept the gesture and its timing |

Other open items: Fahrenheit support, Hebrew/RTL timing, and whether all-zone
commands come in v2.
