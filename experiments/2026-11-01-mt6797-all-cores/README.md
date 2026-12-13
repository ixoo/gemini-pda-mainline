# Experiment: all ten MT6797 cores online on the station

## Record

| Field | Value |
| --- | --- |
| ID | `2026-11-01-mt6797-all-cores` |
| Status | `running`; bring-up attempt 2 passed on one boot: both A72s online beside the station, a finite load on each, idle, and a clean reboot. A 30 min soak also passed on one boot, with every hash correct, and the cluster map reads 4+4+2 with the A72s joining late. Idle cost measured, and again per cluster in R1 (2026-11-13, A72 pair about 90 mW idle, CPU4-7 about 45 mW). R1 also passed bring-up, a 30 min soak and hotplug on the release base, with the A72s unmanaged at 750 MHz. Steps 4-9 (A72 frequency and voltage, cooling, capacity, energy model, init loading) are built as 0701-0706 and compile-checked only; 0700 regressed on station-work-101 and is withdrawn; their device tests T4a-T9 await owner approval, and the owner accepted the Spectre-v2 report for a release default on 2026-11-11 |
| Subsystem | MT6797 Cortex-A72 CPU8/CPU9, arm64 late CPU admission, DA9214 BUCKB, PMIC wrapper |
| Device variant | Planet Computers Gemini PDA, MT6797X, named development unit |
| Date(s) | 2026-11-01 |
| Investigator(s) | Gemini mainline project |
| Tracking issue | None; the [roadmap](../../docs/ROADMAP.md) has A72 default integration parked, and the owner has now asked for it |

## Question or hypothesis

CPU8 and CPU9 have run on mainline, but only on isolated candidates. What is the
smallest change that gets all ten cores online on the normal station kernel,
next to Wi-Fi, audio and GNSS?

Hypothesis: the hardware sequence is already known and repeatable, and almost
all of the roughly 190 A72 patches are one-shot gating and evidence capture, not
things the cores need. A small module plus three small built-in changes should
be enough. This is untested. The source review below supports it; only a boot
can show it.

## Provenance and environment

- Reviewed at `origin/main` `97c55871`, in the station tree (series
  `patches/series-a53-station`, a compile tree prepared in the development VM)
  and the kernel configuration of the package built from `7ab57de0`.
- The station boots with `maxcpus=8`. Its configuration has every A72 option off
  (`MTK_MT6797_A72_*`, `ARM64_MT6797_A72_CAPABILITY_PROFILE`), and also
  `MTK_MT6797_DVFSP_HANDOFF` and `REGULATOR_DA9213_LEGACY`.
- Nothing was built or run for this record.

## Safety assessment

This record changes nothing on the device. The bring-up it proposes writes the
DA9214 BUCKB enable bit, SPM, the TOPRGU PWRAP reset and MCUCFG DCM, and makes
the secure SRAM-LDO call. Under [safety](../../docs/SAFETY.md) those need an
admitted protocol and the owner's approval, so the protocol is drafted here and
**is not yet admitted**. The read-only request below needs no new approval.

No voltage or frequency value is changed. BUCKB stays on the selector the
preloader left (`0x46`, 1.0 V by the register encoding; never measured on the
pin), and the B cluster stays at the 750 MHz that firmware sets. Thermal
protection stays as it is on the station.

## What is proven, inferred and unknown

### Observed

- Both A72s came online under mainline Linux 7.1.3 on at least nine distinct
  boot IDs, for example the
  [same-boot CPU9 run](../2026-08-31-mainline-a72-cpu9-same-boot-successor/README.md),
  the [topology run](../2026-09-02-mainline-mt6797-cpu-map/README.md) and the
  [integrated run](../2026-09-04-mt6797-a72-frequency-observation/results/zero-divider-runtime-pass-20260904.txt).
- They kept exact affinity and independent scheduler accounting, and passed
  [concurrent multi-line RAM checks](../2026-09-02-mainline-dual-a72-concurrent-multiline/README.md).
  All of these were short, bounded runs.
- CPU9 alone [went down and came back](../2026-09-02-mainline-a72-hotplug-lifecycle-gate/README.md)
  with CPU8 retained. The last-A72 power-down was never run on mainline.
- Live values during those runs: B 750 MHz, LL 897 MHz, L 1274 MHz, CCI
  629.5 MHz, and a temperature rise of up to 6.3 C under the bounded load. A
  second boot [failed its thermal comparison](../2026-09-04-mt6797-a72-frequency-observation/results/cold-rise-runtime-thermal-rejected.txt)
  against the first, so the thermal behaviour is not settled. No long load has
  ever run.
- The sequence those runs used, from patches
  [0390](../../patches/v7.1.3/0390-soc-mediatek-add-serialized-A72-platform-effects.patch),
  [0294](../../patches/v7.1.3/0294-regulator-add-positive-DA921x-Buck-B-provider-transaction.patch)
  and [0392](../../patches/v7.1.3/0392-soc-mediatek-add-one-shot-A72-SRAM-LDO-owner.patch):

  | Step | Operation | Proven state |
  | --- | --- | --- |
  | 1 | SPM `0x10006218` bit 0 set (MP2 reset release) | `0x00010132` to `0x00010133` |
  | 2 | Ordering read of `0x102224a0` | |
  | 3 | Assert TOPRGU PWRAP SPI reset | status 1 |
  | 4 | DA9214 `0x5e` from `0x00` to `0x01` over I2C6 at `0x68`, then wait | selectors stay `0x46` |
  | 5 | SPM `0x10006290` clear bits 1:0 | `0x2` to `0x0` |
  | 6 | Deassert PWRAP reset, wait 240 to 260 us | status 0 |
  | 7 | SMC `0xc20003bf` with 110000 (SRAM LDO 1.1 V), wait 240 us | selector `0x102222b0` bits 11:0 reads `0x8fb` twice |
  | 8 | PSCI `CPU_ON` for `0x200` | CPU8 online |
  | 9 | MCUCFG `0x10222274`: write `0x0f`, then `0x0d` | CPU8 online, CPU9 not yet |
  | 10 | PSCI `CPU_ON` for `0x201` | no further cluster step |

- On the station, by source: `add_cpu()` is the only entry needed;
  `machine_restart()` and `machine_power_off()` use `smp_send_stop()`, while only
  `machine_shutdown()`, used by kexec, needs CPUs to go offline.

### Inferred

- **The firmware offers no Spectre workaround calls.** It implements PSCI v0.2,
  and Linux only probes SMCCC 1.1 on PSCI 1.0 or later. So on an A72,
  `spectre_v2_enable_mitigation()` ends as vulnerable, and
  `spectre_bhb_enable_mitigation()` stops early because of that. If so, the
  mitigation callbacks need no boot-time patching for the A72s. The read-only
  request checks the first half of this.
- **Most of the existing machinery is not needed by the hardware.** The
  transaction owners, tokens, retained-RAM ledgers, P30E checkpoints and identity
  hashes exist to make one-shot experiments attributable. Their configuration
  hashes bind to exact old kernels, so they cannot simply be enabled on the
  station anyway. Quarantined profiles are not foundations, so new work goes in
  new patches.
- **PWRAP concurrency is a new risk the proven runs did not face.** Steps 3 to 6
  hold the PMIC wrapper's SPI side in reset for over a millisecond. Those runs
  were quiet. The station has the fuel gauge, the battery-temperature AUXADC, and
  audio and Wi-Fi regulators all using the wrapper. A transaction during the
  window could time out or leave the wrapper stuck. Two bring-ups beside that
  traffic showed no PMIC error, which is too few to exclude it.
- A correction to [the PCM study](../2026-10-31-mt6797-vendor-cpu-policy-re/results/pcm-idvfs-ownership.md):
  it labels `0x1100e000` as PWRAP, but the device tree has I2C6 there. That fits
  the PCM's job of driving the DA9214 directly. The evidence file stays as
  recorded.

### Unknown

- Whether I2C6 is bound on the station. Its tree overrides the controller to
  `mediatek,mt6797-i2c`, while every proven write used
  `mediatek,mt6797-idvfs-i2c` with the DVFSP handoff, and that handoff is off in
  the station configuration.
- Whether the station's A72-off register state matches the proven one.
- How much battery two idle, always-on A72s cost. There is no CPU idle driver, so
  they sit in WFI with the cluster powered.
- Behaviour under long load, across many cold boots, and on any other unit.
- Whether the 750 MHz B clock is stable across boots in general; it is the only
  value ever seen, and the sample is small.
- Why the vendor resets PWRAP during the window. The sequence is copied, not
  understood.

## Why the cores are not simply online today

1. **Rail and isolation.** `CPU_ON` is unsafe until steps 1 to 7 are done. Step 4
   needs I2C6, which does not exist when `smp_init()` runs, so these cores must
   come up late. The same is true of the vendor kernel, which boots with
   `maxcpus=5`.
2. **Late CPU capabilities.** Boot detects capabilities on A53s only. An A72 then
   has five local capabilities the system never set (`ARM64_SPECTRE_V2`,
   `ARM64_SPECTRE_V4`, `ARM64_SPECTRE_BHB`, `ARM64_WORKAROUND_1742098`,
   `ARM64_WORKAROUND_SPECULATIVE_AT`), and `verify_local_cpu_caps()` kills it.
   The old stack seeded these before finalization. This must be built in.
3. **The gate.** `mt6797_psci_cpu_boot()` refuses CPU8 and CPU9 by default. That
   refusal is correct until a sequence exists, and it must stay the default.

## Proposed design

Four patches, new work on the station series, written after the owner approved
this design on 2026-11-01:

| Patch | What | Where |
| --- | --- | --- |
| [0424](../../patches/proposals/0424-arm64-set-the-capabilities-of-the-late-MT6797-A72s.patch) | Set the five capability bits before finalization, on this board only | Built in: capabilities cannot change after boot |
| [0425](../../patches/proposals/0425-arm64-mediatek-let-the-MT6797-A72-gate-open.patch) | A gate-open call, so `cpu_boot` reaches PSCI only after the sequence ran | Built in: `cpu_ops` is in the Image |
| [0426](../../patches/proposals/0426-soc-mediatek-pmic-wrap-let-a-caller-hold-PMIC-access.patch) | A mutex in the PMIC wrapper's regmap accessors, held across steps 1 to 6 (regmap already sleeps here, so waiters just sleep) | Built in: the wrapper driver is built in |
| [0427](../../patches/proposals/0427-soc-mediatek-bring-up-the-MT6797-A72-pair-from-a-mod.patch) | `mt6797-a72`: runs steps 1 to 10, then `add_cpu(8)` and `add_cpu(9)` | A module, so it can be retried across loads without a boot |

Loading the module is the only trigger. Later the station's init loads it, and
that is "all cores online in normal use".

Choices that keep it small:

- **One-way.** The A72s come up once and stay up, with `cpu_can_disable` still
  false. The missing vendor inverse stops mattering, and no down path is carried.
  The cost is no offlining, which also rules out kexec (`BUG_ON` in
  `smp_shutdown_nonboot_cpus()`).
- **No clock or voltage control.** Fixed 750 MHz, 1.0 V and SRAM 1.1 V. The vendor
  table runs 845 MHz at 800 mV on this unit, so this point is not aggressive by
  that table. No cpufreq means no throttling either, so the protection stays the
  existing power-off and hardware reset.
- **Reuse the proven I2C path.** Set the idvfs compatible and turn the DVFSP
  handoff on for the station, rather than a new, untested transport. It is large
  (3350 lines), but it exists and it checks that the CSPM firmware is stopped.
  Replacing it with something smaller can come after the cores work.
- **Refuse on any mismatch.** The module checks the prestate in the table and does
  nothing if it differs. Nothing is retried.

All of this is opt-in, through the `mt6797-a53-station-a72` profile and
`mt6797-gemini-pda-station-a72.dtb` ([0428](../../patches/proposals/0428-soc-mediatek-keep-the-MT6797-A72-boot-changes-opt-in.patch)).
The plain station carries the patches with their options off, keeps its device tree,
and gains only three unused exported functions, an unused flag and an unused mutex. Its accessors
take no new lock. What the opt-in profile does at every boot is the next section.

What the A72s would lack: Spectre v2, v4 and BHB mitigation (firmware has none, if
the inference holds). The A53s are not affected either way.

## What the A72 profile does at every boot

The custodian asked this before flashing anything with the handoff on. Approving the
patches did not approve this running at each boot, and the owner has since approved it
for one test boot only. It
applies only to the `mt6797-a53-station-a72` profile with its device tree, and it
applies even if the module is never loaded.

Evidence: source of the station series, undefined symbols of the compiled handoff
object, and the resolved `kernel.config` and `System.map` of Buildbox package
`eff98241...` (job `e1add137...-mt6797-a53-station-m1`), whose options match this
profile. **None of this has booted on the station configuration.** Older candidates ran
the same handoff, but never beside Wi-Fi, audio and GNSS.

| Target | At boot | What stops anything more |
| --- | --- | --- |
| DA9214 | **No transfer and no write.** The adapter registers and the client appears, with no bus traffic | `REGULATOR_DA9211` and `REGULATOR_DA9213_LEGACY` are off and no such module is packaged. The adapter sets no detect class, so nothing scans the bus. The only kernel writer is `mt6797-a72.ko` |
| Any regulator or PMIC | No access. The handoff and I2C code call no regulator or PMIC function | Absent from the code path |
| DVFS and PCM (CSPM) | Reads only: exact stopped-signature samples at probe and 100 ms later (45 s before 0446) | No `writel` in the handoff source. The object's only register-map import is `regmap_read`. `mt6797_dvfsp_cspm_execute` exists, but its only caller (the clock backend) is not built |
| Infracfg | Reads only, to observe the clock gate | As above |
| Clocks | **Yes.** `I2C_APPM` goes one balanced enable and disable through the clock framework, so firmware's ungated clock ends gated. I2C6 then enables and disables its main and AP-DMA clocks once at probe | The gate is the point of the handoff. A mismatch faults it and I2C6 stays unusable. The AP-DMA clock is reference-counted, and by source the keyboard's I2C already toggles it |
| I2C6 controller | **Yes, its own registers only.** `mtk_i2c_init_hw()` clears flags and sets timing. It writes `0` to the start register, which starts nothing | Existing driver behaviour, the same as the other I2C buses |
| SCP | No access | The firmware-writer attestation option is **off**, so this configuration does not check the SCP is stopped. Binding I2C6 does not start or signal it |
| Secure firmware | No SMC from the handoff or I2C driver. 0424's A53 callbacks make no SMC with no SMCCC conduit | Conduit check in 0424 |

Behaviour worth noting:

- **Correction:** this record first said boot does not wait on the handoff. That was
  wrong, and boot `7dd24578` showed it: `kernel_init()` calls `async_synchronize_full()`
  before `/init`, so the async probe's wait held `/init` for its whole late check.
  [0446](../../patches/proposals/0446-soc-mediatek-stop-the-DVFSP-handoff-holding-up-init.patch)
  runs that check after 100 ms instead of 45 s, and the module repeats it just before
  its write, refusing on a mismatch.
- I2C6 binds after that check, and only if the CSPM signature matches exactly. On a
  mismatch it reports `access_grant=denied`, I2C6 stays unusable, and the module refuses.
- **A new path exists for root.** `I2C_CHARDEV=y` makes the bus reachable as a new
  `/dev/i2c-N`, so `i2cset` from a shell could write the DA9214, including changing a
  voltage selector. Nothing does this, and the kernel guards above do not cover
  it. **Do not point I2C tools at that bus.** It should number after the existing two,
  because it binds last; confirm on the first boot.
- 0424 sets five capability bits at boot and runs each one's callback on the A53s, which
  read ID registers and report unaffected. No device register is touched, by source.

Unproven until a boot shows it: that the clock change disturbs nothing else, that these
effects hold together beside the station's other drivers, and that the CSPM signature
still matches on this kernel. The first check on that boot is the handoff's log line and
`0x1100e000.i2c` binding, with everything else unchanged.

## Boot order

Agreed with the custodian's default: boot the audio and Wi-Fi work first without this
profile, then this profile alone as its own boot, so a failure can be attributed. Main's
plain station no longer carries these effects, so nothing needs backing out.

## Associated code

Patches 0424-0428, and [the opt-in fragment](../../configs/gemini-a53-station-a72.fragment). The module has
no DT binding document yet; that belongs with upstream work.

Choices made while writing them:

- **Capabilities:** an audit of every A72 match in the errata tables gives the five
  bits for this configuration. `ARM64_SPECTRE_V3A` also matches A72 but only exists
  with `RANDOMIZE_BASE`, which the station has off, so the option depends on it being
  off. If SMCCC 1.1 is present the bits stay clear and the A72s are rejected, rather
  than run with vectors nothing patched.
- **BUCKB settle:** 1 ms, the vendor's value. The old code carries both a 100 us and
  a 1000 us constant, and which one ran was not resolved. Longer is the cautious side.
- **Topology:** the station tree deletes `cpu-map`, so the cores came up flat, as in the
  proven [RAM run](../2026-09-02-mainline-dual-a72-ram-coherency/README.md). Restoring 4+4+2
  changes A53 scheduling too, so [0455](../../patches/proposals/0455-arm64-dts-mediatek-describe-the-clusters-on-the-Gemin.patch) restores it in the
  A72 tree only. The plain station stays flat. See "Cluster map" below.
- **Load failure:** a failed probe fails the load and leaves no driver. A retry is safe
  only before the isolation clear, and the off-state check refuses any retry after it.

Tested: compile only, in the development VM, for the changed objects and the station
DTB, and strict checkpatch reports only the missing `Signed-off-by`, which is left for
the owner. Nothing built in the VM is booted.

## Procedure

### Read-only reading on the running station (done)

Unique observation: the station's own state, which no earlier run could show.

```sh
uname -r; cat /proc/sys/kernel/random/boot_id; cat /proc/cmdline
for f in present online offline; do echo "$f $(cat /sys/devices/system/cpu/$f)"; done
dmesg | grep -iE 'psci|smccc|mt6797-psci|dvfsp|detected:'
grep . /sys/devices/system/cpu/vulnerabilities/*
ls -l /sys/bus/platform/devices/1100e000.i2c/driver /sys/bus/i2c/devices/
for a in 0x10006188 0x1000618c 0x10006218 0x10006240 0x10006244 0x10006290 0x10222274; do
  echo "$a $(busybox devmem $a 32)"
done
for f in current_now voltage_now temp status; do echo "$f $(cat /sys/class/power_supply/battery/$f)"; done
grep . /sys/class/thermal/thermal_zone*/temp
```

Every devmem address was read directly in the A72-off state by the
[platform snapshot](../2026-08-24-mainline-a72-platform-snapshot-first-read/results/runtime-attempt-1-pass-20260825.txt).
No I2C, write, CPU or module action. Stop rule: if a read hangs, stop, do not
retry, and report; the watchdog returns the device to Gemian, and then a
physical boot2 selection brings the station back.

| Observation | Decision |
| --- | --- |
| SPM and MCUCFG match the proven `2a00005c 2a00004c`-class state: `0x10006218=00010132`, `0x10006290=00000002`, `0x10222274` bits 6:0 clear | Same prestate; the table applies |
| Any of those differs | Explain the difference before writing code |
| No SMCCC 1.1 in dmesg | Capability bits alone are enough, as designed |
| SMCCC 1.1 present, or a workaround reported | Mitigation seeding must be redesigned |
| `1100e000.i2c` bound or deferred | Sets what the DT change must undo |

The current and temperature lines are the baseline for the battery cost.

### Boot-only test (owner-approved, one boot, not run)

The owner approved on 2026-11-01 one boot of the `mt6797-a53-station-a72` profile with
the module not loaded, after the audio and Wi-Fi boot. This approves the at-every-boot
effects above for this one boot, and no module load.

Hypothesis: with the handoff on and I2C6 rebound, the station behaves as before, I2C6
binds and the DA9214 sees no traffic. Unique observation: these effects on the station's
own configuration, beside its other drivers.

Attribution: build the profile from the same commit as the last good plain-station boot
(if that commit has 0424-0428), so the options and device tree are the only difference.
Compose with `station-dt.sh` from `mt6797-gemini-pda-station-a72.dtb`, and leave
`mt6797-a72.ko` out of the initramfs module list. Station init loads only named modules,
and `UEVENT_HELPER` is off, so nothing can then load it.

After at least 60 s of uptime, read:

```sh
uname -r; cat /proc/sys/kernel/random/boot_id; cat /proc/cmdline
for f in present online offline; do echo "$f $(cat /sys/devices/system/cpu/$f)"; done
dmesg | grep -iE 'dvfsp|1100e000|I2C6_GUARD|mt6797-a72|CPU features: detected|SMCCC'
ls -l /sys/bus/platform/devices/1100e000.i2c/driver /sys/bus/i2c/devices/
grep . /sys/devices/system/cpu/vulnerabilities/spectre_v2 /sys/devices/system/cpu/vulnerabilities/spec_store_bypass
for a in 0x10006188 0x1000618c 0x10006218 0x10006240 0x10006244 0x10006290 0x10222274; do
  echo "$a $(busybox devmem $a 32)"
done
for f in voltage_now temp status; do echo "$f $(cat /sys/class/power_supply/battery/$f)"; done
grep . /sys/class/thermal/thermal_zone*/temp
```

Then the custodian's usual regression: keyboard, USB SSH, Wi-Fi, audio, GNSS and display,
and about 10 minutes of normal use with the same reads repeated at the end.

| Observation | Meaning | Next |
| --- | --- | --- |
| `access_grant=ready`, `1100e000.i2c` bound, registers as before, regression passes | Boot effects are acceptable | Ask the owner to admit the bring-up test |
| `access_grant=denied` or another handoff fault, station otherwise fine | The module would refuse; no harm shown | Keep the log, explain it, no repeat boot |
| I2C6 does not bind and no handoff line appears | Probe or dependency problem | Keep the log and read the deferred list, no repeat boot |
| The existing I2C bus numbers change | A tool may read the wrong bus | Stop those tools and fix numbering first |
| Registers differ from the reading | Boot changed A72 state | Stop, explain before any module test |
| Regression fails: keyboard, Wi-Fi, audio, GNSS or PMIC reads | Attributable to these effects | Return to the previous image, investigate offline |
| No boot | Built-in change or DT | Watchdog or owner to Gemian, reinstall the previous boot2, no repeat |

Stop rules: do not load the module, do not use I2C tools on the new bus, make no register
writes, and do not repeat the boot without a new decision. Stop on the safety document's
conditions: unexpected heat, charging anomalies, repeated filesystem errors or
watchdog loops. Recovery that needs the owner: selecting boot2, and returning to Gemian
if the boot fails.

Candidate for this boot: package `af871fff...` (job
`39fde673...-mt6797-a53-station-a72-m1`, Buildbox-2), Image.gz `42b794d6...`, against
the plain package `3700c7b9...` from `b36b2f7f`, Image.gz `933a7d70...`, which passed
boot `24465562`. `scripts/buildbox` builds only a branch tip, so this came from main's
`39fde673`, whose `patches`, `configs`, `kernel` and `scripts` are identical to
`b36b2f7f`; the two packages record the same patchset `d96acd6b...`.

What differs from the plain package:

- Configuration: `ARM64_MT6797_LATE_A72=y`, `MTK_MT6797_DVFSP_HANDOFF=y`,
  `MTK_MT6797_A72=m`, and `MTK_MT6797_DVFSP_STATE_DECODERS=y`, which the handoff brings.
- Image: those options' code, which includes the taken wrapper mutex and the handoff's
  I2C paths.
- Device tree: `mt6797-gemini-pda-station-a72.dtb` (`417250d9...`) differs from the
  plain station DTB by the I2C6 compatible, the `a72-power` node and its phandles.
- Modules: `mt6797-a72.ko` is added, to be left out of the image; every other module
  is byte-identical.

### Second module-free boot (owner-approved, one boot, not run)

The owner approved one more module-free boot on 2026-11-01, to confirm 0446. The
reads, stop rules and table above apply, with these added:

| Observation | Meaning | Next |
| --- | --- | --- |
| `/init` within about 1 s of the plain image's time, `access_grant=ready`, I2C6 bound | The fix works | Ask the owner to admit the bring-up test |
| `/init` still late | 0446 is incomplete | Read the log, no repeat |
| Fault on a first join again | Stronger reason to suspect these changes | Compare with plain over several joins before the bring-up test |
| First joins clean | Finding 2 stays one unexplained sample | Keep counting in later boots |

Also check GNSS if the image carries it. Candidate: package `db7b42af...` (job
`d20613ad...-mt6797-a53-station-a72-m1`, Buildbox-2), Image.gz `3e637a85...`, DTB
`91ca8aae...`. Against `af871fff...`: the handoff change in the Image, the module, the
`access-controllers` line, and the AUDIO domain clocks from 0445, another session's
station patch. All other modules and the configuration are identical.

### Bring-up test, attempt 1 (owner-approved, run; see Observations)

The owner approved this on 2026-11-01, keeping the proposed 75 C limit, for one module
load on boot `e1706072`.

This writes the DA9214 enable bit, SPM, the PWRAP reset and MCUCFG DCM, and makes the
secure SRAM-LDO call, for the first time beside live PMIC traffic. It changes no voltage
selector or clock. It is one load of `mt6797-a72.ko`, once, with no retry.

No new image is needed: boot `e1706072` runs package `db7b42af...`, whose module has
SHA-256 `1e13d34d...`. Copy that file to RAM on the running station and verify the hash.

Hypothesis: the load brings CPU8 and CPU9 online, and the station keeps working. Unique
observation: the sequence beside Wi-Fi, audio and PMIC users, on this kernel.

Before the load: the owner is present and can force power off; external power is stable;
Wi-Fi is associated and the fuel gauge and thermal zones are running as normal; a `dmesg
-w` from a second USB SSH session is logging to the host, so a hang still leaves a log;
and busybox `taskset` is confirmed present.

```sh
# Baseline, then the load, which blocks until done
for f in online offline; do echo "$f $(cat /sys/devices/system/cpu/$f)"; done
insmod /tmp/mt6797-a72.ko; echo "insmod=$?"
for f in online offline; do echo "$f $(cat /sys/devices/system/cpu/$f)"; done
cat /sys/devices/system/cpu/vulnerabilities/spectre_v2 /proc/sys/kernel/tainted
dmesg | grep -iE 'mt6797-a72|CPU[89]|conflict|SANITY|pwrap|Oops|WARNING'
for f in voltage_now temp status; do echo "$f $(cat /sys/class/power_supply/battery/$f)"; done
grep . /sys/class/thermal/thermal_zone*/temp; grep -E '^cpu[89] ' /proc/stat
# Finite load: 60 rounds per A72, counted rather than timed, in the background
for c in 8 9; do taskset -c $c sh -c 'i=0; while [ $i -lt 60 ]; do
  dd if=/dev/zero bs=1M count=64 2>/dev/null | sha256sum >/dev/null; i=$((i+1)); done' & done
# Every 10 s until both finish: SoC zone temperature. Then confirm no loop is left
```

Then check `/proc/stat` advanced on both A72s, repeat the PMIC reads, run the regression
(keyboard, USB SSH, Wi-Fi ping, audio tone), and leave it idle for 10 minutes with the same
reads at the end. Finish with one clean reboot to show that path, which has never run with
A72s up. `taint` `S` and a `SANITY CHECK` line about CPU feature differences are expected
with mixed cores, and are not by themselves a failure. So is `spectre_v2` turning
`Vulnerable`.

Stop rules: one load only, never retried. Stop the load loop and report at 75 C on the SoC
zone, a limit proposed here that the owner can change. Stop on unexpected heat, charging
anomalies, repeated filesystem errors or watchdog loops. No I2C tools on the new bus.

| Result | Meaning | Next |
| --- | --- | --- |
| `0-9`, PMIC reads fine, regression and reboot pass | Works on the station | Soak, then measure idle cost, then ask about loading at init |
| Load fails on the off-state or firmware check | No hardware changed | Read the logged value, no retry |
| Load fails before the isolation clear | Sequence undone, by source | Keep logs, no retry; a reboot is the clean state |
| Failure after the isolation clear | Rail left on with nothing to undo it | Keep logs, reboot, no retry |
| CPU8 rejected on a capability conflict | 0424 incomplete; the CPU parks | Read the log, fix, new boot |
| `CPU_ON` returns, core never arrives | Sequence differs from the proven runs | Stop, compare, no retry |
| PMIC errors after the window | 0426 insufficient | Stop, keep logs, reboot |
| A72s online, a later fault under load | Stability problem, the real unknown here | Stop, keep logs, no repeat until explained |
| `insmod` never returns, others still running | A CPU may be stuck in secure firmware, as CPU_ON is unbounded there | Save the log, reboot if it still can, else owner forces power off |
| Whole system hangs | Unknown | Watchdog to Gemian; if it does not fire, owner forces power off |

Recovery: the module is not in the image, so any reboot returns a station without it,
once the owner selects boot2. If the force-off path is needed, it is the owner's physical
action.

### Bring-up test, attempt 2 (owner-approved, run; see Observations)

The owner approved this on 2026-11-01. The same writes, steps, stop rules and table as attempt 1, on a new image with 0448,
compared with the module-free results above. One boot and one load, no retry. Changes:

Candidate: package `932520bc...` (job `7fc89f36...-mt6797-a53-station-a72-m1`, Buildbox-2),
Image.gz `0bb6ad36...`. Against `db7b42af...`: 0448 in the Image, and another session's
0447 in `snd-soc-mt6351.ko`. The configuration, the DTB (`91ca8aae...`), `mt6797-a72.ko`
(`1e13d34d...`) and every other module are identical.


- Before the load, `spectre_v2` and `spec_store_bypass` should read `Vulnerable`, and
  everything else as in the module-free boots.
- **Any new `WARNING` is now a failure**, as is an A72 going quiet: `/proc/stat` is read
  every 10 s from the load onward, and a CPU frozen for 15 s stops the test.
- Taint `S` was not seen in attempt 1, so it is reported rather than assumed.
- Workers are started by one shell that records their PIDs and `wait`s, and the temperature
  loop runs until that shell ends, because busybox shows them under other names.
- If an A72 stops again, go to `sync` and `reboot -f`. Plain `reboot` can block on RCU.

### Soak (owner-approved, run; see Observations)

The owner approved this on 2026-11-01 with the limits below, then asked for 30 min rather
than 4 h. It repeats the bring-up writes on a new boot and changes no voltage selector or
clock. One boot, one module load, no retry.

Candidate: the same package `932520bc...`, Image.gz `0bb6ad36...`, DTB `91ca8aae...`,
module `1e13d34d...`, so a result compares directly with attempt 2. No new build. Newer
audio and GNSS patches stay out on purpose. If boot2 no longer holds this image, reinstall
it under the standing boot2 approval.

Hypothesis: both A72s stay online and compute correctly for 30 min, with Wi-Fi, audio and
PMIC traffic running. This does not answer whether they last for hours, which still needs a
longer run before loading at init. Three observations attempt 2 could not give:

- **Duration:** 25 min of load, against 2 min, then 5 min of idle. Most of the time goes to
  load, because attempt 2 already had about 20 min online after its load.
- **Correct results:** attempt 2 discarded its hashes, so a wrong answer would not have
  shown. BUCKB's voltage on the pin has never been measured, so silent errors are the
  failure to look for. Each round now compares against one reference hash.
- **Concurrency:** load, Wi-Fi and audio at the same time, which has not run.

[`soak.sh`](soak.sh) runs from RAM on the device and stops itself, so it does not depend on
the host link. It hashes a 64 MiB random file in a loop on CPU8 and CPU9, and on CPU7 as an
A53 control, so a mismatch can be placed. Every 15 min it runs a ping, a finite download
and a tone. Logic checked in the dev VM with substituted CPU and sysfs paths: normal end,
temperature stop and hash mismatch all behaved. Not run on the device's busybox, and the
fault-line stop was not exercised, because the VM denies `dmesg`.

Before the load: the owner is present throughout and can force power off; USB power is stable; Wi-Fi is associated; a
`dmesg -w` from a second USB SSH session logs to the host; `tail -f /tmp/soak-load.log`
logs to the host; the module hash is verified on the device.

```sh
insmod /tmp/mt6797-a72.ko; echo "insmod=$?"; cat /sys/devices/system/cpu/online
export PING_TARGET=<gateway> WGET_URL=<finite file on a LAN host> TONE_CMD=<usual tone command>
/tmp/soak.sh load 1500; echo "load=$?"
# Only if load=0
/tmp/soak.sh idle 300; echo "idle=$?"
```

Run `load` and `idle` so that they outlive the SSH session. Afterwards: repeat the
registers and PMIC reads, read the Wi-Fi restart count, and have the owner confirm the
keyboard, display and one tone by ear. Finish with one clean reboot.

Stop rules, enforced by the script: SoC zone at 75 C, the owner's limit from the earlier
attempts; battery at 45 C, proposed here; capacity under 30%; a hash mismatch; an A72 quiet
for 10 s; `online` other than `0-9`; a taint change; any new `WARNING`, Oops, stall or
wrapper error line. No `end` line within 5 min of the deadline also counts as a stop. Then
keep the logs and go to `sync` and `reboot`, or `reboot -f` if an A72 stopped. No I2C tools
on the new bus.

| Result | Meaning | Next |
| --- | --- | --- |
| Both phases finish, regression and reboot pass | Stable for 30 min on one boot | Measure idle cost; a longer run comes before loading at init |
| Mismatch on an A72, none on CPU7 | Silent errors on the A72s at firmware's voltage and clock | Stop. Do not load at init. Explain before any repeat |
| Mismatch on CPU7 too | Memory or the file, not specific to the A72s | Keep logs, look at memory first, no repeat until explained |
| 75 C reached | Load needs cooling the station does not have for these CPUs | Record the curve. Cooling comes before loading at init |
| A72 frozen, or stall lines | The stability problem | Keep logs, no repeat until explained |
| New wrapper or PMIC errors | 0426 insufficient under long traffic | Stop, keep logs, reboot |
| New `WARNING` or Oops, taint change | Depends on the trace | Keep logs, read it, no repeat until explained |
| Wi-Fi restart or tone failure, A72s fine | Not attributed from one sample | Compare with the plain station before blaming the A72s |
| Capacity under 30% | Power budget, not a fault | Record the rate, recharge, then decide |
| Whole system hangs | Unknown | Watchdog to Gemian; if it does not fire, owner forces power off |

Recovery: as for the bring-up attempts. The module is not in the image, so any reboot
returns a station without it, once the owner selects boot2.

### Cluster map (owner-approved, run; see Observations)

The owner approved this on 2026-11-01.

The [topology run](../2026-09-02-mainline-mt6797-cpu-map/README.md) showed the kernel publishing
4+4+2 from this map on an isolated candidate. 0455 adds the same map to the A72 tree. It writes
no register and changes no clock. Compiled in the dev VM: the A72 DTB has 3 clusters and 10
cores with the right CPU nodes, and the plain station DTB has no map.

Candidate: package `976f9716...` (job `34c0e48d...-mt6797-a53-station-a72-m1`, Buildbox-2),
Image.gz `ac6be841...`, DTB `65fa07ba...`, module `1e13d34d...`, the same module as the soak.
The configuration is unchanged from `932520bc...`; the image also carries the audio and GNSS
patches 0449 to 0454. Its A72 DTB has the 3 clusters and 10 cores. A build authorizes no boot.

What it gives: with `CONFIG_SCHED_CLUSTER=y`, the scheduler should balance within a cluster
first, read from source and not yet seen on this profile. What it does not give: all CPUs
still have the same capacity, so Linux does not know that one cluster is slower than another.
Declaring capacity needs a measured basis, because the
[Gemian values](../../docs/hardware/gemini-gemian-baseline.md) are not to be used.

Hypothesis: on the A72 profile, `cluster_cpus_list` reads `0-3`, `4-7`, `8-9`, with the A72s
joining their cluster at load, and the station keeps working. Unique observations: the
domains on this profile with late A72s, and each cluster's single-CPU hash rate, the first
measured input for capacity. One boot and one module load, no retry.

```sh
grep . /sys/devices/system/cpu/cpu[0-7]/topology/cluster_cpus_list   # before the load
insmod /tmp/mt6797-a72.ko; echo "insmod=$?"
grep . /sys/devices/system/cpu/cpu*/topology/cluster_cpus_list
grep . /sys/devices/system/cpu/cpu*/topology/package_cpus_list
mount -t debugfs none /sys/kernel/debug
grep . /sys/kernel/debug/sched/domains/cpu[048]/domain*/name
# One CPU at a time, nothing else loaded: seconds for one 64 MiB hash, three each
dd if=/dev/urandom of=/tmp/rate.dat bs=1M count=64 2>/dev/null
for c in 0 4 8; do for i in 1 2 3; do
  s=$(cut -d' ' -f1 /proc/uptime); taskset -c $c sha256sum </tmp/rate.dat >/dev/null
  echo "cpu$c $s $(cut -d' ' -f1 /proc/uptime)"
done; done; rm /tmp/rate.dat
/tmp/soak.sh load 300; echo "load=$?"
```

Then the regression (keyboard, Wi-Fi, one tone) and one clean reboot. The soak's stop rules
apply.

| Result | Meaning | Next |
| --- | --- | --- |
| Cluster lists as above, load and regression pass | Map works with late A72s | Use the rates to decide on capacity |
| Lists flat, or only the A53 clusters are right | Parser or late-CPU path | Read the source, no repeat until explained |
| A fault after the load | New with the map, or the newer patches in this image | Compare with the soak, no repeat until explained |

### Step 1: ten cores beside A53 cpufreq (owner-approved, run; see Observations)

The owner approved this on 2026-11-07. One boot, one A72 module load, no retry.

Agreed with the cpufreq session on 2026-11-07: the A72 module loads first, then
`clk-mt6797-mcusys`, then `cpufreq-dt`; the clock-first order is forbidden. The clock
driver keeps the whole `0x10220744` word from its probe and faults if it changes, so it
must probe after CPU_ON. It reads no B-cluster field. Whether the firmware's CPU_ON path
takes DVFSP semaphore 3 is unverified, so no A53 rate change may overlap a B CPU_ON;
here CPU_ON happens before cpufreq-dt loads.

Candidate: the A53 cpufreq A3 package `395047bd...` (job `8996f539...-m1`), Image.gz
`b025af20...`, `mt6797-gemini-pda-station-a72.dtb` `30bdeff8...` (cluster map, `a72-power`
node, both A53 OPP tables), through `station-dt.sh` at `ba2c097a` or later;
`mt6797-a72.ko` `bf228fbc...` (same source as `1e13d34d...`, rebuilt in the newer tree),
`clk-mt6797-mcusys.ko` `8163e541...`, `cpufreq-dt.ko` `2c451b82...`, the cpufreq stage
script at `429a80d5` (`2df2cc04...`, which accepts CPU8-9 online), `cpu-mhz`, and
`soak.sh` `f3697965...`. No build.

Writes: the A72 module's, as admitted for the bring-up attempts, then the A53 cpufreq
record's A3 items 1-5, at stages t2, t3 and t6 only. Nothing new.

Hypothesis: all ten CPUs stay online while schedutil scales CPU0-7, the clock driver
never faults, and the A72 clock measures about 750 MHz. Unique observations: the A72
clock measured, and A53 scaling with the A72s online.

Stages, stopping at the first fault. Console blanking off first.

| Stage | What | Expected |
| --- | --- | --- |
| s0 | cpufreq script `t0`; `devmem 0x10220744 32` | online `0-7`; as A3 t0 |
| s1 | `insmod mt6797-a72.ko`; `devmem 0x10220744 32`; `cpu-mhz 8 5`, `cpu-mhz 9 5`; `cpu-mhz 8 hash` against t0's reference | online `0-9`, taint 0; both A72s near 750 MHz; hash equal. `0x10220744` before and after is recorded either way |
| s2 | script `t2`, then `t3` | as A3: two policies, CPU0-3 and CPU4-7; `cpu8 has no OPPs` and `cpu9`; online `0-9` |
| s3 | script `t6`, then `soak.sh load 600` under schedutil, then `cpu-mhz 8 5` | `t6` as A3; soak result 0; A72 clock unchanged; `faulted=0` |
| s4 | registers, PMIC read, keyboard and one tone, one clean reboot | as the soak |

Stop rules: both records' together. Any STOP from the cpufreq script, `faulted=1`, a
hash mismatch, CPU8 or CPU9 leaving `online`, a soak.sh stop, a new `WARNING`, Oops or
stall, or the SoC at 75 C. The A72s have no cooling; the 58 C passive trip cools the
A53s only.

| Result | Meaning | Next |
| --- | --- | --- |
| All stages pass | Ten cores work beside A53 cpufreq in this order | Step 2, down and up |
| `t2` or `t3` refuses, or the driver faults after `s1` | CPU_ON changed a word the clock driver keeps | Read `0x10220744`; the cpufreq session narrows the check; no repeat until fixed |
| A72 clock far from 750 MHz | Firmware state differs from the earlier reads | Record it; it changes step 4's table, not this result |
| A72 stops, or a hash mismatch | A72 or coherency fault beside scaling | Keep logs, `reboot -f` if needed, no repeat until explained |
| Bring-up failure in `s1` | As attempt 1's table | As attempt 1's table |

### Step 2: down and up (owner-approved, run; stopped in s2, see Observations)

The A72 CPU operations report that CPU8 and CPU9 cannot be disabled, so the kernel gives
them no `online` control. That was deliberate: the board sequence has no proven inverse.
Going down and back through PSCI alone needs none, because nothing in the board sequence
is undone: BUCKB stays on, its isolation stays cleared and the SRAM LDO stays set.
[0644](../../patches/proposals/0644-arm64-mediatek-let-the-MT6797-A72s-go-down-and-come-.patch)
lets them go down and come back when the A72 module is configured, by handing
`cpu_disable`, `cpu_die` and `cpu_kill` to the standard PSCI operations. The plain station
keeps its behaviour. Compiled in the dev VM with `W=1`, no warning.

What goes down: on `CPU_OFF` the A72 enters WFI, and CPU0's `AFFINITY_INFO` query makes
the firmware do the core teardown, and the cluster's when it is the last A72. On the way
back, `CPU_ON` makes the firmware power the cluster and program the B PLL, as at first
bring-up. Unknown: whether the MP2 sync DCM word `0x10222274`, which the module writes
between CPU8 and CPU9, survives a cluster power-down. The firmware's `AFFINITY_INFO` is
unbounded inside EL3, so a hang there is possible.

cpufreq stays unloaded for the whole run, so no A53 rate change can overlap a `CPU_ON`, as
agreed with the cpufreq session.

Writes beyond step 1: Linux writes no register. It makes three secure calls the first
bring-up did not repeat: PSCI `CPU_OFF` (`0x84000002`) on the A72 going down,
`AFFINITY_INFO` (`0xc4000004`) from another CPU, and `CPU_ON` (`0xc4000003`) again. The
firmware's own writes in those calls are its core and cluster power control.

Hypothesis: CPU9 goes down and comes back with CPU8 online; then both go down and come
back; the station keeps working and every hash is correct. Unique observations: A72
hotplug on the station kernel, the last-A72 teardown on mainline, and the cluster
registers after it.

Candidate: package `e006f1e2...` (job `4331d16b...-mt6797-a53-station-a72-m1`, Buildbox-2),
Image.gz `3400bd7f...`. Against step 1's `395047bd...`: 0644 in the Image, and the default
governor changed to schedutil by the cpufreq session, which does not apply here because
cpufreq stays unloaded. The A72 DTB (`30bdeff8...`) and every module, including
`mt6797-a72.ko` `bf228fbc...`, are identical.

| Stage | What | Expected |
| --- | --- | --- |
| s0 | `insmod mt6797-a72.ko`; registers | `online 0-9`, taint 0, as step 1 |
| s1 | Three times: `echo 0 > cpu9/online`, registers, hash on CPU8, `echo 1 > cpu9/online`, hash and clock on CPU9 | `0-8` then `0-9` each time; no `may not have shut down cleanly` |
| s2 | `echo 0` to cpu9 then cpu8; registers; 10 s; `echo 1 > cpu8/online`; registers; then cpu9 only if `0x10222274` bits 6:0 still read `0x0d` | `0-7`, then `0-8`, then `0-9`; hashes and 750 MHz on both |
| s3 | `soak.sh load 300` | result 0, `online 0-9` |
| s4 | PMIC read, keyboard, one tone with the speaker route on, clean poweroff | as step 1 |

The registers: SPM `0x10006188`, `0x1000618c`, `0x10006218`, `0x10006240`, `0x10006244`,
`0x10006290`, and MCUCFG `0x10222274`, by `devmem` reads.

Stop rules: any `echo` not returning within 30 s (a CPU or the firmware is stuck; keep the
log, `poweroff -f`, and if that fails the owner forces power off); `may not have shut down
cleanly` or a `CPU_ON` failure; `online` other than expected; a hash mismatch; any new
`WARNING`, Oops or stall; the SoC at 75 C. On a stop with an A72 offline, leave it offline.

| Result | Meaning | Next |
| --- | --- | --- |
| All stages pass | A72 hotplug works with the rail left on | Step 3, idle cost, uses it |
| s1 fails | Core-level down or up fails on the station kernel | Keep logs, compare with the isolated run, no repeat |
| s2 down fails | Last-A72 teardown fails | Keep logs, no repeat; hotplug stays limited to CPU9 |
| `0x10222274` lost after s2 | Cluster power-down resets the DCM word | CPU9 stays down; the module or a hotplug callback must restore it, a new patch |
| CPU8 does not return in s2 | Cluster power-up needs something the module did once | Keep logs, no repeat until the firmware path is read |

### Step 2, attempt 2: the cluster prepared again (owner-approved, run; see Observations)

[0645](../../patches/proposals/0645-soc-mediatek-prepare-the-MT6797-A72-cluster-again-af.patch) answers the attempt 1 hang. The module keeps its
references after load and registers two CPU hotplug callbacks:

- **Before CPU8 comes back to a cluster that is down** (neither A72 online), it runs the
  load-time sequence again: the off check, the rail sequence and the SRAM LDO. The off
  check now also accepts BUCKB already on, since the module leaves it on. The writes are
  the same as at load: SPM `0x10006218` bit 0, the PWRAP reset, DA9214 `0x5e` written
  `0x01` (already `0x01`), SPM `0x10006290` bits 1:0 cleared, and the SRAM LDO call. A
  failure refuses the bring-up before `CPU_ON`, so the CPU stays down.
- **Once CPU8 is up with CPU9 down**, it writes the MP2 DCM word as at load.
- CPU9 cannot come back first to a cluster that is down (`-EBUSY`), because only CPU8
  first has been proven.
- If the callbacks cannot be registered, CPU8 and CPU9 are marked permanently online.

BUCKB stays on while the cluster is down, which costs power; turning it off is the vendor's
off path and a separate write for later. Compiled in the dev VM with `W=1`, no warning;
checkpatch quiet.

Candidate: package `e03bc788...` (job `cb9fff8a...-mt6797-a53-station-a72-m1`, Buildbox-2).
Only `mt6797-a72.ko` differs from attempt 1's `e006f1e2...`, now `58a0a98f...`; the Image
(`3400bd7f...`), configuration, DTB and every other module are identical. So boot2's
station-work-87 image (`be1dbf5a...`) stays, and only the module file changes.

Hypothesis: with the board side redone, CPU8 comes back to a cluster that went down, then
CPU9. Unique observation: the cluster's second power-up from the down state.

Stages as attempt 1 with these changes. s1 is unchanged. In s2, after both go down and the
registers are read: first `echo 1 > cpu9/online`, which must fail with `EBUSY` and leave
`online 0-7`; then `echo 1 > cpu8/online`, which must log `cluster prepared again for
CPU8` and give `online 0-8`, with the registers back to the post-load values and
`0x10222274` at `0x0D`; then `echo 1 > cpu9/online`, giving `online 0-9`, with hashes and
clocks on both. Then s2 repeats once more, to show a second cycle. s3 and s4 as before.

Stop rules as attempt 1. The 30 s rule matters most here: a hang would again leave one CPU
stuck in the firmware, with only the owner's force-off to recover.

| Result | Meaning | Next |
| --- | --- | --- |
| Both s2 cycles pass | A72 hotplug works from the cluster's down state | Step 3, idle cost |
| `CPU8 not prepared` | The off check found a state the record doesn't know | Read the logged value, no retry |
| CPU8 hangs again with `cluster prepared again` logged | The board sequence is not what the firmware waits for | Keep logs, no repeat; read the firmware's `CPU_ON` path |
| The second cycle fails where the first passed | State left by the first cycle | Keep logs, no repeat |

### Step 3: idle cost (owner-approved, run; see Observations)

The owner approved this on 2026-11-07.

How much battery do two idle A72s cost, against the cluster down? The MT6351 gauge reports
battery current (`current_now`, µA) and a coulomb count (`charge_counter`, µAh), but only
the battery's side: on USB the charger carries the load and the system current is not
seen. So the measurement runs unplugged, and [`idle-cost.sh`](idle-cost.sh) runs on the
device by itself while USB SSH is gone.

It waits up to 5 min for USB power to go, then measures three idle phases: A72s online,
both down (through step 2's path), online again. Each phase lasts 8 min, skips its first
60 s, and samples `current_now` every 10 s, with the coulomb count at both ends. The
repeat of the online phase shows drift, so a difference smaller than the drift between
the two online phases is no result. Logic checked in the dev VM with fake sysfs: the full
run, and the stop when external power returns. Not run on the device.

What this measures: the cost of two A72s idling in WFI with the cluster powered, against
the cluster down **with BUCKB still on**. So it understates what the vendor off path saves,
because that also turns BUCKB off. That is a separate write for later. With no cpuidle,
WFI is the A72s' only idle state.

Candidate, no flash: boot2's station-work-87 image (`be1dbf5a...`) and `mt6797-a72.ko`
`58a0a98f...`, as step 2 attempt 2, on a fresh boot. cpufreq stays unloaded and console
blanking off, so the A53s stay where firmware put them and stay online. Wi-Fi, the display
and everything else stay as they are in all three phases.

Writes: as step 2 attempt 2, for one cluster cycle. Nothing new.

Procedure: insmod, `online 0-9`, start `nohup ./idle-cost.sh 480 &`, then the owner
unplugs USB and leaves the device untouched for about 30 min. When the log says `end`, or
after 35 min, the owner plugs USB back in and the log is read.

Stop rules, in the script: external power returning, `online` not as expected after a
switch, an `echo` failing, the SoC at 75 C. A switch that hangs cannot be caught by the
script; the owner stays within reach, and with no SSH after 35 min plugged back in, the
owner forces power off.

| Result | Meaning | Next |
| --- | --- | --- |
| online and online2 agree, down differs by more than their gap | The idle cost of the A72s with the rail on | Decide whether the BUCKB-off path is worth a write list |
| No clear difference | Below what the gauge resolves here | Longer phases, or accept it as small |
| A stop | As the reason says | Read the log, no retry |

### Step 4: A72 frequency, design

Within today's 1.00 V (BUCKB selector `0x46`), the vendor's B points with a base voltage
of 1.00 V or less are 338, 676, 845, 1001, 1131, 1378 and 1495 MHz
([base table](../../docs/hardware/mt6797-cpu-clusters.md#43-vendor-base-table-for-the-selected-speed-bin)).
The A72s run at the firmware's 750 MHz, so 1495 MHz would double them with no voltage
change.

**The firmware's B-PLL service is not safe on a running cluster (observed in the
disassembly, meaning inferred).** The retained TEE (`2cd154f3...`) handles SMC
`0xc20003b8` (`x1` = MHz) at `0x106450`. On every call, even within one post-divider band,
it:

1. clears bit 0 of `0x102224a0` on the live PLL;
2. waits 1 us, then writes the post-divider (bits 14:12: 2 up to 500 MHz, 1 up to
   1000 MHz, 0 above) and sets bit 0 again;
3. waits 1 us, writes the PCW `(VCO << 24) / 26` to `0x102224a4` and pulses its bit 31
   as the latch;
4. waits about 22 us, and returns 0.

It does no range check and has no guard on cluster power. It touches neither the B mux nor
a semaphore. Bit 0 matches the PLL enable: the firmware's cluster-on path sets it before
moving the mux onto the PLL, and its off path clears it only after moving the mux away.
Those paths do the mux work under semaphore 3, through its master port 2 at `0x11015448`, with the CSPM unlock
`0x11015000` <- `0x0b160001`:
- off: `0x1001a270` bit 0 cleared, B mux to 0;
- on: bit 0 set, and `0x1001a274[4:0]` = 8.

The A53 clock driver takes the same semaphore 3 through master port 0 at `0x11015440`;
port 1 at `0x11015444` is the CPU SPM's. So the firmware's B path and the A53 driver already
exclude each other. (This design first read `0x448` as a second semaphore, and `0700` took
it as well; see "0700 regression" below.)

So a B rate change from Linux has to:
1. take semaphore 3;
2. move B to mux 0 (`0x1001a270[1:0]`);
3. call `0xc20003b8`;
4. wait at least 20 us more;
5. move the mux back to 1, and release.

That is a read-modify-write of the word the A53 clock driver owns. So the plan is a B clock
in `clk-mt6797-mcusys` rather than a second MCUMIXED writer. This is being agreed with the
cpufreq session. Not yet known: what mux 0 selects. The firmware itself uses it, so it is
presumably a safe slow source.

Voltage above 1.00 V needs a writable BUCKB from the cpufreq session's DA921x provider and
VSRAM_B through SMC `0xc20003bf`, raised before VPROC2 and lowered after it. Neither exists
yet.

**Spectre-v2 `Vulnerable` (answered).** The firmware is PSCI 0.2 and offers no SMCCC 1.1,
so it has no `ARCH_WORKAROUND_1` to call, and the A72 has no other v2 mitigation. The
speculative store bypass is the same: `ARCH_WORKAROUND_2` is absent, and the A72 lacks
SSBS. The BHB loop is skipped once v2 reads vulnerable. So it is a firmware gap, not a
configuration one, and there is no cheap fix. The A53s are unaffected, but the kernel
reports per system.

### Steps 4 to 9: what is built, and the test plan (proposed, not admitted, not run)

The owner asked on 2026-11-08, and again on 2026-11-11 for the A72s in the release, for the rest of full support: A72 frequency and
voltage, cooling, capacity, an energy-model scaffold and loading at init. This
section lists what exists and the ordered device tests. Every test needs the
owner's approval of its write list; none has run.

**What is built.** Patches 0701 to 0706, on the series through 0699, were
compile-checked in the dev VM: the three changed drivers with `W=1` and no
warning, the A72, DVFS and plain station trees, and strict checkpatch, which
reports only the missing `Signed-off-by`:

- `0700`, which also took `0x11015448`, is withdrawn: see "0700 regression"
  below.
- [0701](../../patches/proposals/0701-dt-bindings-clock-mediatek-add-the-MT6797-A72-cluste.patch)
  and [0702](../../patches/proposals/0702-clk-mediatek-mt6797-mcusys-add-the-A72-cluster-PLL.patch):
  the A72 PLL as clock 3 of `clk-mt6797-mcusys`. A change holds
  semaphore 3, moves the A72 mux to 0, calls the firmware's PLL service, waits
  20 us, reads the post-divider and PCW back through the secure read, and moves
  the mux back. Other behaviour:
  - A mismatch leaves the mux at 0 and faults the driver.
  - The rate is read back through the secure read, uncached.
  - A change is refused while both A72s are down.
  - The range is 338 to 2522 MHz.
  - Mux 0 is presumed to be the 26 MHz crystal, as in the vendor's naming. The
    firmware uses it for the same purpose.
- [0703](../../patches/proposals/0703-soc-mediatek-mt6797-a72-provide-the-cluster-SRAM-LDO.patch):
  the A72 module provides VSRAM_B as a regulator, `vsram_b`, through the
  firmware's SRAM LDO service: 900 mV + 25 mV a step from selector 3, read back
  after each set. With both A72s down it only stores the voltage, and the next
  bring-up applies it instead of a fixed 1.1 V.
- [0704](../../patches/proposals/0704-soc-mediatek-mt6797-coupler-keep-VSRAM-B-above-the-A.patch):
  the cpufreq session's coupler holds two pairs, adding `vproc-big` with
  `vsram_b`.
- [0705](../../patches/proposals/0705-arm64-dts-mediatek-gemini-station-A72-scale-the-A72.patch),
  the A72 station tree:
  - CPU8-9 get the A72 clock, a table of the ≤1.00 V points (338, 676, 845,
    1001, 1131, 1378 and 1495 MHz) and `#cooling-cells`, with a map on the
    58 C passive trip.
  - The `vsram_b` node, at 1.0-1.2 V.
  - `capacity-dmips-mhz` 645 for the A53s and 1024 for the A72s, from step 1's
    hash rates per MHz.
- [0706](../../patches/proposals/0706-arm64-dts-mediatek-gemini-station-DVFS-scale-the-A72.patch),
  the DVFS station tree:
  - CPU8-9 get `cpu-supply = <&vproc2>`.
  - The whole base B table from 338 to 2522 MHz, at 870-1200 mV by the A53
    tables' rule: the higher of the base voltage and EEM + 62.5 mV, rounded up
    to 10 mV. The TT-segment points are left out.
  - `vproc-big` and `vsram_b` are coupled.
  - The pair is a power actor on the 75 C control trip of the cpufreq
    session's power-allocator zone, at the neutral weight 1024. The allocator
    refuses to bind unless every device on that trip has an energy model, and a
    CPU left off the trip is not held to the budget, so the A72s need both.
- **Energy model:** `dynamic-power-coefficient` 396 for CPU8-9 in the DVFS tree,
  fitted as `0680` fitted the A53s' 78 and 129: to the vendor's per-core dynamic
  power at each point's base voltage (mW = C × MHz × mV² / 10⁹). The same fit
  gives 78 for the LL cluster. Every A72 point from 676 MHz up is within 8 % of
  the fit; 338 MHz is 34 % below it. This is the vendor's table, not this unit:
  a measurement by step 3's method can replace it. The A72 tree, which keeps
  step-wise cooling, has none.
- **Loading at init:** `764471d3` loads the A72 module before the cpufreq
  modules, gated on `/mnt/data/a72-at-boot`, which stays absent until the soak
  passes.

Not built: a Buildbox package. Each test below names its profile, and the
request carries the package hashes.

**Expected capacities, as a read-only check.** Once all three policies exist,
`arch_topology` scales capacity by each policy's top frequency, so
`cpu_capacity` should read:
- A72 tree: about 387, 521 and 1024 for the LL, L and A72 clusters;
- DVFS tree: 395, 512 and 1024.

**Ordered device tests.**

Each test runs after the one before it passes. The stop rules of the earlier
steps apply throughout:
- a hash mismatch;
- an A72 going quiet;
- `online` other than expected;
- a new `WARNING`, Oops or stall;
- `faulted=1`;
- a measured clock more than 5 % from the request;
- the SoC at 75 C.

**0700 regression (station-work-101, observed).** On boot `0bad0df9` (boot2
`c676e880`, main `ac39772d`, DVFS profile, 0700-0702 applied, A72 module not
loaded), `clk-mt6797-mcusys` failed its probe: "firmware A72 semaphore not
granted", then `-ETIMEDOUT` from the MCUMIXED init. cpufreq-dt deferred and no
policy existed; CPU0-7 stayed online at their boot rates. The vendor's own
names give the cause: `0x440`, `0x444` and `0x448` are master ports 0 (the
kernel's frequency hopping), 1 (CPU SPM) and 2 (the firmware) of one
semaphore 3. With port 0 held, port 2 cannot be granted, so every transaction
failed. It also means the overlap 0700 was meant to close does not exist.
0700 is withdrawn from both series; 0702 applies and compiles without it.

**Boot hang on station-work-102 (observed; cause inferred).** station-work-102
(boot2 `5a7e9b2d`, main `4e52b4f4`, 0700 withdrawn, DVFS profile) hung twice in
the init's cpufreq block with the A72 module off, until the hardware watchdog reset
it. The next boots reported `cpufreq=skipped-last-load-unfinished`; nothing
survived in pstore. station-work-100 loaded the same block.

First inference, refuted: 0702's rate read reaching the A72 cluster's PLL
registers while the cluster is in reset. On boot `a71d4762` of the same image, the
B mux (`0x1001a270` bits 1:0) read 0 with the cluster top in reset (`0x10006218`
bit 0 = 0), so that read was never reached. 0702 keeps the guard: it reads the PLL
only with an A72 online and under semaphore 3.

Second inference: 0705 and 0706 give CPU8-9 OPP tables. The devfreq passive
governor requires a cpufreq policy for every possible CPU with OPPs. With the A72s
offline, CPU8-9 have none, so `mtk-cci-devfreq` deferred on every retry. Each retry
raised VPROC1 to the CCI's top voltage and then dropped the request. The CCI was
left at its boot rate with VPROC1 at the A53 policies' request, which the init's own
comment names as the unsafe state ("nothing keeps VPROC1 up for the CCI's boot
rate"). Unloading the modules afterwards does not raise the rail again.
station-work-101 did not hang because cpufreq-dt never got its clocks and set no
voltage.

[0715](../../patches/proposals/0715-PM-devfreq-passive-do-not-wait-for-the-policies-of-o.patch)
leaves offline CPUs without a policy out of the passive registration. A policy
that appears later is skipped as an unknown parent, so the CCI follows the A53
clusters only. **station-work-103 (observed).** With 0715 and the 0702 guard (boot2
`14c0112b`, main `4aef2e99`), a hand load on boot `b8fb3cbf` with the A72s off
went as follows:
- the rail providers loaded;
- `clk-mt6797-mcusys` bound;
- cpufreq-dt loaded but its probe deferred (517);
- the station hung during the `mtk-cci-devfreq` insmod, and the watchdog reset it.

So 0715 alone was not enough. cpufreq-dt's probe gets every present CPU's resources
first and defers as a whole if any is not ready. 0706 couples CPU8-9's supply
VPROC2 with VSRAM_B, which only the A72 module provides, and `regulator_get()`
defers a consumer of a coupled regulator until all its couples are registered. So
with the A72s off no A53 policy existed when the CCI loaded.
[0725](../../patches/proposals/0725-cpufreq-dt-leave-out-offline-CPUs-whose-resources-ar.patch)
leaves such an offline CPU out instead. That restores station-work-100's state, with
the A53 policies in place before the CCI. With the A72 module loaded first, VSRAM_B
is registered and CPU8-9 are online, so nothing is left out.

The CCI hang itself (found by the cpufreq session): on a failed probe, 0682 gave
up its request with `regulator_set_voltage(proc, 0, INT_MAX)`. The core clamps that
to the constraints, so it stays a live request for VPROC1's 770 mV floor. With no
CPU policy holding its own vote, VPROC1 dropped to 770 mV under boot rates of about
1.0 V. The cpufreq session's
[0726](../../patches/proposals/0726-PM-devfreq-mtk-cci-restore-the-boot-voltage-instead-.patch)
restores the voltage read before the probe raised it, and the station init now loads
`mtk-cci-devfreq` only once `policy0` exists (`failed-no-policy` otherwise).

**station-work-104 (observed, one boot).** On boot2 `8b4064cb` (main `9f096f4d`,
with 0715, 0725 and 0726), a hand load on boot `db80c436` with the A72s off and
`cpufreq-at-boot` off loaded all five modules with no hang:
- cpufreq-dt logged "cpu8 is offline and not ready, leaving it out", and the same
  for cpu9;
- it created policy0 (CPU0-3, 897 MHz) and policy4 (CPU4-7, moved from the
  unlisted 1274 MHz to 1352 MHz), with energy-model domains for both;
- `mtk-cci-devfreq` bound under the passive governor at 754 MHz;
- the SoC went from 33.8 C to 36.0 C.

This confirms 0725 with the A72s off, on one boot. Loading at boot on the next image
is the custodian's V11 repeat. The A72-on path (T4a) has not run.

**T4a: A72 frequency, no voltage change.** Profile `mt6797-a53-station-a72`, A72
tree. Load the A72 module, then `clk-mt6797-mcusys`, then `cpufreq-dt`.

Writes beyond the earlier admitted lists:
- MCUMIXED `0x1001a270` bits 1:0 <- 0, then <- 1, around each A72 change.
- SMC `0xc20003b8`, `x1` in {338, 676, 845, 1001, 1131, 1378, 1495}.
- Inside that SMC, the firmware's own writes: `0x102224a0` bit 0 off and on, its
  bits 14:12, and `0x102224a4` PCW with its bit 31 pulsed.
- SMC `0xc200035f` reads of `0x102224a0` and `0x102224a4`.

Stages:
1. Check `policy8` covers 8-9 and that the A72 module registered `vsram_b` at
   1.1 V.
2. Under userspace, each A72 point in turn, upward then back down. Measure CPU8
   with `cpu-mhz` and hash on CPU8 and CPU9 at each.
3. The A53 stages t3-t6 again, with the A72 clock registered.
4. Schedutil on all three policies, then a 10 min `soak.sh` load.
5. Emulate 62 C on the SoC zone: `policy8`'s ceiling must drop, then recover on
   release.
6. Both A72s down and up with the policies loaded. Expect `-EBUSY` in between,
   and a resync from the firmware's 750 MHz after `CPU_ON`.
7. Read `cpu_capacity`.

| Result | Meaning | Next |
| --- | --- | --- |
| All pass | The A72s scale to 1495 MHz at 1.0 V | T4b |
| `B PLL reads ...` | The firmware wrote something else | Stop; the A72s stay off the PLL; read it |
| A72s hang on the first change | Mux 0 is not a running clock, or the bridge is wrong | Force-off; back to the firmware |
| A53 stages fail now | The A72 clock's registration | Bisect with 0702 alone |

**T4a result (observed, one boot; stopped at stage 6).** Boot `c75ab45e`, boot2
`29ed9001`, the `mt6797-a53-station-a72` package from `8d63c36e` (inventory
`f431e8bf...`). The custodian loaded the A72 module, then `clk-mt6797-mcusys`, then
cpufreq-dt.
1. Pass. CPU0-9 online; policy8 covered CPU8-9 over 338-1495 MHz; `vsram_b` read
   1.10 V. cpufreq moved CPU8 from the firmware's unlisted 750 MHz to 845 MHz.
   The profile's default schedutil had already made 25 A72 changes before
   userspace was set.
2. Pass. Every point, up and down. CPU8 measured within 0.3 % of each request; the
   driver's read-back rate equalled the request; the hashes on CPU8 and CPU9 were
   correct; SoC at most 37.9 C.
3. Pass. The A53 stages t4-t6 with ten CPUs online.
4. Pass. A 10 min schedutil soak: 4195 A72 changes, no hash mismatch, no fault, SoC
   about 67 C at most. During the soak the GPU reported 77 scheduler timeouts and
   the display showed transient corruption. That is passed to the GPU work; this
   tree has no CCI scaling.
5. Pass. With 62 C emulated, policy8's ceiling fell to 1378 MHz, and it came back
   to 1495 MHz when the emulation was released.
6. Fail. With both A72s down, a change returned `-EBUSY` as intended. After both
   came back, cpufreq reported 845 MHz, but the driver read 750 MHz and CPU8
   measured 750 MHz. The hashes stayed correct.
7. `cpu_capacity` read 387, 521 and 1024, as expected.

Cause of stage 6 (inferred from the code): the firmware's `CPU_ON` for the first
A72 sets the PLL to 750 MHz. cpufreq then saw the unlisted rate and asked for
845 MHz, but the OPP layer still held 845 MHz as current and skipped the change.
0702 now remembers the last rate it set and adds a CPU hotplug callback, registered
before cpufreq-dt's, which puts that rate back when the first A72 of the cluster
comes up. Repeating stage 6 on an image with it is the next A72 boot; stages 1-5
and 7 need not repeat.

**Found for T4b (code reading, not run).** When the cluster comes back, the A72
module's re-preparation requires BUCKB to read 1.0 V (selector `0x46`). On the DVFS
tree the rail can be anywhere from 870 to 1200 mV when the last A72 goes down, so
the re-preparation would refuse and both A72s would stay down. The firmware's
`CPU_ON` also starts the cluster at 750 MHz on whatever rail it finds, and 870 mV is
below the 880 mV of the 845 MHz point. T4b's down-and-up stage needs a design for
this first: for example, raise the rail to at least 1.0 V through the regulator
before `CPU_ON`, and restore the clock before releasing that request.

**A72 retest on the station-dvfs image (R1, owner-approved, run; results below).** The
owner asked to retest the A72s on a current image. On the DVFS tree a CPU8 policy
means A72 voltage writes (T4b, not admitted), and the re-up design above is open. So
this retest loads the A72 module by hand after the init's cpufreq block. 0725 then
leaves CPU8-9 out, and they run unmanaged at the firmware's 750 MHz and 1.0 V. The
retest covers bring-up on the release base, stability under load beside A53
scaling and the CCI, hotplug, and idle cost on battery. A72 scaling and stage 6
need a CPU8 policy, so they stay with the A72 profile or T4b. 0715 now also skips an
online CPU that has no policy. Before, the CCI's passive governor failed every
update with `-EINVAL` while an A72 ran without one, and held the CCI at its last
rate.

**R1 result (observed, one boot, all four stages passed).** station-work-116, boot
`e7e3b009`, boot2 `0dcebdab...`, from `850e177e`:
- the `mt6797-a53-station-dvfs` package `6c4680ea...` (Image.gz `0c5ad777...`, DTB
  `a12fe05f...`);
- `mt6797-a72.ko` `0bf24e34...`;
- `idle-cost.sh` `0938cbda...`.

The init loaded cpufreq at boot, at a 10 ms rate limit, with the A72s off.
cpufreq-dt left out CPU8 and CPU9 as offline and not ready.

1. **Bring-up.** The module loaded, `online` read 0-9, and no policy8 existed (cpufreq
   logged "failed to find data" for CPU8-9, as expected). The clock driver read
   750 MHz, CPU8 and CPU9 measured 750 MHz, and their hashes matched the A53
   reference. The CCI made 216 transitions in 30 s of light load, with no update
   failure. The kernel stayed untainted.
2. **Soak, 30 min** (`soak.sh load 1800`, with the A53s on schedutil and the zone on
   the power allocator).
   - Hash rounds: CPU7 10299, CPU8 7137, CPU9 7138, with no mismatch.
   - The SoC peaked at 63.8 C. No fault line.
   - The allocator held policy4 at 1755-2002 MHz; the CCI ran at 754-988 MHz.
3. **Hotplug.**
   - The A72s went down and up twice, each time back at 750 MHz with correct hashes.
   - CPU4-7 went down and up three times, first on this kernel, with correct
     hashes. Online read `0-3,8-9` while they were down.
   - The 5 % check against `scaling_cur_freq` could not work under schedutil: the
     policy drops as soon as the measuring load ends, so even before any hotplug it
     read 1994 against 1495 MHz.
   - Pinned instead with the performance governor at a 2002 and a 1209 MHz cap,
     CPU4 measured 2000 and 1208 MHz before the third round and 2000 and 1207 MHz
     after it. So firmware does not leave the L PLL at another rate across a
     cluster off and on.
4. **Idle cost on battery** (five 8 min phases, lid open, screen blanked, Wi-Fi
   associated, A53s on schedutil).
   - Means, in mA:

     | Phase | CPUs online | Mean |
     | --- | --- | --- |
     | online | 0-9 | 201.3 |
     | down | 0-7 | 158.5 |
     | llonly | 0-3 | 147.7 |
     | down2 | 0-7 | 216.3 |
     | online2 | 0-9 | 178.2 |

   - The display lit again by itself during down2, and the start of the first
     online phase had four samples above 250 mA. The custodian left out the samples
     above 250 mA. That gives online 183.3 and down2 159.4, so the repeat phases
     agree within 5.1 mA (all ten) and 0.9 mA (no A72s).

Interpretation:
- **The A72 pair, idle in WFI at 750 MHz and 1.0 V:** about 21.8 mA against the
  cluster down with BUCKB on, or about 90 mW at about 4.1 V. Step 3 estimated
  100-130 mW.
- **CPU4-7 online and idle:** about 11.3 mA, or about 45 mW, against CPU0-3 alone.
- These are differences of means with a few mA of drift, on one unit and one
  boot.
- The A72 figure understates what the vendor off path would save, because BUCKB
  stays on.

What R1 settles: the A72s come up, compute correctly for 30 min beside A53 scaling,
the CCI and the power allocator, and go down and back up on the release base. With
the amended 0715, the CCI keeps scaling while they run without a policy. CPU4-7
hotplug works and keeps the L rate.

What it does not settle:
- A72 frequency scaling and the T4a stage 6 restore, which need a CPU8 policy;
- runs of hours;
- suspend with the A72s online.

The recommendation to the owner stands: keep `a72-at-boot` off until A72 scaling has
passed, because loading by default today means A72s at a fixed 750 MHz with no cooling
of their own. The owner decided on 2026-11-13: wait for A72 scaling. `a72-at-boot` stays
off until T4b and the steps after it pass.

**Re-up design for T4b (2026-11-13, compile-checked, not run).** The owner set
the goal of full A72 support, loaded by default. The re-up problem found after T4a
is solved without a new writer:
- VPROC2 keeps the voltage of the A72s' last operating point while both are down,
  because their cpufreq policy only goes inactive.
- [0775](../../patches/proposals/0775-arm64-dts-mediatek-gemini-station-DVFS-keep-VPROC2-a.patch)
  makes 880 mV VPROC2's floor, both as its regulator minimum and as the lowest A72
  point. 338 and 676 MHz move from 870 to 880 mV. 880 mV is this unit's voltage for
  845 MHz, so it covers the 750 MHz that the firmware's `CPU_ON` starts the cluster
  at, whatever point came last.
- [0776](../../patches/proposals/0776-soc-mediatek-mt6797-a72-bring-the-cluster-back-on-a-.patch)
  lets the A72 module prepare the cluster again with BUCKB's `0xd9` anywhere from
  `0x3a` to `0x5a` (880-1200 mV). `0xda` must still read `0x46`, since the
  provider writes only `0xd9`. The first bring-up at module load still requires
  1.0 V.
- 0702 then puts the last clock rate back before cpufreq reads it.
- VSRAM_B comes back at the voltage the coupler last set, which the A72 module
  stores while both A72s are down.

Neither patch adds a register write.

**T4b result (owner-approved 2026-11-14, one boot; stages 1-4 passed, stage 5 ended in a
power cut).**

Setup: station-work-124 (boot2 `923cffb1...`, from `fd9ca150`, package `af4dd2b9...`),
boot `9c688df7`, on battery at 61 %, with `cpufreq-at-boot` and `a72-at-boot` off. The
custodian hand-loaded the six modules in the request's order; all hashes matched. The
scripts were `t4b.sh` `92041c93...` and `soak.sh` `d1f2380d...`.

1. **Load.** Passed. policy8 covered CPU8-9 on userspace. cpufreq-dt moved CPU8 from the
   firmware's 750 MHz to 845 MHz, with VPROC2 880 mV and VSRAM_B 1.0 V. The clock
   driver read 845 MHz, CPU8 measured 845 MHz, and the clock driver was not faulted.
2. **Up the table.** Passed. All 16 points from 338 to 2522 MHz: VPROC2 followed the
   table from 880 to 1200 mV, VSRAM_B stayed 1.0-1.2 V and at least 10 mV above the
   rail below the top, CPU8 measured within 1 MHz of each point, and the hashes on
   CPU8 and CPU9 matched CPU0. The SoC went from 28.3 to 37.4 C.
3. **Down the table.** Passed, all 16 points.
4. **Hotplug at 338 and 2093 MHz.** Passed both times. The A72 module logged "cluster
   prepared again" on a scaled rail, the clock driver logged "A72 clock restored",
   and VPROC2 did not move while both A72s were down. This also passes T4a stage 6.
5. **Schedutil and the power allocator.**
   - Setup: all three policies on schedutil, and `soc-thermal` on the power
     allocator with the init's gains. Then `SOC_LIMIT=80000 soak.sh load 600`,
     which hashes on CPU7, CPU8 and CPU9, with a 10 s sampler.
   - Sample 1: SoC 32.0 C; LL 1118, L 1352 and A72 845 MHz; battery -246 mA.
   - Sample 2, 10 s later: SoC 72.1 C; LL 221 and L 325 MHz, both at their
     lowest; A72 2093 MHz; battery -1493 mA.
   - About 60 s later the device lost power without any log. The persistent journal
     ends 75 s into the soak with no thermal, regulator, coupler, warning or
     shutdown line, and pstore was empty.

What stages 1-4 show (observed, one boot): A72 voltage scaling over the whole base
table works on this unit, and the re-up design (0775, 0776) and the rate restore (0702)
work.

What stage 5 shows: under sustained load the power allocator gave its budget to the A72s
and left them at 2093 MHz, while it took the A53s to their lowest points. The SoC sensor
rose 40 C in 10 s. Both the soak script and the sampler poll every 10 s, so neither could
act on that.

Cause of the power cut (unknown; candidates, none observed):
1. **Thermal.** A CPU hotspot reaching the 117 C hardware trip. The documented action
   is a TOPRGU reset, not a power-off, so this needs the reset path to end in power-off.
2. **Battery side.** Undervoltage or over-current protection at about 1.5 A and rising.
3. **DA9214.** A BUCKB over-current, temperature or power-good event.

The read-only reads requested next are DA9214 `EVENT_B` (`0x53`: power-good B,
temperature warning and critical, over-current B) and `STATUS_B`, the charger's
`REG0C`, and TOPRGU `0x1000700c` bit 18.

Until the cause is known, the A72s stay out of sustained load above 1495 MHz.
Before any repeat:
- the monitor must poll at least every 1 s;
- the A72s need a cap or their own trip below the allocator's;
- a first sustained run should go point by point, on USB power, to separate heat from
  supply.

**After T4b: fault reads (observed, boot `cf0f7530`, the first after the cut, all reads
only).**
- DA9214: `EVENT_B` `0x03` (power-good A and B, likely this boot's own power-up
  edges), with no over-current or temperature event latched. `STATUS_A` `0x03`,
  `STATUS_B` `0xc1`, `EVENT_A` `0x02`.
- TOPRGU `0x1000700c` read 0.
- BQ25890 `REG0C` read 0 twice.

So the A72 rail's controller saw no over-current or over-temperature. Heat and
battery-side protection remain. The MT6351's own power-off reason is not yet read.

**T4c design: one A72 point at a time (proposed, not run).**
[`t4c.sh`](t4c.sh) loads only CPU8 and CPU9, with hashes, at one point after another
from 1495 to 2522 MHz, for 60 s each.
- It samples every second: every thermal zone, the battery's current and voltage,
  VPROC2, VSRAM_B and policy8.
- At the first limit it caps policy8 at 845 MHz before it stops the load. The
  limits are the SoC at 70 C, the battery below 3.5 V or above 2.5 A, a hash
  mismatch, a new fault line, or CPUs going offline.
- Between points it waits for the SoC to cool below 45 C.

The first run is on USB power, then the same on battery. The point and the reading
at which a run stops, and whether USB power changes it, separate heat from supply.

**Likeliest cause, from the fuel-gauge session (inferred, not yet confirmed from the
PMIC):** the MT6351's hardware undervoltage cut-off. LK sets it at 2.70 V, and it cuts
power at once, with no log. This cell's effective resistance under load is about
0.4 ohm. The gauge read about 30 points high on that image (fixed in 0747); the voltage
at rest after the cut, 3.751 V, puts the real charge at about 25-30 %. So the T4b soak
loaded a cell at about 3.75-3.8 V, which sags to about 3.15-3.2 V at 1.5 A, and A72
bursts can reach 2.70 V.

For that reason t4c.sh:
- writes its log to a path given as `LOG` and syncs it every second, so a log on
  persistent storage survives a cut;
- with `VBAT_START`, refuses a battery run below that voltage at rest, which should
  be 3.9 V.

If this is confirmed, loading the A72s by default needs a battery-aware CPU limit
first. Mainline has nothing like the vendor's low-battery and over-current
throttling.
The writes are within T4b's admitted list. It was dry-run in the dev VM against
substituted paths, for a pass and for each stop.

**Battery-aware CPU cap (built, compile-checked, not run).** The vendor kernel never let
CPU load reach the cut-off. Its low-battery comparator (3.40/3.25/3.10 V) and its
dynamic headroom (DLPT, from the battery's measured impedance) both set a CPU power
budget ahead of time. The fuel-gauge session will report the headroom as the
battery's `current_max`: (OCV - 3.10 V) / R(T), with a change event when it crosses a
band.

[0785](../../patches/proposals/0785-cpufreq-cap-frequencies-to-the-battery-s-current-hea.patch)
adds `battery-headroom` (`=m`, not loaded by anything):
- On each change event it adds a named charger's input limit while that charger is
  online, takes off a 700 mA reserve for the rest of the system, and caps the CPU
  policies through `freq_qos`.
- Each policy's worst case is all its CPUs busy at the cap. The current comes from
  the energy model's power plus 30 %, at 3.1 V.
- Policies are cut from the highest capacity down, so the A72s go first.
- It counts 85 % of the charger's input limit, since the charger draws that at its
  input, ahead of its conversion loss. On the station the charger is
  `bq25890-charger-0`.
- While the battery reports no headroom, `fallback_ua` stands in for it. Left at 0,
  nothing is capped.

The gauge's `current_max` (0784, `a048254a`) uses the new cell's 165 mOhm until it
has learned the real resistance. The fuel-gauge session was asked to apply a
conservative floor until then; that request was not yet answered.

The reserve, margin and floor are estimates until T4c and a measured energy model
replace them. Loading the A72s by default waits on this module running with the
gauge's value.

**T4c run A, on a charger (observed, owner-approved, boot `cf0f7530`, image 124,
`t4c.sh` `f65df596...`; stopped on temperature).** The charger was online throughout,
and the battery was charging at every point.
- **1495 MHz:** held 60 s with the SoC at most 68.6 C. Some samples show policy8 at
  1378 MHz: the thermal framework's own cooling throttled the A72s below the 70 C
  stop.
- **1677 MHz:** held 60 s with the SoC at most 67.2 C. In the cool wait the SoC zone
  fell from 63.3 to 48.2 C in about 2 s.
- **1885 MHz:** the SoC rose from about 48 C past 70 C within 2-3 s, and the script
  stopped at 72.9 C, capping the A72s at 845 MHz.
- The other zones stayed near 40 and 25 C.

Reading:
- On this unit, two loaded A72s at 1885 MHz or more heat the SoC sensor faster than
  any 100 ms-scale controller can follow, even with ample supply.
- The SoC zone tracks the A72 hotspot within about a second.
- T4b's cut fits heat and battery sag together: 72 C at +10 s, then the allocator
  holding the A72s at 2093 MHz on a weak cell.

So before loading by default:
- A72 sustained load stays at 1677 MHz or below. This needs either a cap on
  policy8 or the A72s' own passive trip, below the allocator's 75 C and acting
  within one poll.
- The higher points are for short bursts only, once something can hold them there.

**T4c run B, on battery (observed, same boot).** The battery was charged to full
(4.06 V while supplying 417 mA), then unplugged, with VBAT_START at 3.9 V. The result
matched run A:

| MHz | SoC max | Board max | Battery current, peak | Battery voltage, min | Result |
| --- | --- | --- | --- | --- | --- |
| 1495 | 67.7 C | 39.7 C | -1.27 A | 3.718 V | held 60 s, 18 samples throttled to 1378 MHz |
| 1677 | 66.1 C | 39.5 C | -1.15 A | 3.730 V | held 60 s |
| 1885 | 71.5 C | — | — | 3.708 V | stopped on temperature within about 2 s |

From full, the battery sagged about 0.35 V at about 1.2 A (about 0.3 ohm), far above
the 2.70 V cut-off. The board zone peaked near 39.7 C on both runs, so the charger's
heat was not what limited run A.

Conclusion of T4c: heat limits sustained A72 speed on this unit to 1677 MHz, with
supply or not. T4b's cut needed all ten cores loaded on a battery at about 25 % real
charge, on top of that heat.
[0786](../../patches/proposals/0786-arm64-dts-mediatek-gemini-station-DVFS-make-fast-A72.patch)
marks the A72 points from 1885 MHz up as `turbo-mode`. cpufreq leaves them out until
boost is switched on, so the A72s' sustained top is 1677 MHz. 0785 covers low
charge.

**T7 design: 60 min, all ten loaded, under heat (proposed 2026-11-14, not run).**
The owner asked for T7 after T4c.

The image is station-dvfs with:
- 0784, the gauge's `current_max`;
- 0785, `battery-headroom`;
- 0786, A72 points from 1885 MHz boost only, so the A72s' top is 1677 MHz.

[`t7.sh`](t7.sh) loads all ten CPUs with hashes for the given time, under schedutil
on the three policies and the power allocator on the SoC zone.
- It samples every second: every thermal zone, each policy's rate, the CCI, VPROC1,
  VSRAM_L, VPROC2, VSRAM_B, and the battery's current and voltage.
- It syncs its log on each line.
- At the first limit it caps the A72s at 845 MHz before stopping. The limits are
  the SoC at 80 C, the battery below 3.5 V or above 2.5 A, a hash mismatch, a new
  fault line, or CPUs going offline.
- It was dry-run in the dev VM.

It runs first on a wall charger, with `battery-headroom` loaded and the charger
named, so its caps are logged as the headroom moves.

Hypothesis: with the A72s capped at 1677 MHz, the power allocator holds the SoC near
75 C and below 80 C for 60 min with every CPU loaded, and no hash differs.

**T7 attempt 1 (observed, owner-approved, image 126, boot `7e99a260`; ended by a
microSD fault, not by a T7 rule).**

Setup: the six modules matched T4b, `battery-headroom` was `6f7e5348...`, boost read 0,
policy8's top was 1677 MHz, schedutil ran at a 10 ms rate limit, and the power
allocator had the init's gains. The charger was online at a 1.5 A input limit.

What ran:
- For about 530 s with all ten CPUs loaded, the SoC sat at 73-77 C.
- The allocator held the A72s mostly at 338-1001 MHz and the A53 policies at about
  0.9-1.5 GHz.
- The battery drew about 60-110 mA, so the charger barely covered the load.
- No hash differed and no thermal stop fired.

How it ended: at 644.7 s the microSD holding the root hung ("Card stuck being busy",
failed reset, I/O errors, journal abort, read-only). `t7.sh` blocked in its log sync
and never reached a rule. The custodian stopped the load and capped the A72s. The
microSD fault is the microSD session's to explain. T7 needs a full rerun once it is
understood.

What it shows so far: with three CPU actors, the allocator does hold the SoC near its
75 C target. It does so by keeping the A72s far below their top, which is the expected
trade, not a fault.

`battery-headroom` logged about 18,000 lines in 14 min, because the headroom changes
with every gauge window. 0785 now updates the caps and logs only when a cap moves.

Also on that image, `current_max` read about 2 times too high from a resistance
restored part-way through learning. The fuel-gauge session's 0790 keeps the
aged-cell floor until each boot's first measured estimate. The cap is not to be
relied on at low charge before an image with 0790.

**T7 attempt 2 (observed, owner-approved, image 127, boot `338dbf30`; stopped on the
80 C rule after about 19 min).**

Setup: as attempt 1, with `battery-headroom` `6a67f22e` (logging fixed), a wall charger
at a 1.5 A input limit, and the log on `/dev/shm`, mirrored every 5 s.

Results over 562 samples at 1 Hz with all ten CPUs loaded:
- **SoC:** 74.6 C on average, with 78.9 C the highest sample. The stop came on an
  80.9 C reading between samples.
- **Board:** 46.3 C at 3 min, 50.2 C at 9 min, 51.5 C at the end, and still rising.
- **A72s:** 338 MHz in 549 of 562 samples, and a few samples at 676-1131 MHz.
- **A53s:** LL averaged 1.09 GHz and L 0.86 GHz. The CCI ran at 533-988 MHz.
- **Battery:** charging at first, then a net drain of up to 379 mA from about 5 min.
  The 1.5 A input does not cover all-ten load. The lowest voltage was 3.928 V.
- No hash differed, no fault line appeared, and the microSD held.

Reading:
- The allocator holds its 75 C target on average with three CPU actors. It does it
  by giving the A72s almost nothing. That is the efficient choice: at the same
  voltage an A72 costs about three times an A53's power per MHz for about 1.6 times
  its work. Under heat the A72s therefore add nothing, and their worth is in bursts.
- The spikes past 78 C plausibly come from the rare A72 steps up. Two A72 cores
  going from 338 to 1131 MHz add about 0.8 W at once, and the SoC sensor follows the
  A72 hotspot within about a second. Inferred, not shown.
- Nothing came near a protection point. The highest reading, 80.9 C, is below the
  vendor's lowest static CPU clamp (85 C) and far below the 117 C hardware reset.
  The 80 C stop was this test's own margin.
- `t7.sh` did not watch the battery temperature, and the board kept rising. It now
  stops at 45.0 C battery temperature, as `soak.sh` does.

**Proposed T7 attempt 3** (owner decision):
- the same setup, with the A72 actor's weight on the control trip lowered from 1024
  to 256 at run time (`cdevN_weight` of `cpufreq-cpu8`), so the allocator stops
  stepping the A72s up into spikes;
- the SoC stop at 85 C, the vendor's lowest static clamp, instead of 80 C;
- the new battery temperature stop at 45 C.

Pass is 60 min with no hash mismatch, no fault and no stop. If the spikes remain with
the A72s held at 338 MHz, the A72s are not their cause, and the allocator's gains need
the cpufreq session.

**T7 attempt 3 (observed, owner-approved, image 128, boot `2765f020`; passed, 92 min).**

Setup:
- the seven modules as in attempt 2, with `battery-headroom` naming `bq25890-charger-0`;
- schedutil at a 10 ms rate limit, and the power allocator at the init's gains;
- the `cpufreq-cpu8` actor's weight on the control trip set to 256;
- the SoC stop at 85 C, the battery stop at 45 C;
- a wall charger at a 1.5 A input limit;
- at the start, the battery at 24.4 C, the board at 28.2 C and the SoC at 29.3 C at rest.

`battery-headroom` capped policy8 at 1495 MHz, not 1677 MHz, from the start. It
reported a headroom of 2122714 uA and a CPU budget of 1422714 uA, so the module ran
with the gauge's value for the whole test.

`t7.sh` counted loop passes, not seconds, and a pass takes about 2.6 s. So "3600"
meant about 2.6 h. Attempt 2 had stopped early, so this did not show before. The
custodian ended the run after 92 min, past the intended 60. The log reads
`STOP interrupted`, and `t7.sh` capped the A72s at 845 MHz as designed. `t7.sh` now
runs for the given seconds of uptime.

Results over 2139 samples with all ten CPUs loaded:
- No hash differed, no fault line appeared, and no stop fired. Taint 0; the microSD
  held.
- **SoC:** 82.5 C at most, with four samples at or above 80 C.
- **A72s:** 338 MHz in 2137 of 2139 samples. The other two were the first sample at
  1495 MHz and one at 676 MHz.
- **A53s:** LL averaged 1.05 GHz and L 773 MHz.
- **Battery:** at most 28.6 C, at least 3.785 V, and a drain of at most 693 mA on
  the charger. It ended at 87 %.

Reading:
- By its stated rule (60 min, no mismatch, no fault, no stop) T7 passes. Ten CPUs
  ran 92 min under heat, the power allocator and the battery cap with correct
  results.
- The spikes past 80 C remained with the A72s held at 338 MHz throughout. So the
  A72 steps up did not cause them, and the inference from attempt 2 is withdrawn.
  The allocator's response to the A53s and the GPU is the cpufreq session's to
  tune. The spikes stayed below the vendor's lowest static clamp (85 C).
- At weight 256 the A72s stayed at their floor under sustained heat. At 1024 (attempt 2) they
  stepped up in 13 of 562 samples. Since the weight did not change the spikes, the
  tree keeps 1024.
- What this does not show: the A72s at speed under heat. Under sustained all-ten
  load the allocator spends the budget on the A53s, as expected, and the A72s'
  worth is in short bursts. T4b and T4c covered the A72 points themselves.

Next: T8 (suspend with the A72s online), then T9.

**T8 result (observed, owner-approved, image 128, boot `2765f020`; passed).**

Setup:
- on battery, at 99 %, with the battery at 22.9 C;
- the seven modules as in T7 attempt 3, `battery-headroom` included;
- schedutil, the power allocator at the init's gains, and the A72 weight at 1024;
- each cycle was an RTC alarm 20 s ahead, then `systemctl suspend` (s2idle) through the
  sleep hook.

On battery `battery-headroom` capped policy8 at 1131 MHz or below, so the move after
each resume went to the cap at that moment (1131 MHz), not to 1378 MHz.

Before the cycles and after each of the two resumes, the readings were the same:
- `online` read 0-9, with three policies;
- the clock driver read policy8's rate (845 MHz), not faulted;
- the CPU8 and CPU9 hashes matched CPU0;
- VPROC2 880 mV and VSRAM_B 1.0 V, unchanged.

Each cycle resumed in about 18 s of wall time. `suspend_stats` rose from 1 to 3
successes with no failure.

After each resume, policy8 moved to 1131 MHz: the clock driver read 1131 MHz, CPU8
measured 1131 MHz, and VPROC2 moved to 930 mV. So the A72 rail write over I2C6
works after resume. It came back down to 845 MHz and 880 mV when released.

A 120 s load on all ten afterwards (`t7.sh` `ee42d0db`) ended `passed`:
- the SoC at most 73.5 C;
- the battery at least 3.584 V and at most 1.43 A;
- the A72s at 338 MHz in 44 of 45 samples.

No fault, resume error or warning appeared in either cycle, and the taint stayed 0.

Reading: s2idle keeps the A72s online with their policy, rate and rails, and the
firmware leaves the B PLL and VPROC2 alone across it. The A72s still scale and carry
load afterwards. This is two cycles on one boot.

**Before T9.** The station init does not load `battery-headroom`, and loading the A72s
by default needs it. Its cpufreq block now loads it, naming the charger, when policy8
exists, and the station image packs it.

**T9 result (observed, owner-approved, image 129, boots `b7e1b7c5` and `2f6856a8`;
passed, with one finding).**

Image 129 is image 128's kernel package composed with the init and `compose-station.py`
from 8c5ceea4. Its initramfs carries `battery-headroom` `6a67f22e` and `mt6797-a72`
`b0311656`, as T7 and T8 used. Both boots ran on a wall charger with the battery at
100 %, with `a72-at-boot` and `cpufreq-at-boot` set and nothing loaded by hand.

On both boots:
- the status lines read `a72=loaded cpus=0-9`, then
  `cpufreq=loaded,da9213-legacy-regulator,mt6797-vsram-regulator,clk-mt6797-mcusys,cpufreq-dt,mtk-cci-devfreq,power_allocator,battery-headroom`;
- there was no "leaving it out" line;
- three policies ran on schedutil at 10 ms, with the power allocator at 60/60/10/3000
  and weights LL 4096, L 1024, A72 1024 and GPU 1024;
- policy8 read 845 MHz with a top of 1677 MHz, and the clock driver read 845 MHz,
  not faulted;
- the CPU8 and CPU9 hashes matched the reference;
- VSRAM_B stayed at or above VPROC2 + 10 mV, and taint was 0.

A 120 s load on all ten (`t7.sh` `ee42d0db`) ended `passed` on both boots:

| Boot | SoC max | Battery min | A72 points |
| --- | --- | --- | --- |
| `b7e1b7c5` | 77.7 C | 4.035 V | 338-1495 MHz |
| `2f6856a8` | 78.5 C | 4.048 V | 338-1677 MHz |

With the A53s less loaded at the start of these short runs, the allocator let the
A72s up, unlike in T7's long run.

**Finding: the first cap can come minutes late.** `battery-headroom` logged "no headroom
reported, no cap" at about 4 s on both boots. Its first cap came at 20.6 s on boot 1, but
only at 154.9 s on boot 2, after the load had ended.
- **Cause, from the code:** the module reads the battery's `current_max` only on a
  power-supply change event. Since 0794, the gauge raises an event only when the
  headroom moves a band from the value last reported, at most once in 30 s. The first
  valid value, after the -ENODATA before it, raises none. So the first cap waits for
  any later battery or charger event. On boot 1 one came within seconds; on boot 2, at
  a steady 100 % on the charger, none came for two and a half minutes.
- **Risk:** on battery at low charge, all ten CPUs can run uncapped in that time, which
  is the T4b case.
- **Fix:** the gauge raises one event when the headroom first becomes valid. That is
  the fuel-gauge session's patch, and the request went through the custodian. The A72s
  stay off by default for battery use until an image with it shows the first cap
  within a gauge window of the first valid headroom.

**T10 result (observed, owner-approved, image 130 with 0795, boot `c364c1a2`; the first
cap passed).** Image 130 is built from b858c0ca. Its initramfs and module hashes match
image 129. An earlier boot, `9945f5b8`, had a USB charging host attached and does not
count.

On battery, cable out, with the gauge at 100 %:
- `battery-headroom` logged "no headroom reported" at 4.1 s and its first caps at
  18.0 s: headroom 2.56 A, CPU budget 1.86 A. The policies' maximums took the caps.
  At that headroom none was below a policy's top.
- The T9 status, hash, clock and rail checks passed, with taint 0.
- A 120 s load on all ten ended `passed`: the SoC at most 76.5 C, the battery at most
  2.01 A and at least 3.522 V (at 1.71 A, the A72s at 1131 MHz). At rest afterwards the
  battery read 4.099 V.

Reading:
- 0795 closes the first-cap gap: the cap came about 14 s after the module's first
  read, within the expected 10-20 s.
- The sag fits the resistance the gauge uses. A headroom of 2.56 A from about 4.10 V
  to the 3.10 V target means about 0.39 ohm. At 1.71 A that predicts about 3.43 V, and
  3.52 V was measured, so the gauge was on the safe side. The window-averaged current
  lags bursts, which explains the larger sag in the first sample.
- The cap aims the terminal at 3.10 V under load, as the vendor's throttling did.
  The PMIC cuts off at 2.70 V. `t7.sh`'s 3.5 V stop is that test's own margin, not a
  protection point, so on battery at lower charge `t7.sh` will stop before the cap
  limits anything.
- Not shown: the cap holding a load at low charge, where T4b lost power without it.
  That is the measurement that decides battery default-on.

**Owner decision (2026-11-16):** keep the A72s off at boot while on battery until the
cap is shown at low charge. `a72-at-boot` is renamed `.off` and `cpufreq-at-boot` stays
set, so the station boots A53-only and the init skips `battery-headroom`. The low-charge
test (T11, the cap holding all-ten load from 3.70-3.80 V at rest) was approved later
the same day; it waits for the battery to rest at that level.

**battery-headroom's margins from the battery runs (desk analysis, 2026-11-16).** The
owner asked for this ahead of T11. The inputs are:
- the two all-ten load logs on battery, T10 (`c364c1a2`) and T8's load (`2765f020`);
- the module's caps in dmesg;
- the energy model of image 131's DVFS tree: coefficients 78 (LL), 129 (L) and 396 (A72),
  at the OPP voltages.

The raw logs stay private.

How the module counts:
- A policy's current is its energy-model power with every CPU busy, times
  (100 + `leak_pct`)/100, divided by `vmin_uv`.
- It cuts the A72s first, then L, then LL, until the sum fits the battery's
  headroom less `reserve_ua`.
- A re-implementation of this, fed T10's headroom of 2.56 A, gives the logged caps
  2158/2002/1547 MHz.

What the logs show:
- **Against the battery current,** the energy model is low. The measured battery
  current, less a 200 mA base, is 2.6-3.6 times the model's power over 3.1 V (median
  of each run), and up to 4.7 times. The model leaves out the CCI, DRAM, the
  converters' loss and the leakage at 70-77 C, and the coefficients are estimates.
- **End to end,** what counts is whether the terminal stays above 3.10 V when the cap
  allows a load. Two things are conservative and partly cancel the low model: the
  gauge's resistance (about 0.40 ohm against about 0.3 ohm seen in T10) and the 3.1 V
  divisor.
  - The factor that would have matched the voltage actually measured is about 1.1-1.6
    at the median and 1.4-2.3 at the 90th percentile, with the 700 mA reserve.
  - Today's 1.3 sits at the median, not at the tail.
  - This rests on an assumed open-circuit voltage of about 4.15 V on both runs.
- **The cost of a safe factor.** With `leak_pct` 130 (factor 2.3), the A72s are held at
  338 MHz from full charge down, because the rule budgets for all ten CPUs busy at
  once and cuts the A72s first.

| Rest OCV | Headroom | Caps at 30 (A72/L/LL MHz) | Caps at 130 |
| --- | --- | --- | --- |
| 4.10 V | 2.56 A | 2158/2002/1547 | 338/2002/1547 |
| 3.90 V | 2.05 A | 1131/2002/1547 | 338/1495/1547 |
| 3.75 V | 1.67 A | 338/1885/1547 | 338/832/1547 |
| 3.60 V | 1.28 A | 338/962/1547 | 338/325/1118 |
| 3.50 V | 1.03 A | 338/325/1118 | 338/325/338 |

The table assumes the gauge's resistance at 0.39 ohm.

Choices, and what stays as built:
- **`leak_pct`** stays 30 for T11. Both runs here started from full, so neither
  measured the tail at low charge. T11 does, with its 3.0 V stop 0.3 V above the
  cut-off. The value then comes from T11's log.
- **`reserve_ua`** stays 700 mA. The base at rest was about 200 mA. The rest covers
  the display and part of the GPU, which the module does not cap; the GPU's
  energy-model top is about 760 mW.
- **`vmin_uv`** stays 3.10 V, the vendor's throttling point.
- **`fallback_ua`** stays 0. Since 0795 the first cap comes about 14 s after the
  module's first read, and 0796 starts the gauge from the PMIC's start-up OCV.
- **Not a tuning question:** a static all-busy budget that is safe at its tail leaves
  the A72s little on battery. The vendor paired its budget with the PMIC's
  low-battery interrupt (3.40/3.25/3.10 V), which reacts to real sag without polling.
  With that as a backstop, the budget can sit at the median instead of the tail. That
  is a design choice for the owner, after T11.

**T11 result (observed, owner-approved, image 137, boot `2bea635f`; passed).**

Image 137 was built from 735859f0. Its seven A72 and cpufreq modules match T7-T10.

Setup:
- `a72-at-boot` and `cpufreq-at-boot` set, SODI unloaded, nothing loaded by hand;
- powered off at 28 % (3.673 V at 168 mA), cable out, for 15 min;
- after 2 min idle on the new boot: 3.651 V at 177 mA (about 3.72 V open-circuit),
  `current_max` 1.22 A, battery 23.9 C.

Checks:
- The init loaded the whole stack, `battery-headroom` included.
- The first caps came at 20.8 s: headroom 1.36 A, CPU budget 0.66 A, caps
  338/1209/1547 MHz.
- The clock, the hashes and taint 0 were as in T9.

The load: `t7.sh 300` with the stop at 3.0 V ended `passed` after 153 samples.
- **Vbat:** at least 3.072 V (at 1.77 A). 10 samples were below the cap's 3.10 V
  target. The battery drew at most 1.79 A.
- **Temperatures:** the SoC at most 76.7 C, the battery at most 30.7 C.
- **Rates:**
  - The A72s were at 338 MHz and LL at 1547 MHz in every sample.
  - L ranged from 468 to 1495 MHz, under caps that moved between 832 and 1495 MHz as
    the headroom moved between 1.24 and 1.47 A.
  - L ended alternating 468/650 MHz near 74.5 C, which looks like the power
    allocator (inferred).
- **Afterwards:** 3.611 V at 198 mA idle.

`a72-at-boot` is back to `.off`.

Reading:
- The cap held all-ten load on an aged cell at about 30 % charge. The terminal stayed
  0.37 V above the 2.70 V cut-off, where T4b lost power without a cap.
- A re-implementation of the module reproduces every caps line of the boot.
- **At the tail it overshot its own target by up to 28 mV.** The samples below
  3.10 V ran L at 962-1352 MHz. Measured battery current was about three times the
  energy model's power over 3.1 V, as in the full-battery runs. One L step is worth
  about 33-47 mV here.
- The headroom rose during the load from 1.36 to 1.47 A, while the battery warmed
  and its modelled resistance fell. That is the gauge's input.

Change: `leak_pct` now defaults to 50
([0785](../../patches/proposals/0785-cpufreq-cap-frequencies-to-the-battery-s-current-hea.patch)).
At T11's headrooms that caps L one or two steps lower, at 468-1209 MHz. That would have
kept the lowest sample at about 3.12 V (estimated, not run). `reserve_ua` 700 mA,
`vmin_uv` 3.10 V and `fallback_ua` 0 stay as they are. The new value takes effect on
the next image that rebuilds the module.

What this means for the A72s on battery:
- Loading them by default is safe: the cap holds all-ten load at low charge.
- On battery they run at 338 MHz from a rest voltage of about 3.9 V down, by the
  table above, and only near full charge go higher.
- Using them more on battery needs the low-battery interrupt backstop described
  above. That is the owner's choice.

**Owner decision (2026-11-17): "Yes, A72s on".**
- **On the station,** the A72s load at boot by default from the first image whose
  `battery-headroom` carries the 50 % margin. The custodian sets `a72-at-boot` as
  part of that install, so no battery boot runs with the A72s on the 30 % margin.
  The init's mechanism is unchanged, and `cpufreq-at-boot` stays set.
- **The release image** carries no CPU frequency scaling: its profile has none of
  the cpufreq, CCI or regulator modules, and the A72s are only an optional `hw-start`
  group, unmanaged at 750 MHz. Loading them by default there waits until frequency
  scaling, the power allocator and `battery-headroom` are in the release. The release
  notes must then say that the system reports `Vulnerable` for Spectre-v2 and
  speculative store bypass once the A72s are up, which the owner accepted on
  2026-11-11.
- **The low-battery interrupt backstop** is a separate decision.

**First battery boots with the A72s on (image 138, 2026-11-23): three power losses.**
Image 138 was built from a778e5a6, with `battery-headroom` at the 50 % margin
(`afa5b324`).
- **What happened:** the owner set `a72-at-boot`. Three boots on battery
  (`c9cc6a85`, `8b296753`, `5011ed85`) each lost power within about a minute, before
  SSH came up.
- **Start state:** the gauge read a start-up OCV of 3.726-3.730 V (16-17 %), the
  level T11 started from.
- **The cap:** each kernel journal shows `battery-headroom` loading with "no headroom
  reported, no cap". The journal ends 1-3 s later, during the root's start-up.
- **Recovery:** a fourth boot, `f1247537`, came up on the cable with all ten CPUs.
  - Its first caps came 11 s after "no headroom": headroom 1.24 A, caps
    338/468/1547 MHz.
  - About a minute later upower requested a clean power-off at the gauge's capacity
    of 1 %. That was not a power loss.
  - The gauge's capacity of 1 % disagrees with its start-up OCV reading of 16-17 % on
    the three boots before. That is the fuel-gauge session's to explain.

  This session asked for `a72-at-boot` to stay off for battery boots until a retest
  with the fix.

Cause, inferred from the order of events:
- The init set schedutil, then loaded `battery-headroom`, which caps nothing until
  the gauge's first headroom, about 20 s into boot (T10, T11).
- So the whole start-up of the root ran with all ten CPUs uncapped on a cell at
  about 3.73 V open-circuit, which is T4b's case.
- T11 started from the same level but booted with the cap through the same gap and
  only loaded the CPUs after it. Its boot happened to survive the gap.
- The moment of power loss is not in the journals.

Fix, in the station init:
- `battery-headroom` now loads before schedutil is set, while the governor is still
  the DVFS profile's userspace one at the boot points.
- It loads with `fallback_ua=1000000`. Until the gauge reports, it caps as for a
  1 A headroom: a 0.3 A CPU budget, which gives A72 338, L 325 and LL 897 MHz.
- That needs a recomposed image, not a new kernel.

A better source for the gap is the gauge itself: it knows the start-up OCV at probe,
and could report a headroom from it at once. That is for the fuel-gauge session.

**T12: the gap retest and dark suspends with the A72s (predeclared 2026-12-12, not run).**

Replaced by T13 below.

Candidate: image 155 (boot2 `ce03f656…`). Its init carries the fix above, and its package
has `mt6797-a72.ko` and `battery-headroom.ko` [O]. No new image is needed. `a72-at-boot` is
renamed back on for the run, with `cpufreq-at-boot` set. Not before the suspend draw test in
the [deep-suspend record](../2026-11-30-mt6797-deep-suspend-daily/README.md) is over.

Hypothesis: with the cap in place before schedutil, a boot at about 16 % on battery no
longer loses power; and with the A72s taken down first, dark idle and deep suspends work as
they do on eight cores.

Unique observation: the first 20 s of a low-battery boot with all ten CPUs online and the
1 A fallback cap set, which no boot has shown.

Stages, each only if the one before passed:

1. **Cable in, one boot.** The init reports the A72s loaded with CPUs 0-9 online,
   `battery-headroom` in its cpufreq line, the fallback caps (338/325/897 MHz for
   A72/L/LL) and then the gauge's at about 20 s. Taint 0, and equal hashes on CPU0, 8 and 9.
2. **Battery above 60 %, one boot.** The same checks, then `t7.sh 300`.
3. **Battery at 15-17 % on the gauge and about 3.73 V open-circuit, three boots,** each
   left idle for 3 min. No added load. The owner backs up the card's own files first, since
   a power loss can damage them.
4. **Dark, above 60 %, SODI first.** Needs the `cpus-dark` change (below). Screen off:
   `online` reads 0 and SODI entries count. Screen on: 0-9 are back with three policies, the
   driver logs `cluster prepared again for CPU8`, and the hashes are equal. Ten times.
5. **One 60 s deep suspend from dark, then nine more.** Same checks after each wake. The
   cluster was down at entry in no suspend with the CPU0 power-down so far.

Conditions for stage 5:
- **The A72s must be offline before any deep suspend,** also one by lid or menu with the
  screen still on. Otherwise the kernel brings CPU8 back while I2C6 is still suspended. The
  driver's prepare step reads the DA9214 there, so it should fail, and CPU9 is refused
  without CPU8 [I, from the source]. The station would resume on eight cores.
- `cpus-dark` covers only the idle path. A systemd-sleep hook that takes CPU9 and CPU8 down
  and brings them back after the resume is still to be written, before this stage.

Branches:

| Result | Reading | Next |
| --- | --- | --- |
| 1-3 pass | The boot gap is closed as far as three boots show; not a proof | Stage 4 |
| 1 or 2: no fallback cap, or caps missing | The fix does not act | Flag off, read the init |
| 3: a power loss | The cap is too late, too high or not the cause | Flag off for battery boots, no repeat |
| 4: CPU8 does not come back | Hotplug at the rail's current point fails | Flag off, read the `not prepared` line |
| 4 or 5: a hang | The A72 path is not safe with SODI or the power-down | Flag off, `gemini-sodi` stays as without A72s |
| All pass | The A72s can load at boot again | The owner decides whether the flag stays on |

Stops: any branch above but the passes; a kernel warning or taint; the SoC at 80 C; under
load, the battery at 3.5 V in stage 2. The flag goes back to `.off` after any stop.

Cost to weigh at the end: two idle A72s drew about 100-130 mW more than the cluster down
(Step 3), and below about 3.9 V the cap holds them at 338 MHz.

The `cpus-dark` change (gemini-base, written 2026-12-12, not packaged or installed): it now
takes the A72s too, CPU9 and CPU8 first, and brings them back last with CPU8 first, which the
driver requires. Run against a substituted CPU tree with ten, nine, eight and one CPU online
and with the screen lit [O]: the order is right, and with the A72s offline it does as before.

**T13: ten cores in the performance profile only (owner, 2026-12-12; predeclared; runs 1 and 2 below).**
The owner asked for all ten cores in performance mode. This replaces T12's plan of running all
ten from the boot on, and so its stage 3, the low-battery boots.

Design:

- **Image 157's `init` loads the A72 driver first, as before, then parks both** once the
  frequency modules are in and before schedutil: policy8 held at 338 MHz, CPU9 offline, then
  CPU8. The root's start-up, where image 138 lost power, then runs on the A53s. If they do not
  park, `battery-headroom` loads with its 1 A fallback as before.
- **It loads by default**, if `cpufreq-at-boot` exists and `/mnt/data/no-a72` does not.
  `a72-at-boot` is no longer read, so it can stay off for older images, which would run all ten.
- **`cpu-profile performance` (gemini-base 85) brings them back, on the charger only:** CPU8,
  CPU9, `battery-headroom`, and only then rates above 338 MHz. Leaving the profile undoes it. The
  profile already follows the cable.
- **On battery they stay parked.** Below about 3.9 V at rest the cap would hold them at 338 MHz,
  and it counts them when it caps the A53s [I, from the module and T10-T11].
- **The sleep hook takes them down** before any suspend and puts the profile back after it.

Checked off the device: the profile script against stand-in files, with the charger in and out,
a second run, and the cap module failing, which leaves them parked [O, VM]. In the emulator the
driver refuses the cluster, which the model lacks, and the boot goes on with eight CPUs [O].

Candidate: image 157, boot2 `c80fe76c…`: image 156 with another `init`, and gemini-base 85
(`806d5d6a…`). Written from boot `a0992956`, readback matching, predecessor 156 [O].

Hypothesis: boots and suspends stay as they are on eight cores, and on the charger all ten run
under load within the limits. Unique observations: suspends with the CPU0 power-down after the
A72 rail was turned on, which no run has shown, and the A72s coming up from a live desktop.

Stages, each only if the one before passed:

1. **Boot with the cable out, above 60 %.** `a72=loaded`, `a72-parked` in the cpufreq line, CPUs
   0-7, no cap loaded, taint 0.
2. **Four 30 s suspends, cable out.** Each wakes on its timer, Wi-Fi rejoins, CPUs 0-7.
3. **Cable in.** The profile turns to performance: CPUs 0-9, three policies, the cap loaded, and
   equal hashes on CPU0, 8 and 9. Then ten cycles of balanced and performance.
4. **`t7.sh 300` on the charger,** all ten loaded.
5. **Cable out again:** CPUs 0-7 and the cap unloaded.

| Result | Next |
| --- | --- |
| 1: not parked, or the driver fails | Read the status file; write 156 back if the boot is worse than before |
| 2: a hang or a failed wake | The A72 rail and the sleep program do not go together: 156 back, no retry |
| 3: CPU8 does not come back | `no-a72`, read the `not prepared` line |
| 4: a power loss, or the SoC at 80 C | Performance goes back to eight cores |
| All pass | Daily use. The idle and asleep cost of the rail left on is still to be measured |

**T13 run 1 (2026-12-12, boot `c1b4875b`, image 157): stages 1 and 2 passed, stage 3 stopped.**

- **Stage 1 passed** [O]: on battery at 95 %, `a72=loaded`, `a72-parked`, CPUs 0-7, no cap
  loaded, taint 0. Both A72s were down about 0.17 s after they came up, and the desktop bar
  appeared at 18.8 s, against 18.65 s before.
- **Stage 2 passed** [O]: four suspends of 30 s with the CPU0 power-down, each woken by its timer,
  Wi-Fi joined 3.0 s after, CPUs 0-7, no new warning.
- **Stage 3 stopped at its third cycle** [O]. Three times all ten CPUs came up, with equal hashes
  on CPU0, 8 and 9 and the cap loaded. The fourth time CPU8 was refused: `DVFSP firmware check
  failed: -112`, then `CPU8 not prepared`. From then on every voltage change was refused too,
  so the A53s kept the rates they had. Nothing hung, and the profile went back to eight cores.
- **Cause** [O, from the samples and the source]: the check wants the I2C6 clock gated. In the
  failing sample it was open, with the firmware's own registers unchanged, and CPU4's voltage
  write failed in the same microseconds. The check did not wait for transfers already on the bus,
  and it keeps its fault until a restart. Earlier hotplug runs did not meet it [I]: cpufreq was
  unloaded, or the rates were held.
- **Fix:** [1044](../../patches/v7.3.8/1044-soc-mediatek-check-the-stopped-DVFSP-between-I2C6-tr.patch)
  takes the lock that covers a whole transfer, as the suspend and resume checks do. Compiled in
  the VM, not run.

The Gemini was asleep when the cable went in, which does not wake it, so the test began only
at the next key press. That is its usual behaviour.

Run 2, on an image with 1044: stage 1, one suspend, then stages 3 to 5 as above, with fifty cycles
instead of ten while a load on the A53s keeps their rates moving. Any `-112` line means the cause
is not, or not only, this one: image 156 back, and no third run.

**T13 run 2 (2026-12-12, boot `99253b32`, image 158 with 1044, gemini-base 85): passed, with the
sleep draw open.**

- **Boot** [O]: taint 0, no `-112`, no failed unit. The charger was in, so the saved performance
  profile brought all ten CPUs up by itself.
- **Fifty cycles** down and up under a load on the A53s [O]: 52 bring-ups in all, equal hashes on
  CPU0, 8 and 9, no `-112` line. Run 1 stopped at its fourth.
- **Five minutes of load on all ten** [O]: SoC 74.8 °C on average and 77.9 °C at most; battery at
  least 4.06 V, discharging at most 343 mA; mean rates LL 1465, L 394 and A72 433 MHz.
- **Charger out** [O]: CPUs 0-7 and the cap unloaded within about 9 s.
- **One suspend of 10 min** [O]: returned, taint 0, Wi-Fi back. It drew 61.8 mA, against 46.8 to
  47.8 mA on image 156 the same morning, and SODI had no entry with the screen off.
  `11271000.usb` stayed runtime-active with its clocks on though the cable was out, and SODI's
  refusals named AP DMA and USB, not an online CPU. The log has `mtu3 ... ip sleep failed!!!` from a suspend
  refused earlier in that boot with the charger in. That this refusal left USB powered is an
  inference; BUCKB, left on, is not excluded as part of the draw. Repeated below.

**The sleep draw again** (2026-12-13, boot `c72f333d`, image 158, gemini-base 86, the charger
out). USB runtime-suspended, no `ip sleep failed`, 92 SODI entries in
15 s, and still 67.3 mA over 10 min [O]. So USB explains the missing SODI entries at most, not the
draw. Image 156 drew 46.8 to 47.8 mA over four such windows with the battery at 91 to 94 %; these
two were at 93 and 97 %. Parked, the A72s leave `vproc-big` (BUCKB) on at 880 mV and `vsram_b` in
use [O]; that this is the extra 15 to 20 mA is an inference. Next: the same image with
`/mnt/data/no-a72`, one window.

| Result | Meaning | Next |
| --- | --- | --- |
| About 47 mA | Loading and parking the A72s costs the rest | Design BUCKB off while both are down |
| Above 60 mA | Something else between 156 and 158, or in the setup | Compare the two images, no change to the A72 driver |
| Between | Part of it | A second window before deciding |

**Without the A72s** (2026-12-13, boot `f1948c32`, the same image 158, gemini-base 87, `no-a72` set, the
charger out at 95 %): 48.0 mA over 600 s [O]. Two more windows on that boot with the desktop closed drew
46.2 and 46.9 mA. So loading and parking the A72s costs the other 15 to 20 mA asleep. That BUCKB and
`vsram_b`, left on, draw it is still an inference. The flag is removed again. Next, not started:
BUCKB off while both A72s are down, in the A72 driver, which needs a new image.

**T14: BUCKB off while both A72s are down (predeclared 2026-12-13).** First by hand on image 158, before any
driver change, as the rail being the cause is still an inference.

- **The write:** DA9214 `0x5e` from `0x01` to `0x00` over I2C6, the vendor's own step after its last
  A72 goes down. Only with CPU8 and CPU9 offline, both power status bits clear, MP2 `0x10132` (the
  firmware's reset) and the B-side isolation `0x2`: the state in which the driver's own bring-up
  first finds the cluster, with BUCKB off.
- **The way back exists:** the driver accepts BUCKB off when it prepares the cluster again, and
  turns it on, waits 1 ms and goes on as at load. It has only met it already on since the load, so a
  bring-up from off at VPROC2's 880 mV floor is new.
- **Run**, cable out, one boot: a 600 s window with the rail on, the write, a 600 s window with it
  off, then CPU8 and CPU9 up at 338 MHz, a hash on CPU0, 8 and 9, and both down again.
- **Stop:** a register not as above, no write; a read back that differs; any stop of
  `suspend-draw.py`; a new kernel warning; CPU8 refused. A hang needs the owner's forced power-off,
  which leaves the rail as the loader sets it. No retry.

| Result | Meaning | Next |
| --- | --- | --- |
| 10 mA or more lower with the rail off, and the A72s return | The rail is the cost | The same write in the driver's hotplug path, on a new image |
| Less than 5 mA lower | The rail is not most of it | No driver change; look at VSRAM_B and what loading changes |
| Between | Part of it | A second pair |
| The A72s do not return | Off at the floor is not a state the firmware starts from | Power cycle; read the refused value or the last line |

**T14 result (2026-12-13, boot `59757aca`, image 158, gemini-base 87): the rail is the cost.** 600.4 s
asleep each, one window per state, battery at 97 %, no kernel warning, taint 0:

| BUCKB while both A72s are down | Fall | Draw |
| --- | --- | --- |
| On at 880 mV, as today | 11,139 uAh | 66.79 mA |
| Off, `0x5e` at `0x00` | 8,224 uAh | 49.31 mA |

- **17.5 mA less,** close to the 48.0 mA measured with the A72s never loaded. CPU0 went to sleep from
  1014 MHz in the first window and 1547 MHz in the second; the rails were at 1200 mV in both.
- After ten minutes asleep the rail still read off and the cluster's registers were unchanged.
- CPU8 and CPU9 then came up from the rail off at 880 mV, at 338 MHz, with the same 32 MiB hash as
  CPU0, and went down again. This is one return.
- Two earlier attempts gave nothing: the desktop's idle suspend cut the first one's battery run-down
  short, and a division by zero in `suspend-draw.py` with `--pairs 0` ended the second after its first
  window, which is the one used above.

**T15: the same in the driver (predeclared 2026-12-13).**
[1045](../../patches/v7.3.8/1045-soc-mediatek-mt6797-a72-switch-VPROC2-off-with-both-.patch) clears
BUCKB's enable bit once the last A72 is dead, after the checks that a new bring-up makes. If one fails
the rail stays on and the kernel says `BUCKB not switched off`. Compiled in the dev VM with `W=1`, no
warning; checkpatch clean.

Candidate: image 159, boot2 `f561c60c…`, kernel package `1d48f8b6…` from `328b631ba`. Against image 158
only `mt6797-a72.ko` differs: the same kernel, DTB and other modules. Written from the station on
2026-12-13 with a matching full readback.

- **Hypothesis:** the rail follows the A72s by itself, across many cycles and a suspend.
- **1. After the start,** on the charger and parked: `0x5e` reads `0x00`. In performance it reads `0x01`
  and `0-9` are online.
- **2. Cycles:** fifty parks and returns with the A53s busy, the rail read in each state, hashes on
  CPU0, 8 and 9 every tenth.
- **3. Sleep,** cable out: one 600 s window as in T14.
- **Stop:** a hang, `-112`, CPU8 refused, a hash that differs, the message above or a new kernel
  warning. The way back is image 158, or `no-a72` on the `linux` partition.

| Result | Meaning | Next |
| --- | --- | --- |
| All pass, 52 mA or less asleep | The fix holds | The image becomes the daily one |
| The rail stays on | A check fails in the hotplug path | Read the message; no harm, as before |
| A return fails | Switching the rail often is not safe | Back to 158, the patch comes out |

**Result: all three stages passed** [O, boot `af90d742`, image 159, gemini-base 87, 2026-12-13].

1. Parked on the charger `0x5e` reads `0x00`. In performance it reads `0x01`, `0-9` are online and the
   A72s reach 1677 MHz.
2. 3 and then 50 cycles under a changing A53 load: the rail was off in every parked state and on in
   every other, and the hashes on CPU0, 8 and 9 were equal every tenth.
3. One 600.4 s window asleep with the cable out: **49.5 mA** (8,256 uAh), against 66.8 mA with the rail
   on and 49.3 mA with it switched off by hand in T14. The rail was still off afterwards.

No `BUCKB not switched off` message, no kernel warning, taint 0. So image 159 is the daily one and
image 158 the fallback. One window on one unit; a whole night is not measured.

**Eight against ten CPUs, on the charger** [O, boot `99253b32`]. sha512 unless named; the short
ones are the mean of two runs in opposite orders.

| Work | 8 CPUs | 10 CPUs |
| --- | --- | --- |
| Python loop | 3.7 s | 2.1 s |
| Sort text | 0.72 s | 0.51 s |
| xz -3 | 5.75 s | 4.7 s |
| One task, 5 s | 203.7 MB/s | 228.5 MB/s |
| Ten tasks, 5 s | 1514 MB/s | 1274 MB/s |
| Ten tasks, 90 s | 1231 MB/s | 922 MB/s |

So the A72s help one task and hurt a full load, where all share one heat and power budget.

**When to park them** [O, same boot, 2026-12-13]. Heat alone does not tell the two apart. One task
for 3 min reached 46 °C. Two for 5 min reached 74 °C, still rising, with both A72s at 1677 MHz all
along. Then 3 to 10 tasks ran on without a break while the A72s went down and up, 45 s measured in
each state after 30 s to settle, twice each:

| Tasks | 10 CPUs | 8 CPUs |
| --- | --- | --- |
| 3 | 564, 499 MB/s | 583, 568 MB/s |
| 4 | 656, 628 MB/s | 677, 668 MB/s |
| 6 | 637, 646 MB/s | 721, 740 MB/s |
| 10 | 786, 780 MB/s | 806, 796 MB/s |

Hot, eight CPUs do more from three tasks up. This is one integer workload on one unit.

**The rule, in gemini-base 86.** `cpu-profile watch`, run by `gemini-big-cores.service` only while
the performance profile is on with the charger in, looks every 5 s. At 70 °C or more with more
than 2.8 CPUs busy it parks the A72s. After 30 s at least, it brings them back once no more than
2.5 are busy or the SoC is at 60 °C or less.

Checked [O, gemini-base 86 (`eb0a8137…`), 120 s loads from 36 to 43 °C, taint 0]:

| Load | 8 CPUs | 10 CPUs, not parked | With the rule |
| --- | --- | --- | --- |
| Ten tasks, mean of two in mixed order | 848 MB/s | not run | 855 MB/s |
| Ten tasks, first round | 932 MB/s | 850 MB/s | 843 MB/s |
| Four tasks | 669 MB/s | 639 MB/s | 671 MB/s |

In the first round eight CPUs ran first, from the coolest start, so the mixed round is the one to
compare. The A72s went down 5 s into each load and were back 4 to 5 s after it. Two tasks for 8 min
kept them up throughout, at 433 MB/s and 76 °C at most. The balanced profile stops the unit. Not
run: the charger pulled out while the A72s are parked, and daily use. Rollback: gemini-base 85.

Also known: with the driver loaded the system reports `Vulnerable` for Spectre-v2 and
speculative store bypass, which the owner accepted on 2026-11-11.

**T4b: A72 voltage.** Profile `mt6797-a53-station-dvfs`, DVFS tree, after the
cpufreq session's own A53 voltage test passes on that profile. Same loading
order: the A72 module, then the cpufreq session's modules, as in the init.

New writes:
- DA9214 BUCKB voltage through the cpufreq session's provider: register `0xd9`
  between `0x3a` and `0x5a` (880-1200 mV since 0775, 300 mV + 10 mV a code), as that
  provider writes it.
- SMC `0xc20003bf` from 100000 to 120000 (VSRAM_B 1.0-1.2 V), always set before
  BUCKB on the way up and after it on the way down.
- The A72 clock sequence from T4a (`0x1001a270[1:0]` to 0 and back, SMC
  `0xc20003b8`, secure reads) for the points above 1495 MHz too: 1677, 1885, 2093,
  2158, 2223, 2262, 2327, 2392 and 2522 MHz.

[`t4b.sh`](t4b.sh) runs the sweeps and the hotplug stage on the device. At each
point it checks the rate, both rails against the table, the clock driver's
read-back, CPU8's measured clock and hashes on CPU8 and CPU9, and it stops at the
first rule broken. It was dry-run in the dev VM against substituted paths.

Stages:
1. Userspace points upward from 338 MHz, each with:
   - the BUCKB selector and the VSRAM_B selector read back;
   - CPU8's clock measured;
   - hashes on CPU8 and CPU9.
2. Downward again.
3. Schedutil and a 10 min load.

Stop on:
- a voltage readback mismatch;
- a coupler refusal;
- any stop above.

**T7: soak under heat.** After T4b, on the DVFS profile, from below 45 C:
`power_allocator` on the SoC zone (as the station init sets it), all ten CPUs
loaded under schedutil for 60 min, sampling every 10 s the SoC temperature, the
three policies' frequencies, VPROC1, VPROC2, VSRAM_L, VSRAM_B and the hashes.
Pass: the allocator binds with the A72s on its control trip, holds the SoC near
75 C and below 80 C, and no hash differs. Stop at 80 C instead of 75 C for this
test, as the cpufreq session's V9. If the A72 pair takes most of the budget
while the A53s fall to their lowest points, its weight is tuned at run time
through `cdevN_weight`, as the LL weight was, and the value goes into the tree.
Weights count only relative to the other actors on the control trip, so the
A72s' 1024 starts level with L, and LL's 4096 is now shared against three
actors. The station init's PID gains (`k_po=60 k_pu=60 k_i=10
integral_cutoff=3000`) were tuned without the A72s; T7 also checks that they
still hold 75 C without poll-to-poll swings, and retunes them if not.
No new write beyond T4b's and those tracefs and thermal sysfs writes.

**T8: suspend.** Two s2idle cycles with the A72s online and all policies
loaded, as the power record's S1 test, which shares its procedure. No new
writes.

**Release decision (owner, 2026-11-11).** Loading the A72 module makes the
whole system report `Vulnerable` for Spectre-v2 and speculative store bypass:
the firmware has no SMCCC 1.1, so there is no `ARCH_WORKAROUND_1` or `_2` to
call, and the A72 has no other mitigation (see Step 4). The A53s alone report
neither. The owner's decision: "spectre is acceptable". The release loads the
A72s by default once T4a-T9 pass, and its notes state that report. Until then
they stay opt-in through `/mnt/data/a72-at-boot`.

**T9: loading at init.** Create `/mnt/data/a72-at-boot` and
`/mnt/data/cpufreq-at-boot`, power off, and the owner selects boot2. Read the
init status lines for the order, `online 0-9`, the three policies and
`battery-headroom` in the cpufreq line. Then a second boot to show it repeats.

## Observations

One read-only reading on station 30, boot `4ac95e75`, with Wi-Fi associated and audio
modules loaded and idle. No hang, write or module action.

| Check | Value | Against the proven state |
| --- | --- | --- |
| `0x10006218`, `0x10006240`, `0x10006244` | `00010132`, `00010332`, `00010332` | Exact match |
| `0x10006290`, `0x10222274` | `00000002`, `00000000` | Exact match |
| `0x10006188`, `0x1000618c` | `003D8108`, `003DC2FF` | A72 bits 7:6 give the same off result. Bits 8, 9 and 14 differ and are not explained; the module does not read them |
| `0x10006180`, `0x10006184` | `2B00005E`, `2B00004E` with audio | Bit 24 is AUDIO and bit 1 is CONN, which fits audio and Wi-Fi on. The module does not read them |
| PSCI | `PSCIv0.2 detected`, no SMCCC version line | Supports the capability design |
| CPUs | present `0-9`, online `0-7` | As expected |
| `1100e000.i2c` | No driver bound | Expected: the handoff is off there. Whether it was deferred was not checked |
| Battery | `current_now` 0, Not charging, 4338720 uV | **Not a usable idle baseline**, so the A72 idle cost needs another method |

So the prestate table applies on this station. The driver's checks are the same ones
compared here, and it would refuse on any difference.

Boot-only test, boot `7dd24578`, image boot2 `e99adaa3...`, package `af871fff...`,
compared with plain boot `24465562`. Module absent from the root and not loaded; no I2C
tools on the new bus and no register writes. Evidence stays with the custodian's private
station work.

- **Handoff and I2C6:** `access_grant=ready` at 46.05 s, `1100e000.i2c` bound with zero
  clock validation failures. Existing buses kept their numbers; I2C6 is `i2c-2`, with a
  `2-0068` client and no driver or log line for it.
- **Registers:** `0x10006218`, `0x10006240`, `0x10006244`, `0x10006290` and `0x10222274`
  match the reading at both 62.89 s and 637.39 s. `0x10006188` and `0x1000618c` changed
  between those two reads (`003D8408`/`003D82FF`, then `003D8208`/`003DA0FF`), so their
  bits outside the A72 mask are live, whatever they mean. A72 bits 7:6 stayed off.
- **Regression:** USB SSH, keyboard, display and audio passed, untainted, no Oops or
  warning by the custodian's filter. **GNSS was not tested**, because it is not in this
  image. `spectre_v2` and `spec_store_bypass` stayed `Not affected`.
- **Finding 1, `/init` delayed 44 s (cause confirmed).** `probe of
  11015000.dvfsp-handoff returned 0 after 45270453 usecs`, and `/init` ran only then. The
  owner saw a frozen console with a cursor. The decision table had no row for this, and
  the record had claimed the opposite. Fixed in 0446, which has not booted.
- **Finding 2, one Wi-Fi fault at the first join (not attributed).** Authenticated at
  101.61 s, then `join stopped: status=-110 first=0 submitted=0x800` at 102.36 s and a
  driver restart, rejoined at 107.69 s; `udhcpc` had exited, so `wifi-up.sh` was rerun, and
  ping passed 5/5 twice. One sample. The same failure form appears in
  [older Wi-Fi records](../2026-10-13-mt6797-wifi-native-delivery-probe/TX_AUTORATE_RESULT.md)
  with no A72 code. No mechanism connects it to these changes, but this boot does not
  exclude one, so the next boot counts first joins.

Bring-up attempt 1, boot `e1706072`, package `db7b42af...`, module `1e13d34d...`. The
owner was present, 75 C limit, USB power. One load, no retry. Evidence stays with the
custodian's private station work.

- **Came online:** `insmod=0` in about 60 ms, `online 0-9`, `CPU8 and CPU9 online`, with
  both CPUs booted as `0x410fd081`. This is the first run of this sequence beside live
  PMIC traffic, and no PMIC error appeared by the custodian's filter.
- **Six warnings:** `update_mitigation_state` at `proton-pack.c:52`, from the v2, v4 and
  BHB callbacks on each A72. Taint `W`. `spectre_v2` still read `Not affected`.
- **Then both stopped:** by 1102 s their `/proc/stat` had frozen, and timer counts stayed
  at 11 and 12. Pinned workers stayed `R` without running a round, so **no load ever ran
  on an A72**. RCU reported stalls on 8 and 9 from at most about 1086 s, `softirq=8/8`,
  and the NMI gave no backtrace. The nesting field read `/1/0x4000000000000000`, so RCU
  saw them as not idle.
- **A53s kept going:** SSH, Wi-Fi ping 2/2, SoC at most 41.9 C. The custodian stopped
  there, so audio, keyboard and PMIC repeats did not run. Their temperature monitor had
  also stopped at 1104 s through a script fault, though nothing was loading the A72s.
- **Reboot:** a clean reboot blocked over 280 s in `umount`, presumably on RCU.
  `reboot -f` at 1482 s worked, and Gemian came up by itself as boot `4252396b`, with an
  ext4 journal recovery on its root. No force-off was needed.

Second boot-only test, boot `e1706072`, image boot2 `01280137...`, package `db7b42af...`.
Module absent; no I2C tools, no writes.

- **0446 works:** `Run /init` at 1.293 s, against about 1.25 s on plain stations and 46 s
  before. The handoff probe took 126 ms; `access_grant=ready` at 0.90 s and I2C6 bound.
- **Wi-Fi:** one first join, clean, ping 5/5 twice. Finding 2 stays one fault in two boots,
  one join each, which is too few to say anything about its cause.
- **Registers:** the same five match. `0x10006188` and `0x1000618c` moved again within the
  boot, so the bits above the A72 mask are live; what they mean is still unknown, and
  the module does not use them. A72 bits 7:6 read off.
- **Regression:** USB SSH, keyboard and audio passed, untainted, no Oops or warning by the
  custodian's filter. The owner saw no lag at startup. **GNSS is still untested on this
  profile**, because it is not in the image.

Bring-up attempt 2, boot `04cc38ee`, image boot2 `38116570...`, package `932520bc...`,
module `1e13d34d...` verified on the device. The owner was present, 75 C limit, not
charging at 95%. One load, no retry. Evidence stays with the custodian's private station
work.

- **Before the load:** `Run /init` at 1.216 s, `spectre_v2` and `spec_store_bypass` read
  `Vulnerable`, no `proton-pack.c` line, taint 0. One first Wi-Fi join, clean. Finding 2
  stays one fault in three boots, one join each.
- **Came online:** `insmod=0` at 1535.20 s, `online 0-9`, taint 0, no warning. Both CPUs
  booted as `0x410fd081`. The module's firmware recheck and probe took 36 ms in all.
- **Load:** 60 of 60 rounds on each A72, 1565.47 to 1686.06 s, with no `WARNING` and no
  frozen 10 s sample. Each CPU accounted about 113 s user and 7 s system by the end of
  the load, against none in attempt 1. SoC at most 43.9 C from 30.5 C; battery at most
  24.2 C.
- **After the load:** timer interrupts 30545 and 30493 on CPU8 and CPU9, against 11 and 12
  in attempt 1. PMIC read rc=0 with no wrapper error line. Ping 3/3.
- **Idle:** by 2882.40 s, 1347 s online with no event, 1196 s of it after the load. Taint
  0, no warning, and no match for `rcu_preempt detected|self-detected|Sending NMI`. Each
  A72's `/proc/stat` sums to the full 1347 s, nearly all of the rest idle. Ping 5/5 at
  2396.93 s. **This was not pure idle:** at the owner's choice, another session removed and
  reloaded the audio modules at about 2016 s and played tones during it. The load had
  already ended, and no load ran on an A72 afterwards.
- **Registers with the A72s up:** `0x10006218=00010127`, `0x10006290=00000000`,
  `0x10222274=0000000D`, `0x10006240` and `0x10006244` `00010337`, unchanged from 1710 s to
  2397 s. Bits 7:6 now read on in both `0x10006188` (`003F80C8`, then `003FA0C8`) and
  `0x1000618c` (`003D80FF`, then `003D90FF`); the bits above the mask moved again.
  `00010127` also appears with CPU8 up in the
  [first-cycle run](../2026-08-02-gemian-a72-first-cycle-latch/results/runtime-first-natural-pair-20260802.txt),
  in the field that reads `00010132` with it off. That the field is this register is
  inferred from those values.
- **Regression:** USB SSH and the host's log stream held from before the load to the
  reboot. The owner: "keyboard fine", and the tone at 1779.41 s "Heard in both ears". Five
  more tones on the audio tests returned rc=0. The display was not asked about, and
  **GNSS is still untested on this profile**, because it is not in the image.
- **Reboot:** plain `reboot` after stopping the workload and unmounting data, with no `-f`.
  `EXT4 ... unmounting` logged, and Gemian came up as boot `30f405b2`, reachable about 20 s
  later, with no journal recovery line by the custodian's filter. One clean reboot.
- **Not covered:** A72 load together with audio or Wi-Fi traffic, soak, idle battery cost,
  suspend, and any down path. Frequency and voltage were not measured on this run.

Soak, boot `20e1429e`, image boot2 `38116570...`, package `932520bc...`, module
`1e13d34d...`, `soak.sh` `f3697965...`. The owner was present, on USB. One load, no retry.
Both phases ended with result 0, and no stop rule fired.

- **Came online:** `insmod=0` at 87.37 s, `online 0-9`, taint 0. One first Wi-Fi join, clean.
- **Results:** every hash correct. 777 rounds on each of CPU8 and CPU9 and 779 on CPU7, over
  25 min, or about 1.93 s for 64 MiB. Each A72 accounted about 1494 s of the 1500 s as busy.
- **Traffic:** three rounds, at 95, 1002 and 1595 s. Ping 5/5, a 4 MiB download over Wi-Fi and
  a tone, all succeeding each time. Restarts 0 at the end.
- **Temperature:** the SoC zone rose from 31.1 C to 45.5 C after a minute and 51.0 C after
  8 min, then stayed between about 51 and 52.5 C, sampled every 60 s, until the load ended.
  It fell to 38 C within a minute and 34.9 C by the end of idle. The hardware reset stayed
  armed at 117 C. This load kept three CPUs busy, not ten, so it is not a worst case.
- **Battery:** the status read `Discharging` under load while the owner's charge guard held
  charging off. Capacity read 85 to 89% under load and 92% after, tracking voltage (4.11 to
  4.19 V, then 4.26 V), so these readings do not give a power figure. The temperature read
  flipped between about 15.5 C and 25 C in both phases, as before on this gauge; no limit
  was near either value.
- **After, at 1915 s:** `online 0-9`, taint 0, no warning, stall or wrapper error line, PMIC
  read rc=0, no `wget` left. Registers as in attempt 2, except for the moving bits above the
  A72 mask (`0x10006188=003F84C8`, `0x1000618c=003D80FF`).
- **Regression:** the owner answered "Fine" for keyboard and display, and heard a tone at
  1970.20 s in both ears. **GNSS is still untested on this profile.**
- **Reboot:** plain `reboot` at 1989.56 s, with `EXT4 ... unmounting` logged. Gemian answered
  about 36 s later as boot `220a19fa`, with no journal recovery line by the custodian's
  filter. That is two clean reboots with the A72s up.
- **Finding 2 update:** first-join faults on this kernel family stand at 2 of 5 boots, by the
  custodian's count: `7dd24578` and `c09fb418`, the second with the A72 module not loaded and
  the first before it. So the module load is not the cause. Whether the profile's boot-time
  changes matter is still open, because no plain-station count is available to compare.

Cluster map, boot `5895e1f1`, image boot2 `d1a882db...`, package `976f9716...`, module
`1e13d34d...`. The owner was present. One load, no retry. `station-dt.sh` first refused this
tree, because the map moved a phandle it held as a literal; fixed in `ba2c097a` with
byte-identical output on the trees it already accepted.

- **Topology:** `cluster_cpus_list` read `0-3` and `4-7` before the load. After `insmod=0` at
  122.73 s, CPU8 and CPU9 read `8-9`, with the A53 lists unchanged. `package_cpus_list` read
  `0-9` on all ten.
- **Scheduler domains not read:** debugfs was already mounted, so the mount returned busy,
  and `sched/domains` was absent. By source, that directory exists only with
  `sched/verbose` set. So balancing inside a cluster first is still read from source, not
  seen.
- **Single-CPU rate, one at a time, 64 MiB, three runs each:** CPU0 about 2.55 s, CPU4 about
  1.81 s, CPU8 about 1.93 s. Relative to CPU4: CPU0 0.71, CPU8 0.94.
- **Load, 300 s:** result 0, all hashes correct, CPU7 164 rounds, CPU8 and CPU9 154. SoC 44.5
  to 48.4 C. Ping, download and tone succeeded. CPU7 took about 1.83 s a round here and about
  1.93 s over the 25 min soak; the A72s took about 1.95 s and 1.93 s. Not explained, and the
  images differ.
- **After:** `online 0-9`, taint 0, no warning, stall or wrapper error line, restarts 0, one
  clean first join, so finding 2 stands at 2 of 6 boots. Registers as in the soak, except the
  moving bits above the A72 mask (`0x1000618c=003D82FF`).
- **Regression and reboot:** the owner confirmed the keyboard and a tone. Plain `reboot`,
  Gemian about 32 s later as boot `1b08f05b`.

Step 1, boot `f50ee883`, image boot2 `a101d944...` (package `395047bd...` with the A72
tree), modules and tools verified on the device. The owner was present. One A72 load, no
retry.

- **Order held:** t0 passed with `online 0-7`. `insmod=0` at 120.9 s, `online 0-9`, taint 0,
  and `0x10220744` read `00070707` before and after, so CPU_ON did not change the word the
  clock driver keeps. Its t2 then bound with the A3 floors and PLL readings.
- **A72 clock, measured:** CPU8 750 MHz and CPU9 748 MHz, hashes equal to the A53
  reference. After the soak, both read 750 MHz. The first measurement of it; earlier values
  were read from registers.
- **Shared words the bring-up changed:** against A3's t2, `muxsel` `0x55` (`0x54`), `ckdiv`
  `0x8` (`0x0`) and TOPCKGEN `clk_misc_cfg_0` `0x01ff0000` (`0xffff0000`). The cpufreq session
  confirmed none of these is a field its driver reads or writes.
- **t3 stopped on a log line:** cpufreq-dt logs `failed to find data for cpu8` (and cpu9)
  when the core offers it the already-online A72s, and returns `-ENODEV`. The script
  matched `failed`. Everything else in t3 matched A3: policy0 CPU0-3, policy4 CPU4-7, L at
  1209 MHz, hashes equal, `faulted=0`. The run continued on the same boot after `57178716`
  excluded exactly that line and moved the LL measurement off CPU0, which read 843-874 MHz
  with Wi-Fi and the log reader on it while CPU3 read 897.
- **Scaling with ten online:** t6 passed: schedutil moved policy0 over 221-897 MHz and
  policy4 over 832-1209 MHz through idle, load and idle, with every hash correct on CPU0-7.
- **Load, 600 s under schedutil:** result 0, every hash correct, CPU7 311 rounds, CPU8 and
  CPU9 309. SoC at most 51.6 C. About 7700 PLL changes in all by the end, `faulted=0`, and
  `0x10220744` still `00070707`. Ping, download and tone ran.
- **After:** `online 0-9`, taint 0, no warning, Oops, stall or wrapper error line, Wi-Fi
  restarts 0 with one clean first join (finding 2 at 2 of 7). The keyboard worked. The tone
  was heard only after the custodian switched the speaker route on, so `soak.sh`'s tone
  result shows that playback ran, not that it was audible.
- **Power-off:** clean, with the data partition unmounted. A plain reboot now lands in
  Gemian on this device, so this replaced the reboot.

Step 2, boot `240ae705`, image boot2 `be1dbf5a...` (package `e006f1e2...` with the A72
tree), modules and tools verified on the device. The owner was present. cpufreq was
never loaded. Stopped in s2; the owner forced power off. No retry.

Registers below are `0x10006188 0x1000618c 0x10006218 0x10006240 0x10006244 0x10006290
0x10222274`.

- **s0:** `insmod=0` at 51.07 s, `online 0-9`, taint 0. Before: `003D8108 003D88FF
  00010132 00010332 00010332 00000002 00000000`; after: `003F84C8 003D80FF 00010127
  00010337 00010337 00000000 0000000D`.
- **s1 passed, three rounds:** CPU9 down and up each time, `psci: CPU9 killed (polled 0
  ms)` then `CPU9: Booted secondary processor`, `online` `0-8` then `0-9`, hashes equal,
  CPU9 at 748-750 MHz. With CPU9 down only `0x10006244` changed (`00010337` to `00010332`),
  besides the moving bits above the A72 mask; `0x10006290` stayed 0 and `0x10222274`
  stayed `0x0D`.
- **s2, both down:** both `echo 0` returned, `psci: CPU8 killed (polled 0 ms)`, `online 0-7`.
  The registers read `003D8008 003D88FF 00010132 00010332 00010332 00000002 00000000`, the
  same 10 s later: the pre-module state. MP2 reset is asserted again (`0x10006218` bit 0),
  the external buck isolation is back (`0x10006290=2`) and the MP2 DCM word is 0.
- **s2, CPU8 back:** `echo 1 > cpu8/online` at about 86 s never returned, with no `Booted`
  line. From 107 s RCU reported CPU4 stalled (`4-...0`, `ncpus=9`), and the NMI from CPU2 got
  no backtrace. The report repeated with the same grace period until about 400 s. Other CPUs
  kept running: Wi-Fi logged at 454.9 s, then USB SSH failed. No Oops, `WARNING` or panic,
  and the watchdog never fired, presumably because the CPUs still running kept it fed.

**Analysis (inferred, fits the registers and the log).** When the last A72 goes down, the
firmware takes the cluster back to its pre-module state, including the reset and the buck
isolation that the module cleared. So the vendor off path is complete: the firmware does
the inverse. What it doesn't do is redo the board side on the way back up. `CPU_ON` then
waits inside the firmware for a cluster that cannot power up, on the CPU that issued it.
That was most likely CPU4, which ran the shell's write; it stalled with interrupts masked
in EL3, out of reach of the NMI. Not read: BUCKB and the SRAM LDO after the teardown.

So any `CPU_ON` with no A72 online must be preceded by the module's board sequence again:
the same writes as at load, followed by the DCM write once the first A72 is up. Until a
patch does that, **at least one A72 must stay online**. The image on boot2 (`be1dbf5a`)
does not enforce this. A single-CPU firmware hang also does not trip the watchdog, so the
owner's force-off is the only recovery for it.

Step 2 attempt 2, boot `233a2ca2` (the untouched boot after attempt 1's force-off, A72
module first loaded at 1318 s), image boot2 `be1dbf5a...`, `mt6797-a72.ko` `58a0a98f...`
verified on the device. The owner was present. cpufreq was never loaded. Every stage
passed.

- **s0 and s1 as attempt 1:** `online 0-9`, taint 0, the same post-load registers; CPU9 down
  and back three times, hashes equal, 747-750 MHz.
- **s2, two cycles:** both down gave `online 0-7` and the pre-module registers, as in
  attempt 1. `echo 1 > cpu9/online` failed with `Device or resource busy` and left
  `online 0-7`. `echo 1 > cpu8/online` logged `cluster prepared again for CPU8`, then
  `CPU8: Booted secondary processor`, 1.5 ms later; the registers read the post-load
  values except `0x10006244`, with `0x10222274=0x0D`. CPU9 then came back. Hashes equal and
  747-750 MHz on both, each cycle. The DVFSP revalidation logged its sample before each
  re-preparation and passed.
- **s3, 300 s load:** result 0, every hash correct, CPU8 and CPU9 153 rounds, CPU7 164, peak
  46.3 C.
- **s4:** `online 0-9`, taint 0, no warning, Oops, stall, `not prepared` or `may not have
  shut down` line, no wrapper error. Wi-Fi restarts 0, one clean first join (finding 2 at 2
  of 8). The owner heard the tone with the speaker route on, and the keyboard worked. Clean
  poweroff.

So the A72s go down and come back on the station, including the whole cluster, when the
module redoes the board side first. One boot, two full cycles, by hand. BUCKB stayed on
throughout.

Step 3, boot `523f4681`, image boot2 `be1dbf5a...`, `mt6797-a72.ko` `58a0a98f...`,
`idle-cost.sh` `ac285cd0...`, all verified on the device. The owner was present and
unplugged USB. cpufreq unloaded, blanking off, the display lit, Wi-Fi modules loaded but
not joined, all unchanged through the run. Result 0, no stop.

| Phase | Samples | Mean current | SD | Mean voltage | Power | Coulomb count |
| --- | --- | --- | --- | --- | --- | --- |
| online | 48 | 412.2 mA | 20.0 mA | 3.935 V | 1.62 W | 344.5 mA |
| down | 48 | 385.7 mA | 17.4 mA | 3.922 V | 1.51 W | 328.2 mA |
| online2 | 48 | 422.4 mA | 15.7 mA | 3.897 V | 1.65 W | 350.0 mA |

- Each phase is 480 s after a 60 s settle, sampling `current_now` every 10 s; the coulomb
  column is the change in `charge_counter` over the phase. SoC 27.2-29.3 C throughout.
- The cluster went down and came back once inside the run, with `cluster prepared again
  for CPU8` logged, and `online` matched in every sample.
- After the replug: `online 0-9`, taint 0, the post-load registers, no fault line.

**Reading (inferred).** The two online phases differ by 10.2 mA, and both sit above down by
more: 26.5 and 36.7 mA, or about 110 and 133 mW by current times voltage. Some of the
online2 rise is the falling voltage at about constant power. The coulomb count gives a
smaller difference, 16 and 22 mA; it averages differently from `current_now`. So two idle
A72s cost roughly 100-130 mW against the cluster down, with BUCKB on in both, which this
does not count. For scale, the power record's
[blanked idle floor](../2026-11-06-gemini-power-management/README.md) was 111 mA, about
0.43 W, so leaving the A72s up idle would add roughly a quarter to it. One run, one unit,
at firmware's clocks and with the display on.

Package `eff98241...` (job `e1add137...-m1`, Buildbox-2) built and linked the module and
the Image with the earlier version of the options. It is an audit input, and superseded
for booting because the plain station no longer carries these options.

Package `e1eeb6a7...` (job `f33b84a6...-mt6797-a53-station-a72-m1`, Buildbox-2) is the
opt-in profile: Image.gz `42b794d6...`, the module, and
`mt6797-gemini-pda-station-a72.dtb`, with its checksums passing. A build authorizes no
boot.

## Analysis

**Why the A72s stopped (derived from source, fits every log above, and attempt 2 fits the
fix).** Only 0448 changed in the Image, and the warnings and the stop both went away, so the
fix is observed; the mechanism below is still read from source, not traced. This was a defect in 0424, and the design text above was wrong to say the
capability bits were all the A72s need:

1. After capabilities are final, `update_mitigation_state()` warns and refuses any change.
   That is the six warnings, and why `spectre_v2` stayed `Not affected`.
2. `spectre_bhb_enable_mitigation()` gives up only if Spectre-v2 reads vulnerable. It read
   unaffected, so an A72 went on and selected `EL1_VECTOR_BHB_LOOP`.
3. That vector's loop runs `mov x30, #max_bhb_k` then counts down to zero. The immediate is
   patched at boot, when only A53s had been seen, so it is 0. The count wraps, and the
   loop runs about 2^64 times with interrupts masked.
4. Kernel exceptions use other vector entries, so an A72 kept working until its first entry
   from userspace. That fits about a second of life, the not-idle RCU state, no
   interrupts, no NMI backtrace, and sshd dropping when it landed there.

The old stack avoided this because it recorded these states as vulnerable before
finalization, which this design dropped as unnecessary.
[0448](../../patches/proposals/0448-arm64-record-the-late-MT6797-A72s-as-vulnerable-at-b.patch)
does the same in three lines. The system then reports `Vulnerable` from boot, including
on the A53s, which are themselves unaffected. The kernel cannot report per-CPU here.

The bring-up sequence itself gave no sign of trouble. Attempt 2 is a first answer on
stability: two minutes of load and about twenty minutes online, on one boot and one unit.
It says nothing yet about hours of use, cold boots or load beside other traffic.

**What the A72s add at this clock (inferred).** They hashed at the same rate as CPU7, an A53.
That is not a sign of a fault. Earlier runs read B at 750 MHz and L at 1274 MHz, a ratio of
1.7, and an A72 doing more per clock could close that gap. At about 33 MiB/s this hash is
probably limited by the core rather than by memory. Neither clock was measured on this run,
and one integer workload says little about others. So today the A72s add two more CPUs of
about A53 speed for this work, and no faster one. A faster A72 needs clock and voltage
writes, which are outside this work and need their own protocol.

**What the clusters look like to the work (inferred).** CPU0's rate against CPU4's, 0.71, is
close to 897/1274 = 0.70, the clocks read on earlier runs. That fits two A53 clusters running
the same way at those clocks, though no clock was read here. All ten CPUs still count as equal
to the scheduler, so a heavy task on CPU0-3 runs about 30% slower than it could, and the map
does not change that. The
capacity binding, `Documentation/devicetree/bindings/cpu/cpu-capacity.txt`, takes
direct values when there is no cpufreq, so measured figures of about 727, 1024 and 960 could
express this. They rest on one integer workload, and would need replacing once cpufreq exists.

The project's [2026-10-03 review](../2026-10-03-project-review/README.md) parked
this work because it had consumed the most effort for the least usability, and
because it waited on measurement contracts. The change since then is the
station's own thermal protection and the owner's request. The old method tried to
prove each effect before the next, which is why it grew. The method here takes
those results as given and stops at what the cores need.

## Conclusion

All ten cores can run on the station kernel: the opt-in `mt6797-a53-station-a72` profile
brought CPU8 and CPU9 online from a module on two boots. They returned correct results for
25 min beside Wi-Fi and audio traffic, and the station rebooted cleanly. This is one unit,
loaded by hand, at firmware's B clock. It is not default integration: PWRAP concurrency,
runs of hours and idle cost stay open, all ten CPUs have not been loaded at once, GNSS has
not run beside it, and the whole system now reports
`Vulnerable` for Spectre-v2 and speculative store bypass.

## Follow-up: full support before loading by default

The owner's goal, 2026-11-07: support the A72s fully, then load them by default. Since the
last run, [A53 cpufreq](../2026-11-07-mt6797-a53-cpufreq/README.md) passed with the A72
module unloaded, and its patch 0643 keeps CPU8-9 out of cpufreq. In order, each step its
own boot request and owner decision, and each new register or regulator write listed
literally first:

1. **Ten cores beside A53 cpufreq, and the A72 clock.** Passed on one boot, see Step 1. The A72 bring-up is a one-way
   sequence at module load, and `clk-mt6797-mcusys` faults if sync DCM changes after its
   probe. So the load order is the A72 module first, then the clock driver, then
   cpufreq-dt, and the clock driver stays the only MCUMIXED writer in Linux. Settled with
   the cpufreq session before any request. The same run measures CPU8's clock with that
   experiment's `cpu-mhz` tool; 750 MHz has only been read, never measured. No new write.
2. **Down and up.** Passed on one boot with 0645, which prepares the cluster again (see Step 2, attempt 2); without it, the way back hung. CPU9 down and back is proven on isolated candidates; both A72s down,
   and the cluster power after it, never ran on mainline. Needed for thermal emergencies,
   and so CPU_ON's firmware path (which programs the B PLL) can be coordinated with the
   clock driver. First CPU9, then both with the rail left on.
3. **Idle cost.** Measured: about 100-130 mW for two idle A72s against the cluster down (see Step 3). On battery, A72s online against offline on one image, using step 2.
   The fuel gauge reads 0 on USB, so this needs unplugged runs.
4. **A72 cpufreq.** First frequency only, at the 1.0 V the preloader left, within the
   vendor's points for that voltage, through the secure BigiDVFS interface firmware owns
   for the B PLL. Then voltage through a writable DA9214 BUCKB provider and the SRAM LDO,
   each with its own write list. Built as 0701-0706, not run: see "Steps 4 to 9".
5. **Cooling on the A72s.** Follows from step 4 as cpufreq cooling on the passive trip.
   Until then the A72s have only the 117 C hardware reset, and step 1's loads stay short.
   Built in 0705 (step-wise, 58 C) and 0706 (power allocator, 75 C), not run.
6. **Capacity and energy model.** `capacity-dmips-mhz` scales by each CPU's clock, and the
   A72s have none, so capacity waits for step 4 (or a fixed clock on the A72 nodes). The
   energy model needs measured power per point, using step 3's method. Built: capacity
   645/1024 in 0705, and in 0706 a coefficient fitted to the vendor's table until measured.
7. **Long soak under heat,** all ten loaded, with cooling.
8. **Suspend and resume.** The station suspends with s2idle only, so the A72s stay online
   in WFI and no hotplug is needed. One s2idle cycle with them online, then several.
9. **Loading at init,** in step 1's order, once the above pass.

Open beside these: PWRAP concurrency during the bring-up window, the system reporting
`Vulnerable` for Spectre-v2, and Wi-Fi finding 2 (2 of 6 first joins).
