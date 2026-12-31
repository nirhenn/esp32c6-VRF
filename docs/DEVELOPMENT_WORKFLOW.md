# Development workflow

All implementation work uses an issue-backed branch and a reviewed pull
request. Direct implementation commits to `main` are prohibited.

## Required sequence

1. Open one umbrella issue for the phase and focused issues for independently
   testable protocol, hardware, security, or documentation work. Record the
   acceptance criteria and any action that needs physical access.
2. Create a branch named `phase/<number>-<topic>`, `feature/<topic>`, or
   `fix/<topic>` from an up-to-date `main`.
3. Make small commits that each build or test independently. Use imperative
   subjects such as `feat: add six-zone Zigbee probe` and reference the issue
   in the commit body when the relationship is not obvious.
4. Before every push, inspect `git status`, the staged file list, and the staged
   diff. Run the host tests, affected profile builds, shell syntax checks, and
   `./scripts/repository-preflight.sh`. Never stage `sdkconfig`, credentials,
   setup codes, captures, flash dumps, generated builds, or local toolchains.
5. Push the branch and open a draft PR early. Link the umbrella and focused
   issues, list the verification commands and results, disclose hardware tests
   still pending, and include rollback and security implications.
6. Resolve automated and human review findings with additional commits. Do not
   rewrite published history merely to hide review iterations.
7. Mark the PR ready only when its software acceptance criteria pass. Hardware
   or interoperability gates that need the named device must remain explicit
   and must not be inferred from compilation.
8. A reviewer other than the author approves and merges the PR. Prefer squash
   merge unless preserving independently useful commits is intentional. Delete
   the remote feature branch after merge and confirm linked issues close.
9. Pull `main`, rerun the release-relevant checks, and record the merge commit,
   firmware version, image checksum, and hardware evidence in the phase record.

The repository provides focused issue templates, a pull-request checklist, and
a least-privilege GitHub Actions workflow. The workflow repeats the repository
preflight, shell syntax checks, and host tests for every PR and push to `main`.
The syntax checker uses each script's declared Bash or POSIX `sh` interpreter.
Firmware builds remain explicit local checks because their pinned vendor SDKs
and cross toolchains are intentionally not downloaded into a generic CI job.

## Pull-request checklist

- [ ] Scope and linked issues are clear.
- [ ] Design/documentation changes match implementation.
- [ ] Credentials, keys, setup codes, dumps, captures, and generated artifacts
      are absent.
- [ ] Host tests and all affected firmware profiles pass.
- [ ] Application/IRAM/DRAM sizes and remaining partition margin are recorded.
- [ ] Rollback artifact and board security state were verified before flashing.
- [ ] Flashing, eFuse, NVS, commissioning, and reset impacts are disclosed.
- [ ] Hardware evidence distinguishes observed results from pending tests.
- [ ] Review findings are resolved and a non-author approves the merge.

## Phase 2 branch

Phase 2 is developed on `phase/2-protocol-probes` and tracked by GitHub issue
`#1`, with focused issues `#2` (Zigbee), `#3` (Matter), and `#4` (HomeKit HAP).
PR `#5` passed direct native-Matter commissioning, six-zone independence,
reporting, reboot persistence, scoped reset, recommissioning, and soak
validation on exact hardware. It was squash-merged as `01b1efb` under the
repository owner's documented single-engineer approval exception. Zigbee
radio/network admission passed on channel 15. Tuya module interoperability
remains product-compatibility issue `#7`, and native HAP remains optional
backlog issue `#4`.

## Phase 3 branch

Phase 3 was developed on `phase/3-zone-state-core`. PR `#13` was merged as
`d096ff3` after all software gates and the repository owner's documented
single-engineer approval exception. Issues `#8`–`#12` are closed. The detailed
contract and evidence are recorded in
[the Phase 3 plan](PHASE_3_ZONE_STATE_CORE_PLAN.md).

## Phase 4 branch

Phase 4 was developed on `phase/4-ccm-mock-integration` from merged `main`.
Umbrella issue `#14` governs worker issue `#15`, parser issue `#16`, discovery
issue `#17`, and verification issue `#18`. The mock-only boundary, evidence
gates, fixed bounds, delivery slices, and exit criteria are recorded in
[the Phase 4 plan](PHASE_4_CCM_MOCK_INTEGRATION_PLAN.md).

## Phase 5 branch

Phase 5 is developed on `phase/5-production-ui` from merged `main`. Its bounded
UI model, typed action boundary, screen/setup slices, hardware gates, and exit
criteria are recorded in
[the Phase 5 plan](PHASE_5_PRODUCTION_UI_PLAN.md). Umbrella issue `#22` tracks
focused issues `#23`–`#29`.

## Phase 6 branch

Phase 6 is developed on `codex/phase-6-ecosystem-integration` from merged
`main`. Umbrella issue `#32` governs six-zone migration issue `#33`, CCM-backed
protocol integration issue `#34`, Electra Smart backend issue `#35`, and
review/closeout issue `#36`. The emulator/live-hardware boundary, attended
Electra login policy, delivery slices, and gates are recorded in
[the Phase 6 plan](PHASE_6_ECOSYSTEM_BACKEND_INTEGRATION_PLAN.md).
Electra command optimization uses focused issues `#38`--`#41` and stacked PRs
targeting the Phase 6 integration branch. Its baseline/candidate measurement,
compressor-safety, security, and rollback gates are recorded in
[the Electra optimization workflow](ELECTRA_COMMAND_OPTIMIZATION_WORKFLOW.md).
