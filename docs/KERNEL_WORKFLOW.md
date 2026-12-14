# From a kernel to the device

The kernel is built in [gemini-pda-linux](https://github.com/ixoo/gemini-pda-linux), where
[its workflow](https://github.com/ixoo/gemini-pda-linux/blob/main/docs/KERNEL_WORKFLOW.md) explains the pinned inputs, the patch series, the
profiles and the build. This page starts with a built kernel package: how it becomes a boot image, gets
onto the device and is tested there. Exact builds and runtime history are in
[gemini-pda-experiments](https://github.com/ixoo/gemini-pda-experiments).

Read [SAFETY.md](SAFETY.md) before creating a device artifact or writing a partition.

## Building an LK boot candidate

A kernel package is not a boot candidate. The retained LK requires an
Android-v0 container with pinned load addresses, a deterministic initramfs,
the selected DTB, and LK-specific validation.

Early reusable builders live with the handoff experiments:

- [LK handoff alignment](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-16-lk-handoff-alignment/README.md);
- [USB gadget diagnostic](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-16-usb-gadget-diagnostic/README.md).

Later candidates have purpose-built constructors and validators in their own
experiment directories. The experiment README is the authority for:

- exact baseline package and artifact identities;
- permitted kernel, DTB, initramfs, and header deltas;
- build command and output inventory;
- prohibited devices, subsystems, and hardware actions;
- mutation and result validators;
- whether the candidate is current, superseded, rejected, or closed.

Do not reproduce a candidate from prose in a general documentation file. Do not
boot an artifact whose experiment says it is superseded, rejected, unvalidated,
or closed to repetition.

The [experiment index](https://github.com/ixoo/gemini-pda-experiments/blob/main/README.md) identifies the latest
decisive result and owns all candidate-attribution details.

## Boot selection and device installation

Building and validating do not select a slot or write hardware.

Static analysis of the retained LK associates `boot2` and `boot3` with hardware
key paths and found no supported Gemian software destination for either. The
owner therefore selects `boot2` physically. Do not substitute kexec; it would
bypass required LK DT and reserved-memory fixups. See the
[boot-selection audit](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-boot-contract-recovery/results/lk-boot2-software-selection-audit-20260718.txt).

Any installation must follow [SAFETY.md](SAFETY.md) and the repository's
guarded `boot2` policy. The normal path is `flash-boot2` on the running station;
[Writing boot2 from the mainline station](SAFETY.md#writing-boot2-from-the-mainline-station)
says what it checks. No Gemian boot is needed:

- resolve the logical label from the live GPT every time;
- prove the target is inactive, unmounted, writable, correctly sized, and not
  the active root;
- record the predecessor checksum, but do not create a fresh partition backup
  solely for the write; rely on the verified project-wide device backup
  captured at project start;
- pad only to the exact partition size;
- write, synchronize, flush, and require a full-partition readback match;
- never substitute `boot`, `boot3`, preloader, NVRAM, GPT, or a whole device;
- after a verified write, shut down cleanly with `poweroff` so the owner can
  physically select `boot2`; never reboot automatically.

A partition checksum proves stored bytes, not selection or runtime execution.

## Developing on the station with modules

The [mainline station](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-10-30-mainline-dev-station/README.md)
is the boot image on `boot2`: a RAM root, reached over USB SSH, that hands over to the
[Arch root](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-11-06-gemini-arch-root/README.md) on microSD, the daily system.
Both are built in [gemini-pda-arch](https://github.com/ixoo/gemini-pda-arch): `image/compose-station.py`
makes the boot image from a kernel package built here.

- **New drivers are modules.** Build them `=m` in the `mt6797-a53-station-dvfs`
  profile, the one boot2 runs. Check the profile before composing an image: the
  `mt6797-a53-station` and `mt6797-a53-station-a72` profiles lack later options.
- **Iterate without a boot.** Build from a pushed commit, fetch with the same
  `KERNEL_PROFILE` and `BUILD_MODULES=1`, copy the `.ko` to the station's RAM,
  check its hash, then `rmmod` and `insmod`. VM compile checks are fine between
  builds; anything loaded on the device comes from Buildbox. A module only loads
  on a kernel with a matching build, so compare `Image.gz` with the running image.
- **Nothing loads at boot until proven.** Keep unproven modules out of the RAM
  root and init.
- **A first load is special.** It happens once a boot, and some state only shows
  there. Later loads on the same boot do not retest it.
- **A new image is only for what a module can't carry:** built-in code, device
  tree and kernel config. Batch those, because each needs the owner to select
  boot2. Compare the composed image's `station.json` with the running image's
  before writing.
- **Restarts** use `poweroff`, then the owner selects boot2. A plain `reboot` lands
  in Gemian unless the owner catches it. Gemian is for investigation and recovery.
- **One custodian** runs device tests: one exact request at a time, naming package
  and hashes, every hardware effect, hypothesis, decision table and a finite run.
  Effects new to the device need the owner's direction or an admitted protocol.

## Runtime evidence

Before a device boot, the experiment must state:

1. the kernel, DT, configuration, and hardware hypothesis;
2. the unique evidence attributable to that candidate;
3. how each possible result changes the next action.

Do not spend a boot on a kernel/DT/config-identical derivative unless it adds a
durable independent observation path with a decision-changing result. Marker
text alone is insufficient.

Runtime claims must identify:

- named hardware and exact candidate;
- boot-selection and serviceability evidence;
- repetition count;
- observations versus inference;
- negative space;
- recovery outcome and post-cycle integrity where relevant.

Record those details under `experiments/<date>-<name>/`. Promote only the
bounded current conclusion to [HARDWARE_SUPPORT.md](HARDWARE_SUPPORT.md) or a
focused hardware document.

## Local validation dependencies

The common gate requires Python 3, Git, Bash, jq, ShellCheck and PyYAML. Use an
ignored reusable environment rather than changing the system Python:

```sh
python3 -m venv artifacts/tooling/repository-checks
artifacts/tooling/repository-checks/bin/python3 -m pip install PyYAML==6.0.3
artifacts/tooling/repository-checks/bin/python3 scripts/check-repository
```

With those dependencies already installed, `./scripts/check-repository` is
equivalent.
A clean checkout can check a complete integration range with
`./scripts/check-repository --base BASE_COMMIT`. CI runs only when a version
tag such as `v1` is pushed, and then checks every change since the previous
version tag. The manual CI workflow accepts the same optional `base` revision.

## Repository publication gate

Before committing or pushing any repository change, including documentation:

Run `./scripts/check-repository` for the common offline gate. It does not replace experiment-specific
tests or hardware acceptance.

1. stage the intended scope and inspect the complete staged name/status and
   diffstat, including newly added files;
2. run `git diff --cached --check`;
3. run Bash syntax and ShellCheck for every staged shell script, plus the
   applicable Python, C, binding, Device Tree, patch, link, and experiment
   contract checks;
4. scan staged text for credentials, private identifiers, proprietary material,
   and personal absolute host paths; use repository-relative paths or neutral
   role placeholders in published instructions; and
5. verify that no generated kernel package, boot image, partition capture,
   firmware, or path below `artifacts/` is staged.

Point-in-time validation output belongs in the associated experiment. Durable
documents retain only the current conclusion or invariant and link to that
record; ordered follow-up remains in the roadmap.

## Exporting artifacts

After reviewing the guest package or candidate:

```sh
./scripts/dev-vm export-artifacts
./scripts/dev-vm export-artifact boot-candidates/EXACT-DIRECTORY
```

The first command creates a timestamped, Git-ignored host copy of guest
artifacts. The second copies one exact path to `artifacts/vm-export/` and
refuses to overwrite it.

Verify checksums and provenance before any transfer or installation. Generated
kernel trees, packages, private device captures, credentials, raw partition
images, and proprietary firmware remain outside Git.
