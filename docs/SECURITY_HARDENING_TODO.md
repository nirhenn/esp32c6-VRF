# Later-phase production hardening TODO

The development configuration encrypts NVS credentials with the ESP32-C6 HMAC
peripheral, rejects embedded developer credentials in release builds, and
provides OTA slots with bootloader rollback. Full platform trust enforcement
is deliberately deferred to a production-provisioning phase.

## TODO: Secure Boot v2 and full flash encryption

Before treating a device as production-hardened:

- Define the physical-access threat model and recovery requirements.
- Establish offline or HSM-backed Secure Boot signing-key custody, access
  control, backup, rotation, and revocation.
- Enable Secure Boot v2 and flash encryption in release mode with a unique key
  per device.
- Decide which debug interfaces and ROM download capabilities remain enabled.
- Validate bootloader size and partition-table offset after enabling security.
- Provision and audit security eFuses through a staged, power-safe process.
- Reserve HMAC key block 0 for encrypted NVS and confirm that allocation does
  not conflict with Secure Boot, flash-encryption, or future device keys.
- Sign OTA images and test valid update, invalid signature, interruption,
  rollback, anti-rollback, and key-rotation scenarios.
- Define signed release provenance and reproducible build evidence.
- Replace plaintext factory restore with a signed/encrypted recovery procedure
  appropriate for provisioned devices.
- Preserve at least one non-production board without additional irreversible
  eFuse changes for development and recovery testing.
- Complete dependency, credential-redaction, parser fuzzing, commissioning,
  protocol reset, and physical-access reviews.
- Define per-device Matter, HAP, and Zigbee commissioning secret generation,
  injection, custody, reset, and disposal.
- Complete the Apple MFi workstream before representing HAP as a commercial
  certified accessory.

These controls are irreversible once their eFuses are committed. Do not enable
them ad hoc or on the only recoverable development board.
