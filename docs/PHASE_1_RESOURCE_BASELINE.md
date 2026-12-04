# Phase 1 resource baseline

Recorded on 2026-12-04 from clean profile configurations using ESP-IDF v5.5.6,
target `esp32c6`, release configuration, and the committed 16 MB partition
table. No firmware was flashed to collect this static baseline.

## Reproducible profile results

| Profile | Application | OTA-slot free | DIRAM used | DIRAM free |
| --- | ---: | ---: | ---: | ---: |
| `zigbee-matter` | 1,462,224 B (`0x164fd0`) | 3,780,656 B (72%) | 345,874 B (76.5%) | 106,238 B |
| `zigbee-hap` | 1,462,224 B (`0x164fd0`) | 3,780,656 B (72%) | 345,874 B (76.5%) | 106,238 B |
| `zigbee-probe` | 1,462,224 B (`0x164fd0`) | 3,780,656 B (72%) | 345,874 B (76.5%) | 106,238 B |

The profiles are currently foundation variants: they select a compile-time
identity but do not yet link Zigbee, Matter, or HAP. Identical resource totals
are therefore expected. Protocol deltas become measurable in Phase 2.

The shared static breakdown is:

- Flash code and read-only data: 1,205,636 bytes.
- DIRAM text: 240,690 bytes.
- DIRAM BSS: 89,400 bytes.
- DIRAM initialized data: 15,784 bytes.
- LP SRAM: 24 of 16,384 bytes.
- Total image reported by the linker: 1,461,834 bytes; the generated binary is
  padded to 1,462,224 bytes.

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

These are engineering gates, not claims about current live measurements. The
first hardware deployment must record display/touch/Wi-Fi operation and live
heap/stack values before protocol integration begins.
