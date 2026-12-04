# Phase 1 resource baseline

Recorded on 2026-12-04 from clean profile configurations using ESP-IDF v5.5.6,
target `esp32c6`, release configuration, and the committed 16 MB partition
table. No firmware was flashed to collect this static baseline.

## Reproducible profile results

| Profile | Application | OTA-slot free | DIRAM used | DIRAM free |
| --- | ---: | ---: | ---: | ---: |
| `zigbee-matter` | 1,459,040 B (`0x164360`) | 3,783,840 B (72%) | 228,994 B (50.65%) | 223,118 B |
| `zigbee-hap` | 1,459,040 B (`0x164360`) | 3,783,840 B (72%) | 228,994 B (50.65%) | 223,118 B |
| `zigbee-probe` | 1,459,040 B (`0x164360`) | 3,783,840 B (72%) | 228,994 B (50.65%) | 223,118 B |

The profiles are currently foundation variants: they select a compile-time
identity but do not yet link Zigbee, Matter, or HAP. Identical resource totals
are therefore expected. Protocol deltas become measurable in Phase 2.

The shared static breakdown is:

- Flash code and read-only data: 1,319,334 bytes.
- DIRAM text: 123,810 bytes.
- DIRAM BSS: 89,400 bytes.
- DIRAM initialized data: 15,784 bytes.
- LP SRAM: 24 of 16,384 bytes.
- Total image reported by the linker: 1,458,652 bytes; the generated binary is
  padded to 1,459,040 bytes.

The first live build inherited `CONFIG_LV_ATTRIBUTE_FAST_MEM_USE_IRAM=y` and
left only 23,320 bytes minimum heap after the UI and Wi-Fi initialized. Moving
optional LVGL fast code back to flash recovered 116,880 bytes of static DIRAM
without changing the hardware drivers or UI behavior.

## Runtime instrumentation

The production shell emits and displays:

- current and minimum-ever free heap;
- largest free internal-memory block;
- telemetry-task stack high-water mark;
- uptime and reset reason; and
- task-watchdog enablement and feed health.

The telemetry task feeds its watchdog every second. Reporting defaults to every
30 seconds and can be changed independently from 5 to 3,600 seconds.

## Budget policy

DIRAM is the tighter Phase 2 constraint. Every protocol probe must record both
the static `size` result and five minutes of post-commissioning runtime
telemetry. Integration is not accepted if it leaves less than 64 KiB static
DIRAM, less than 48 KiB minimum free internal heap, less than a 16 KiB largest
internal block, or less than 25% unused task stack without an approved design
change. Flash must retain at least 20% of the 5 MiB OTA slot for growth and
rollback-compatible releases.

## Hardware smoke result

The optimized `zigbee-probe` profile was flashed after rollback and read-only
eFuse verification. PMIC, display, touch IRQ, LVGL, encrypted NVS, Wi-Fi setup,
and the `esp32c6` hostname initialized successfully. The board ran for 61
seconds without a reset or watchdog failure. At 61 seconds the telemetry was:

- free heap: 144,324 bytes;
- minimum free heap: 140,200 bytes;
- largest internal block: 124,928 bytes;
- telemetry-task stack high-water mark: 2,436 bytes; and
- task watchdog: healthy.

This passes the Phase 1 resource thresholds. Phase 2 must repeat the same
measurement after each real protocol stack is linked and commissioned.
