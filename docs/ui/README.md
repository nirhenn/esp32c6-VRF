# UI wireframes and canvas sources

Visual companion to the [UI/UX design guide](../UI_UX_DESIGN_GUIDE.md) and the
authoritative [UI/UX design](../UI_UX_DESIGN.md). All screens target the
480 × 480 AMOLED panel.

## Contents

| Folder | What it holds |
| --- | --- |
| [`wireframes/`](wireframes/) | 480 × 480 PNG renders of each screen and key states |
| [`diagrams/`](diagrams/) | Navigation map and display power-state diagram |
| [`canvas/`](canvas/) | Design-canvas sources (`*.dc.html`, `canvas.json`) and the darkened wallpaper they use |

## Screens

| # | Screen | Wireframe | Guide section |
| --- | --- | --- | --- |
| 1 | Home — system status | [01-home.png](wireframes/01-home.png) | §8.1 |
| 2 | Zones dashboard | [02-zones.png](wireframes/02-zones.png), [02b-zones-page2.png](wireframes/02b-zones-page2.png) | §8.2 |
| 3 | Zone detail | [03-zone-detail.png](wireframes/03-zone-detail.png), [03b-zone-detail-sending.png](wireframes/03b-zone-detail-sending.png) | §8.3 |
| 4 | Idle glance (Dim) | [04-idle-dim.png](wireframes/04-idle-dim.png), [04b-idle-awake.png](wireframes/04b-idle-awake.png) | §8.4, §9 |
| 5 | Setup hub | [05-setup.png](wireframes/05-setup.png) | §8.5 |
| 6 | Wi-Fi | [06-wifi.png](wireframes/06-wifi.png), [06b-wifi-choose.png](wireframes/06b-wifi-choose.png), [06c-wifi-password.png](wireframes/06c-wifi-password.png) | §8.6, §10.2 |
| 7 | HVAC & Zones | [07-hvac.png](wireframes/07-hvac.png), [07b-hvac-limit.png](wireframes/07b-hvac-limit.png), [07c-hvac-electra.png](wireframes/07c-hvac-electra.png) | §8.7, §10.3 |
| 8 | Zigbee pairing | [08-zigbee.png](wireframes/08-zigbee.png) | §8.8, §10.4 |
| 9 | Matter commissioning | [09-matter.png](wireframes/09-matter.png) | §8.9 |
| 10 | Display settings | [10-display.png](wireframes/10-display.png) | §8.10, §9 |
| 11 | Electra Smart Cloud setup (cloud builds) | [11-electra-intro.png](wireframes/11-electra-intro.png), [11b-electra-phone.png](wireframes/11b-electra-phone.png), [11c-electra-code.png](wireframes/11c-electra-code.png), [11d-electra-zones.png](wireframes/11d-electra-zones.png), [11e-electra-expired.png](wireframes/11e-electra-expired.png) | §8.11, §10.3 |

## About the canvas sources

The `*.dc.html` files are the editable, interactive prototype: each is one
artboard (template, sample data, and a small state class), and
`canvas.json` lays them out. They render in the Claude design canvas, not in a
plain browser, because they depend on that canvas's runtime. Treat them as the
design source of record and regenerate the PNGs after changing them.

All names, temperatures, IP addresses, SSIDs, and slot numbers are sample
data. Setup codes are placeholders (`[XXXX-XXX-XXXX]`); no credential or real
setup code appears in any file.

The PNGs were rendered with a fallback font where Inter could not be loaded,
so letter widths may differ slightly from the device build.
