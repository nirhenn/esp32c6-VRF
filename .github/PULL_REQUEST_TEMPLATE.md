## Outcome and scope

<!-- Describe the user-visible or testable result and what remains out of scope. -->

Refs #

## Verification

- [ ] `./scripts/repository-preflight.sh`
- [ ] `./scripts/test-host.sh`
- [ ] `for script in scripts/*.sh; do sh -n "$script"; done`
- [ ] All affected profiles build successfully.
- [ ] Image sizes and remaining OTA partition margin are recorded below.

| Profile | Image size | OTA free | Result |
| --- | ---: | ---: | --- |
| | | | |

## Hardware evidence

<!-- Distinguish observed behavior from pending tests. Name exact hub/controller hardware. -->

## Security and recovery

- [ ] No credential, setup code, private key, dump, capture, generated build, or local toolchain is included.
- [ ] Flash, eFuse, NVS, commissioning, and reset effects are disclosed.
- [ ] The exact-board rollback artifact was verified before any flash operation.
- [ ] No irreversible operation was performed, or it is explicitly documented and approved.

## Review

- [ ] Documentation matches the implementation.
- [ ] Automated review findings are resolved in follow-up commits.
- [ ] Hardware/interoperability gates are not inferred from compilation.
- [ ] A reviewer other than the author approves before merge.
