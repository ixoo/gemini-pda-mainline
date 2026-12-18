# Safety and recovery

Mainline bring-up can make a device unbootable and can cause data loss or hardware stress. This document sets project policy; it is not a guarantee that an experiment is safe.

## Before the first write

- Identify the exact Gemini hardware variant.
- Preserve the original firmware and matching scatter/partition description.
- Back up every readable device-specific partition using a method already proven on that variant.
- Verify that backups are non-empty, record checksums, and store them offline.
- Confirm an independently bootable stock or recovery path.
- Confirm UART access before relying on a kernel that has no display or USB.
- Disconnect or back up removable storage and user data.

Device-specific backups may contain IMEI, serial numbers, MAC addresses, keys, and calibration data. Keep them private and encrypted. Never attach them to an issue.

## Protected areas

Normal project procedures must never write:

- preloader or BootROM-adjacent firmware;
- NVRAM or calibration partitions;
- GPT/partition-table sectors;
- secure-world or modem firmware;
- the primary known-good Android/recovery boot slot;
- a whole-disk device when a named boot partition is intended.

Any future proposal to touch one of these areas requires a separate design and explicit maintainer review. It must not be hidden inside a build or flash helper.

## Development boot policy

- Use a non-primary boot choice reserved for development.
- Package only the kernel, DTB, and initramfs needed for the experiment.
- Print and confirm the resolved target before a write.
- Read back and checksum written data when the toolchain supports it.
- Keep power stable during writes.
- Change one boot-critical variable at a time.

### Device identity before a boot2 write

New and active installers must use the read-only
[`boot2-device-guard.sh`](../scripts/boot2-device-guard.sh) in their remote
deployment shell after resolving `boot2` from the live GPT, and again
immediately before writing. Historical closed experiment installers remain
immutable evidence and must not be reused without this integration.

Source the reviewed library or embed the bytes between its explicit library
markers, pinning the complete source digest in the candidate's installer
validation. Call `boot2_device_guard "$target" "$major_minor"` with the exact
GPT-selected device and its independently obtained, validated live device
number. The guard verifies the block node against sysfs and rejects target
mounts by kernel major:minor, regardless of `/dev/root`, UUID aliases, or bind
mount source text. It derives the actual root from the unique `/` mountinfo
entry and verifies its live sysfs/device-node identity; no root partition number
is assumed. An absent, pseudo-device, malformed, or unresolved root is a refusal.
It verifies that the target is a partition and also rejects use of its whole
parent disk. Holders, target or parent swap aliases, unsupported swap identities,
and a caller outside the init mount namespace are refusals. Missing observations
never count as an inactive device.

The successful output records `target_device`, `target_major_minor`,
`root_device`, and `root_major_minor`. Preserve these in deployment evidence;
pass the observed root number as the optional third argument when pinning the
root across deployment stages. Refuse an empty or duplicate evidence field.
The guard has no write action and requires explicit `--check` when run directly.
Its hardware-free tests are in
[`boot2-device-guard-test.py`](../scripts/boot2-device-guard-test.py).

This metadata check supplements the existing exact target, GPT label, parent,
size, writable-state, power, candidate, checksum, and recovery gates. It does
not lock mounts, inspect other mount namespaces, authorize a write, or replace
full readback. Deployment requires a quiescent known-good OS and the complete
guarded installer; a standalone passing check is not an installation receipt.
The fixture tests do not establish behavior on the named hardware.

### Writing boot2 from the mainline station

The normal path is the running station's
[`/usr/lib/gemini/flash-boot`](https://github.com/ixoo/gemini-pda-arch/blob/main/packages/gemini-boot/flash-boot)
(`flash-boot2` before gemini-boot 7.3.8-7),
by owner decision on 2026-10-30, restated on 2026-11-02: "you can write it
directly from mainline, no gemian needed". The station's root is RAM, so boot2 is
not its active root once loaded. No Gemian boot is needed.

`flash-boot IMAGE SHA256` refuses unless the image is exactly 16 MiB with that
SHA-256 and exactly one `mmcblk0` partition is named `boot2`, with matching sysfs
and device-node numbers, 16 MiB, writable, neither mounted nor swap. It records
the predecessor, skips a matching partition, writes with `fsync`, drops the page
cache and requires a matching full readback. The station has no `bash`, so
`boot2-device-guard.sh` does not run there and `flash-boot`'s own checks stand in
for it. They do not cover the guard's holder or mount-namespace checks, so keep
the station quiescent during a write: no test running, stable power. Afterward use
`poweroff`; the owner selects boot2. The guard still applies to writes from Gemian, with one
exception: [`gemini-install`](https://github.com/ixoo/gemini-pda-arch/blob/main/install/gemini-install), the
installer for other people's Gemini, runs `flash-boot` from Gemian with the same checks, after it saved
what `boot2` held.

## Standing project device authorization

On 2026-09-11 the owner confirmed that the device is fully dedicated to this
project and authorized progress without repeated permission requests. This
covers reviewed project device tests, their admitted diagnostic effects,
required shutdown/restarts and reviewed recovery procedures. Once the
applicable protocol is ready, proceed within its scope without another
approval prompt.

Exact identity, hypothesis, finite effect budgets, evidence preservation,
deployment guards and stop conditions still apply. Protected-area restrictions
remain in force. An explicit pause stops work. Boot2's clean-shutdown and
owner-operated physical selection remain the installation handoff; standing
authorization does not supply a missing physical action or permit guessed
bootloader controls. A timeout alone does not authorize an unreviewed retry.

## Standing Gemian inspection authorization

The owner authorizes use of existing private firmware/partition/userspace
captures for reverse engineering, and bounded read-only inspection of the
known-good Gemian Linux system. Retained raw evidence stays access-restricted
and ignored; analysis does not grant redistribution rights. Inspect individual
source licenses separately from firmware licenses before reusing code.

Locally supplied retained firmware blobs are an accepted development and
otherwise admitted device-test path. Pin their exact identities and load them
through a documented standard interface; replacing them with open firmware is
not a prerequisite for upstream host support. Keep calibration private. Do not
commit raw firmware blobs without verified redistribution rights. Unresolved
redistribution alone is not a blocker to private analysis or the authorized local test path;
abandonment does not supply a publishing license.

Gemian is for investigation and recovery; routine station restarts and boot2
writes do not go through it. Returning a completed, attributable mainline
session to Gemian is
permitted through its reviewed native recovery path. Assign one device
custodian, preserve pending unique evidence and verify the exact live kernel,
boot identity and required recovery binary before requesting that transition.
The standing project authorization covers this reviewed restart without
separate owner confirmation. Preserve available evidence before the transition;
an observation timeout or logging deadline does not justify an unreviewed
recovery action. When an actual physical owner action is needed, wait for it.
Require a changed boot identity and known-good Gemian confirmation afterward.
Missing or mismatched observations defer the transition; never guess bootloader
controls, interrupt an admitted experiment, or reinterpret this as automatic
boot2 selection. The existing post-install clean-shutdown rule remains intact.

Gemian supplies a reference implementation to inspect, not proof that every
peripheral is active. Confirm actual bindings and resource/firmware state. Keep
inspection bounded and avoid incidental thermal samples, debug transactions,
radio control or calibration operations. Such effects need their own protocol;
this authorization adds no partition or firmware writes. All tasks share the
same physical access queue, even when no new boot2 image is needed.

## Standing retained-RAM diagnostic authorization

The device owner gives standing authorization for isolated, default-off early
boot diagnostics to write short attributable records only within an existing,
DT-reserved persistent-RAM range when all of the following are true:

- the exact physical range, record bytes, maximum write count, and recovery
  reader are documented and validated before build;
- any pre-DT access has an exact physical fingerprint, proves the required
  exception level and MMU/cache state, preserves the boot ABI, and refuses on
  every mismatch before its first write;
- every writer owns one bounded slot, commits data before metadata, performs a
  full ordered readback, and never clears, repairs, retries, or overwrites a
  nonempty slot;
- the diagnostic performs no storage, firmware, I2C, regulator, clock, CPU
  admission, timer, watchdog, reset, or power operation at runtime; and
- Buildbox provenance, guarded live-GPT `boot2` deployment, full-partition
  readback, one physical selection, known-good recovery, and clean shutdown
  remain mandatory.

This standing authorization removes a repeated approval prompt; it does not
relax any gate above and does not cover a new physical range or effect class.
Primary `boot`, `boot3`, preloader, NVRAM, GPT, firmware, and whole-device
writes remain outside it and require separate review.

## Clocks, regulators, and thermals

Incorrect values can corrupt memory, overheat components, or damage hardware.

- Begin with conservative, known-initialized settings.
- Do not enable DVFS until fixed-frequency boot is stable.
- Do not guess voltage tables or thermal limits.
- Treat vendor values as evidence requiring validation, not as permission to overclock.
- Keep an independent way to remove power during early regulator/thermal tests.

## Publishing logs

Before uploading, remove:

- IMEI and modem identifiers;
- serial numbers and MAC addresses;
- Wi-Fi credentials;
- filesystem UUIDs when they identify personal media;
- keys, tokens, crash dumps containing user memory, and partition contents.
- personal absolute host paths that expose usernames; use repository-relative
  paths or neutral role placeholders in published commands.

State what was redacted so another contributor does not mistake missing fields for device behavior.

## Stop conditions

Stop testing and return to a known-good boot path after unexpected heat, battery swelling, charging anomalies, repeated filesystem errors, memory corruption, watchdog loops, or any change in recovery behavior. Open a safety-labeled issue with non-sensitive evidence before repeating the test.
