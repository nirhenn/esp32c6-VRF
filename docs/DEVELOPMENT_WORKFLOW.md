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
PR `#5` remains open until direct native-Matter commissioning, six-zone
independence, reporting, reboot persistence, scoped reset, recommissioning,
and soak validation pass on the exact hardware. The observed Zigbee join on
channel 15 closes only radio/network admission. Tuya module interoperability
remains a separate product issue, and native HAP is optional backlog. Hardware
results are recorded as evidence, never inferred from successful builds.

After the Matter gate passes, repeat code/security review, obtain non-author
approval, and merge PR `#5`. Then create the Phase 3 umbrella issue and branch
`phase/3-zone-state-core` from the updated `main`; do not branch Phase 3 from
the unmerged Phase 2 work.
