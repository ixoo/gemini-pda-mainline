# Repository instructions

Build maintainable upstream Linux support for the Gemini PDA. This repository is the project's front
door: what works, the hardware facts, the safety rules and the roadmap. The rest has its own repositories,
all public and all under these same rules:

| Repository | Holds |
| --- | --- |
| [gemini-pda-linux](https://github.com/ixoo/gemini-pda-linux) | Patches, configs, the kernel manifest and the kernel build |
| [gemini-pda-arch](https://github.com/ixoo/gemini-pda-arch) | Packages, RAM root, boot image composer, installer, `flash-boot`, releases |
| [gemini-pda-experiments](https://github.com/ixoo/gemini-pda-experiments) | Every experiment record, with its code and evidence |
| [gemini-pda-qemu](https://github.com/ixoo/gemini-pda-qemu) | The emulator |

Work on each thing in its own repository. Don't add patches or experiments here again.

## Keep work simple

- Deliver the user's requested outcome and stop at that boundary. A pause stops
  work; a checkpoint or commit/push request does not authorize finishing
  unrelated or unfinished development. Clearly label incomplete checkpoints.
- Overengineering is prohibited unless needed to solve a concrete observed
  problem or explicitly requested by the user. Use the smallest correct change.
  Do not add speculative abstractions, frameworks, configuration, generic
  infrastructure, elaborate test harnesses or extra review stages.
- Explain the concrete need before adding significant complexity. Reuse existing
  tools. Resolve material uncertainty before implementation; stop repeating
  unsuccessful repairs when a different diagnosis is needed.
- Use focused tests and review proportional to the actual change and risk.
  Repeat broad checks only after relevant changes or new failures.
- Use the default harness behavior without project-specific agent routing,
  work contracts or workflow measurement requirements. Earlier agent-process
  records are historical, not instructions for new work.
- Preserve unrelated changes. Coordinate all live device access through one
  custodian.
- Sessions work in the main checkout on `main` and push straight to
  `origin/main`, without separate worktrees, branches or PRs unless the owner
  asks. The checkout is shared, so touch only your own files, run
  `git pull --ff-only` before committing, and keep one writer per set of files.

## Project knowledge and reproducibility

- Read [safety](docs/SAFETY.md), [contribution rules](CONTRIBUTING.md) and
  [architecture](docs/ARCHITECTURE.md) before relevant changes. For kernel/build
  work also read gemini-pda-linux's [kernel workflow](https://github.com/ixoo/gemini-pda-linux/blob/main/docs/KERNEL_WORKFLOW.md) and
  [Buildbox](https://github.com/ixoo/gemini-pda-linux/blob/main/docs/BUILDBOX.md). Follow applicable technical and safety rules;
  the lightweight working policy above supersedes older process prescriptions.
- In gemini-pda-linux: pin upstream inputs in `kernel/manifest.json`. Keep one logical change per
  format-patch under `patches/`; every selected series must preserve canonical
  `patches/series` order. Audit profiles when changing manifests or series;
  quarantined historical profiles are not new foundations.
- Keep reusable board options in `configs/gemini.fragment`; isolate experiments
  in named profiles. Prefer standard upstream drivers and interfaces only when
  the observed chip protocol and resource ownership match.
- New drivers start as `=m` modules, so they iterate with `rmmod` and `insmod`
  on the running station and need no boot. Nothing loads them at boot until they
  are proven. Boot-time protections stay built in. Only built-in code, device
  tree or config changes need a new image, so batch those.
- Build kernels in gemini-pda-linux with `./scripts/build-kernel --backend buildbox`. Commit and
  push intended inputs first and use a clean checkout. Never copy source trees
  to Buildbox or fall back to a VM build without an explicit owner request.
  Fetch only validated packages under ignored `artifacts/buildbox/<commit>/`.
- Releases are built, signed and published by GitHub, from a version tag in gemini-pda-arch
  ([how](https://github.com/ixoo/gemini-pda-arch#make-a-release)); its kernel too, not Buildbox's. Only the
  owner approves the signing. Never print, copy or commit the signing keys.
- Reuse prepared sources and separate build outputs. Check free space before
  large operations; clean managed temporary and superseded regenerable data.
  Never opportunistically delete backups, calibration or unique runtime evidence.
- Experiments own chronology and exact evidence; `docs/hardware/` owns durable
  facts; `docs/HARDWARE_SUPPORT.md` owns demonstrated support;
  `docs/ROADMAP.md` owns priorities. Link rather than duplicate.

## Hardware and private evidence

- A build is not hardware support. Record observations, inference, negative
  results and limitations separately, with exact candidate and boot identity.
- Before a boot, state its hypothesis, unique observation and decision branches.
  Use the active experiment's validated candidate, never the newest timestamp.
  Do not repeat identical artifacts without a decision-changing measurement.
- The device is dedicated to this project. Standing owner authorization covers
  reviewed project device tests, their admitted diagnostic effects, required
  shutdown/restarts and reviewed recovery. Proceed without repeated permission
  prompts. Preserve unique evidence before recovery; an explicit pause overrides
  continuation. Physical boot2 selection remains an owner action.
- Standing authorization covers bounded read-only Gemian inspection and private
  analysis of retained captures. Use the RE VM for binary analysis. Retained
  firmware may support private tests; redistribution rights remain separate.
- The mainline station is the working system. Boot Gemian only for investigation
  or recovery, not for restarts or boot2 writes. Boot2 restarts use `poweroff`,
  then the owner selects boot2; a plain `reboot` lands in Gemian unless the owner
  catches it.
- Verify live OS and boot identity. Gemian LAN SSH and mainline USB SSH are
  separate paths; check the known-good Gemian endpoint before declaring SSH
  unavailable. Prefer the ignored mode-0600 key
  `artifacts/credentials/gemini_ed25519` with `IdentitiesOnly=yes` and
  `IdentityAgent=none`; never expose it.
- Standing boot2 installation approval remains: from the running station, write
  with `/usr/lib/gemini/flash-boot IMAGE SHA256` (`flash-boot2` before gemini-boot 7.3.8-7)
  ([station record](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-10-30-mainline-dev-station/README.md)). It
  resolves logical `boot2` from the live GPT and verifies identity, unmounted
  state, size and writability. Confirm stable power first. It skips an already
  matching partition; otherwise it records the predecessor, writes, syncs, drops
  the page cache and requires a matching full readback. Rely on the verified
  project-wide backup; do not make a fresh backup solely for each write. Power off
  cleanly after a verified write; the owner selects boot2 physically. Do not
  replace that handoff with an automatic reboot or substitute another partition.
  From Gemian, when it is already needed, use the reviewed device guard.
- Primary boot, boot3, preloader, NVRAM, GPT and whole-device writes are outside
  that approval. Radio actions, calibration and resource writes require their
  own admitted protocols. Follow the detailed safety rules for diagnostics.
- Return from a completed mainline session to Gemian is authorized only through
  the reviewed recovery path after preserving evidence and verifying live
  identity and recovery-tool identity; confirm changed-boot Gemian afterward.
  No separate restart confirmation is required within this reviewed scope.
  Identity, evidence, finite budgets and stop conditions remain mandatory;
  a timeout does not authorize an unreviewed retry or alternate recovery path.

## Validation and publication

- Standing approval covers reviewed project code, patches, profiles, tooling,
  documentation and sanitized evidence to `origin/main` at
  `https://github.com/ixoo/gemini-pda-mainline.git`. Verify that exact URL before
  pushing. If commit signing is unavailable, use `--no-gpg-sign`.
- Run applicable repository and experiment checks, including the repository's own before publication
  (`./scripts/check-repository` here and in gemini-pda-linux, `./check` in the others), shell syntax/ShellCheck for
  shell changes, and relevant kernel/DT checks. Documentation-only changes need
  no kernel build. State what was and was not tested.
- Inspect the exact staged paths and diff; run `git diff --cached --check`.
  Include new files in applicable syntax, link, license and sensitive-data
  checks. Explain intentional exclusions from a checkpoint.
- Never commit artifacts, raw captures, firmware without redistribution rights,
  proprietary material, credentials, calibration, personal identifiers or
  personal absolute host paths. Sanitized boot IDs and deployment checksums
  remain publishable under standing approval.
- Vendor material is evidence, not automatically reusable code. Preserve source
  rights and actual authorship; never invent a DCO sign-off. Upstream submission
  requires truthful certification and the subsystem's normal review.
