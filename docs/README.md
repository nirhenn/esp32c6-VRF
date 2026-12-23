# Project documentation

This directory contains the authoritative design, implementation, security,
and recovery documentation for the ESP32-C6 multi-zone VRF bridge.

## Authoritative documents

- [Detailed design](DDD_ESP32-C6_VRF_Multi-Zone_Bridge.md) — system
  architecture, multi-zone data model, CCM discovery, protocol exposure, and
  safety invariants.
- [Implementation plan](IMPLEMENTATION_PLAN.md) — phased delivery plan,
  verification gates, and acceptance criteria.
- [Dependency pins](DEPENDENCY_PINS.md) — immutable SDK revisions and
  compatibility decisions.
- [Phase 1 resource baseline](PHASE_1_RESOURCE_BASELINE.md) — reproducible
  profile build results, static memory margins, and runtime telemetry policy.
- [Phase 2 protocol probes](PHASE_2_PROTOCOL_PROBES.md) — six-zone Zigbee,
  Matter, and HomeKit probe scope, commands, evidence, and hardware gates.
- [Phase 3 zone-state-core plan](PHASE_3_ZONE_STATE_CORE_PLAN.md) — bounded
  registry, stable identity, confirmed/requested state, fair command routing,
  encrypted persistence, simulations, and exit criteria.
- [Phase 4 CCM mock-integration plan](PHASE_4_CCM_MOCK_INTEGRATION_PLAN.md) —
  dual-dialect parsing and detection, simulator, bounded discovery, serialized
  worker, fault injection, and evidence gates.
- [Phase 4 CCM discovery design](PHASE_4_CCM_DISCOVERY_DESIGN.md) — numeric
  subnet boundary, fixed-capacity scan state machine, cancellation, rate limits,
  validation, and ESP-IDF adapter contract for issue `#17`.
- [Phase 5 production UI plan](PHASE_5_PRODUCTION_UI_PLAN.md) — accepted design
  decisions, bounded UI architecture, delivery slices, security review, target
  hardware validation, and exit criteria.
- [Phase 5 validation record](PHASE_5_VALIDATION.md) — reproducible software,
  security, image, rollback, and target-hardware evidence for UI closeout.
- [Phase 6 ecosystem/backend integration plan](PHASE_6_ECOSYSTEM_BACKEND_INTEGRATION_PLAN.md)
  — six-zone migration, shared protocol routing, CCM emulator validation,
  optional Electra Smart production-account gates, and closeout criteria.
- [CCM15 protocol provenance](CCM15_PROTOCOL_PROVENANCE.md) — pinned upstream
  behavioral reference, dialect boundary, and physical-validation limits.
- [Electra Smart support plan](ELECTRA_SMART_SUPPORT_PLAN.md) — proposed,
  compile-time alternative Electra Cloud HVAC backend, including provisioning,
  security, state confirmation, delivery phases, and acceptance gates.
- [Electra command optimization workflow](ELECTRA_COMMAND_OPTIMIZATION_WORKFLOW.md)
  — issue-backed HTTPS reuse, latency benchmarking, adaptive readback, per-zone
  pending UI, safety gates, and rollback sequence.
- [Tuya Zigbee product design](TUYA_ZIGBEE_PRODUCT_DESIGN.md) — Tuya portal
  settings, the six-zone 46-active-DP model and legacy portal reservations,
  gateway conversion strategy, pairing, authorization, panel operation, and
  release gates.
- [Development workflow](DEVELOPMENT_WORKFLOW.md) — required issue, branch,
  verification, pull-request, review, and merge process.
- [UI/UX design](UI_UX_DESIGN.md) — onboarding, zone dashboard, pairing,
  status, diagnostics, and recovery interaction design.
- [UI/UX design guide](UI_UX_DESIGN_GUIDE.md) — proposed implementation guide:
  design principles, visual tokens, interaction model, per-screen
  specifications, display power states, LVGL mapping, review checklist, and
  open specification deltas, with [wireframes](ui/README.md).
- [Recovery and rollback](RECOVERY_AND_ROLLBACK.md) — verified image
  checksums and guarded restoration procedure.
- [Security hardening TODO](SECURITY_HARDENING_TODO.md) — deferred production
  trust and key-management work.
- [Upstream provenance](UPSTREAM.md) — vendor source and firmware origins.

## Historical input

The [original thermostat and Zigbee gateway DDD](archive/DDD_ESP32-C6_VRF_Smart_Thermostat_Zigbee_Gateway_original.md)
is retained as non-authoritative design input. It contains superseded
single-zone, ESP-NOW, concurrency, and protocol assumptions. Do not implement
from the archived document.

The former `DDD_ESP32-C6_VRF_Tuya_Zigbee_Thermostat_Proxy.md` is superseded by
the canonical multi-zone DDD above.
