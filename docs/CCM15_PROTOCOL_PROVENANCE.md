# CCM15 protocol provenance and confidence

The Phase 4 Midea CCM15 dialect is independently implemented from the
MIT-licensed `HomeOps/py-ccm15` behavioral reference at commit
`4dc5c8df0531541a47be3bcb7ad33b57b7665f6f`.

Reference: <https://github.com/HomeOps/py-ccm15>

The reference documents `GET /status.xml` with `a0` through `a63` slot names,
`-` empty markers, and seven-byte comma-terminated hexadecimal records. Control
uses `GET /ctrl.xml` with split `ac0`/`ac1` masks and complete mode, fan, and
temperature values. This repository does not copy upstream implementation
code; it uses independently written bounded parsers, encoders, and synthetic
test vectors.

The existing `p00` through `p63` fixed-record contract is retained as the
`legacy-elvcci` dialect because it was part of the project input. It remains
unverified against physical hardware. Automatic detection is read-only and
accepts a controller only after two identical, fully valid status responses
match exactly one dialect. An ambiguous or changed dialect is rejected rather
than selected heuristically.

Simulator and mock compatibility proves software behavior only. Physical
Electra ELVCCI-015 and Midea CCM15 validation, including empty-slot behavior,
status mappings, control mappings, authentication, and safe timing, remains a
Phase 7 release gate.
