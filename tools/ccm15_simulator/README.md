# CCM-15 simulator

This standard-library-only development server provides deterministic
`/status.xml` and `/ctrl.xml` behavior for the two Phase 4 software dialects.
It is test infrastructure; passing against it is not evidence of compatibility
with a physical Midea CCM15 or Electra ELVCCI-015 controller.

Run a six-unit Midea simulation on loopback:

```sh
python3 -m tools.ccm15_simulator.simulator \
  --dialect midea-ccm15 --units 6 --port 8000
```

Use `--dialect legacy-elvcci` for the fixed `p00`–`p63` format and `--sparse`
to make the Midea response omit unoccupied slots. Supported unit counts are
0 through 64; the automated gate covers 0, 1, 6, 8, 9, and 64.

The one-shot fault endpoint is available only while the server itself is bound
to a loopback address:

```text
/__sim__/fault?kind=malformed
/__sim__/fault?kind=delayed-readback&value=2
/__sim__/restart
```

Fault kinds cover delay, disconnect, malformed/truncated/oversized status,
accepted writes without state change, delayed readback, wrong-password return,
and wrong-zone mutation. Binding to a non-loopback address disables fault
configuration to avoid exposing a state-mutating test control on the LAN.

Run the simulator suite with:

```sh
./scripts/test-ccm15-simulator.sh
```
