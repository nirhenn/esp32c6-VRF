# ESP32-C6 multi-zone VRF bridge

This workspace targets the **Waveshare ESP32-C6-Touch-AMOLED-2.16** with
16 MB flash and a 480 × 480 CO5300 AMOLED touch display. It is the development
baseline for a touchscreen controller that discovers Electra/Midea CCM VRF
indoor units and exposes up to eight selected zones through Zigbee plus native
Matter or HomeKit HAP firmware profiles.

It contains three deliberately separate baselines:

1. `factory-backups/waveshare-esp32c6-16MB-20261203-115711.bin` is the complete
   16 MB dump read from this individual board before any write. Its identity
   and comparison notes are recorded in `factory-backups/README.md`.
2. `factory-reference/01_Fac-v1.0.0.bin` is Waveshare's downloadable factory
   recovery image. Its SHA-256 checksum is recorded in
   `factory-reference/SHA256SUMS`.
3. The source tree is Waveshare's official ESP-IDF 5.5.3 LVGL v9 example. It
   initializes the AXP2101 PMIC, CO5300 AMOLED, CST92xx touch controller, and
   LVGL, then runs the LVGL widgets demo. The example's repeating brightness
   test is disabled so the display remains steady.

Waveshare does **not** publish source corresponding exactly to either factory
binary. Consequently, this board's full dump is its byte-for-byte restoration
point; the LVGL example is the supported source baseline for customization.
See [`docs/UPSTREAM.md`](docs/UPSTREAM.md) for the exact repository commit and
imported paths.

## Preserve this individual board

An exact pre-modification backup has already been captured and verified. Before
future flashing, put the board in download mode if necessary: hold **BOOT**,
connect USB, then release **BOOT**.

Detect the port:

```sh
./scripts/detect-board.sh
```

Back up all 16 MB of flash:

```sh
./scripts/backup-factory.sh /dev/cu.usbmodemXXXX 16MB
```

Keep that backup outside this repository as well. It can contain settings or
device-specific state not present in Waveshare's generic recovery image.

The initial backup has already been completed successfully. Repeating this
step creates another safety copy; it does not modify the board.

## Build the editable source baseline

The project-local **ESP-IDF v5.5.3** toolchain is installed under ignored
directories. Use the wrapper from any working directory:

```sh
./scripts/idf.sh set-target esp32c6
./scripts/idf.sh build
```

The environment can be recreated on another macOS/Linux development machine
with:

```sh
./scripts/install-dev-env.sh
```

The resolved Espressif, Waveshare, and LVGL component versions are pinned in
`dependencies.lock`. This baseline is configured for ESP32-C6 with two 5 MB
OTA application slots and bootloader rollback. The Phase 0 build is `0x193b00`
bytes, leaving 68% of each application slot free.

Dependencies declared in `main/idf_component.yml` are downloaded by the ESP-IDF
component manager on the first configure/build.

## Connect to Wi-Fi

Both connection paths are implemented:

1. **Touchscreen setup (normal use):** on first boot, the Wi-Fi setup panel
   opens automatically. Tap **Scan**, select an SSID, enter the password, and
   tap **Connect**. Credentials are saved to the `app_wifi` NVS namespace only
   after the board receives an IP address. NVS is encrypted using a key
   protected by the ESP32-C6 HMAC peripheral. Use the floating **Wi-Fi Setup**
   button later to reconnect or **Forget** the saved network. The selected
   network's authentication mode is retained; WEP and WPA1 networks are
   rejected.
2. **Developer build credentials:** run `./scripts/idf.sh menuconfig`, open
   **Application Wi-Fi configuration**, disable **Release build**, and set the
   developer SSID/password. Then rebuild. These values live in the ignored
   local `sdkconfig`; do not put credentials in committed source files. Release
   builds reject non-empty developer credentials at compile time.

Saved touchscreen credentials take priority, then developer build credentials.
If neither exists, the touchscreen setup opens. The default DHCP hostname is
`esp32c6`; change it under **Application Wi-Fi configuration > Network
hostname** in `menuconfig` if needed. ESP32-C6 uses 2.4 GHz Wi-Fi, so the
selected access point must offer a compatible 2.4 GHz network.

## Security preflight, flash, and monitor

After verifying the backup, run the read-only eFuse preflight:

```sh
./scripts/security-preflight.sh /dev/cu.usbmodemXXXX
```

The encrypted-NVS configuration uses eFuse key block 0. This development board
has already assigned that block to `HMAC_UP`; the key is no longer readable.
Secure Boot and flash encryption remain disabled. On a new board, the first
encrypted-NVS boot permanently assigns an unused key block, so review the
preflight and provisioning plan before flashing.

Then flash and monitor:

```sh
./scripts/idf.sh -p /dev/cu.usbmodemXXXX flash monitor
```

Exit the monitor with `Ctrl-]`.

The first customization entry point is `main/main.cpp`. Hardware adaptation is
under `components/port_bsp`, PMIC support under `components/pmicpower`, and LVGL
integration under `components/app_bsp`.

The OTA layout has two application slots and bootloader rollback enabled. A
new OTA image is marked valid only after the display and LVGL UI initialize.
The project does not yet include a network update endpoint; add an HTTPS OTA
transport and certificate policy when an update service is selected.

Secure Boot v2 and full flash encryption are intentionally deferred. Their
production provisioning work is tracked in
[`docs/SECURITY_HARDENING_TODO.md`](docs/SECURITY_HARDENING_TODO.md).

## Multi-zone bridge design

The [documentation index](docs/README.md) links the authoritative multi-zone
DDD, implementation plan, UI/UX specification, recovery record, and security
work. The design discovers all 64 CCM slots, lets the user enable up to eight,
and exposes each selected zone independently through the Zemismart Zigbee hub
and either native Matter or native HomeKit HAP.

## Restore Waveshare factory firmware

For the preferred byte-for-byte rollback to this individual board:

```sh
./scripts/restore-board-backup.sh /dev/cu.usbmodemXXXX RESTORE_BOARD_BACKUP
```

This verifies the saved 16 MB dump's SHA-256 before overwriting flash. The
following generic recovery path is a fallback and is not identical to the
image originally read from this board.

The byte-for-byte restore remains suitable before Secure Boot or full flash
encryption is provisioned. Those later irreversible controls require a new
signed/encrypted recovery procedure.

For this development board, HMAC key block 0 has now been assigned to
`HMAC_UP`. Secure Boot and flash encryption remain disabled and ROM download
mode remains enabled, so the checksum-guarded full-flash restore below remains
usable. The restored factory application ignores the additional HMAC key.

The restore command overwrites the board and therefore requires an explicit
confirmation word:

```sh
./scripts/restore-factory.sh /dev/cu.usbmodemXXXX RESTORE
```

The script verifies the vendor image checksum before writing it at flash
offset `0x0`.
