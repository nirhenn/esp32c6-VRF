# Dependency pins

Phase 1 uses immutable versions so a profile can be reproduced independently
of moving release branches.

| Dependency | Release selector | Immutable revision | Phase 1 use |
| --- | --- | --- | --- |
| ESP-IDF | `v5.5.6` | `880a203ae603d08a94d06aa01e0d6761958e5e9e` | Builds all profiles |
| ESP Zigbee SDK component | `2.1.0` | Registry release `2.1.0` | Pinned for the Phase 2 probe |
| ESP-Matter | `release/v1.5` | `83f476dc583fb2be89a4b278479f71dfa6caab27` | Pinned for Matter integration |
| Connected Home over IP | ESP-Matter submodule | `9c2a63634e` | Transitive Matter revision |
| Espressif HomeKit SDK | `master` | `3b1229f99476cb720f4117a9fd733bb29b0560ab` | Pinned for HAP integration |

## Compatibility decisions

ESP-Matter `release/v1.5` documents ESP-IDF `v5.5.5` as its recommended IDF.
This project deliberately uses the subsequent `v5.5.6` bug-fix release on the
same IDF 5.5 line. Phase 1 verifies the board-support application with 5.5.6;
the isolated Matter compile/link and commissioning probe remains a mandatory
Phase 2 compatibility gate before Matter code enters the shared application.
If that probe finds an incompatibility, the Matter external component may use
5.5.5 while the base and other profiles remain pinned to 5.5.6.

The public Espressif HomeKit SDK does not publish a `release/v5.x` branch or a
versioned tag. Its README instead specifies ESP-IDF `release/v5.x`. Therefore,
the repository pins the tested upstream `master` revision above rather than
recording a nonexistent HomeKit branch. Commercial distribution may also
require Apple MFi authorization; that product/legal gate is separate from the
technical HAP probe.

No SDK, setup code, commissioning secret, Wi-Fi credential, or private key is
vendored into this public repository.
