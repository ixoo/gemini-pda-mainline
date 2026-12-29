# Roadmap

Deliver full Gemini PDA support through maintained upstream Linux interfaces,
with ordinary distribution updates and an independently bootable recovery path.
A capability is complete when its host support is in a released upstream kernel
and passes a named regression protocol. A build is not hardware support, and an
experiment result is not released support.

This file states the order of work and nothing else. The
[support matrix](HARDWARE_SUPPORT.md) owns runtime claims, the
[experiments index](https://github.com/ixoo/gemini-pda-experiments/blob/main/README.md) owns chronology and exact
candidates, and [`docs/hardware/`](hardware/README.md) owns durable facts. Keep
this file under 200 lines; move anything else to an experiment record.

The order below dates from 2026-11-04 and its state from 2026-12-13. The owner can reorder
it, and any step named as an owner decision waits for one. The
[2026-10-05 consolidation](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-10-05-repository-consolidation/README.md)
keeps the [earlier roadmap](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-10-05-repository-consolidation/ROADMAP_2026-10-04.md).

## Where we stand (2026-12-13)

- **Working method.** The station's kernel runs from `boot2`, written from the running
  system with full readback, then a power-off and the owner's selection. Since late
  November it hands over to a persistent [Arch Linux ARM root](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-11-06-gemini-arch-root/README.md)
  on microSD (card-32), which is the daily system. New drivers still iterate as modules.
- **What works** is in the [README's status](../README.md#current-status), and each
  part's limits in [the matrix](HARDWARE_SUPPORT.md).
- **Power.** Deep suspend through the vendor's SPM program is the daily suspend, at about
  47 mA at best and 49.5 mA on image 159, which switches the parked A72s' supply off. A CPU0 idle state below
  WFI (SODI) is on again since 2026-12-12:
  suspends after SODI hung 5 times of 10 with CPU0 kept powered, and returned 14 of 14 times
  with it powered down, now the default
  ([deep-suspend record](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-11-30-mt6797-deep-suspend-daily/README.md)). The A72s run
  only in the performance profile on the charger, since power losses on battery boots of image 138.
- **Release.** [v1](RELEASE_READINESS.md), declared on 2026-11-04, is a RAM root from before
  suspend and cpufreq. No one else can install or build it yet, and its profile has fallen
  behind the station's.
- **Not started.** Upstream submission.

## Current order of work

<a id="current-plan-2026-10-03-review"></a>
Each boot is a reviewed experiment with its own validated candidate, finite
budgets and stop conditions under the [safety rules](SAFETY.md).

### 1. After v1

v1 (2026-11-04) is a RAM root; the daily system is now the [Arch Linux ARM root](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-11-06-gemini-arch-root/README.md)
on microSD, and the [second release](RELEASE_2_PLAN.md) packages it for others: an installer that runs from
Gemian, a pacman repository and a public boot image. Next come a run on the author's Gemini with a spare card,
then one by somebody else on another unit.

### 2. Power

Suspend, cpuidle and cpufreq decide battery life and heat, and each now runs on the card.
What is left, in order:

- **The hang after SODI.** Not seen since suspends power CPU0 down (14 of 14 returned). Watch
  daily use with SODI unmasked, and mask it again on the first hang
  ([deep-suspend record](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-11-30-mt6797-deep-suspend-daily/README.md)).
- **The suspended draw.** About 47 mA asleep against 41-45 mA on the stripped D3
  configuration. Holding the A53 rail at its floor saves only 1 mA; the rest of the gap is not traced to a driver yet.
  Gemian, on the same Gemini, draws 38 mA with its connectivity and modem domains still on
  ([side by side](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-11-30-mt6797-deep-suspend-daily/README.md#gemian-and-this-system-side-by-side-2026-12-14)).
  Its sleep program runs two handlers ours doesn't
  ([comparison](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-11-30-mt6797-deep-suspend-daily/README.md#how-deep-each-sleep-program-gets-2026-12-16-gemian-31841-against-boot-ad53d8d4)),
  but neither is the gap. Switching the NFC clock buffer off too saved nothing
  ([flag 20](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-11-30-mt6797-deep-suspend-daily/README.md#flag-20-set-2026-12-16-boot-df2b4336)).
  The DDREN one is a shallower path, which ours skips by putting DRAM in self-refresh through APSRC
  ([why](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-11-30-mt6797-deep-suspend-daily/README.md#why-ddren-never-runs-2026-12-17)).
- **Wi-Fi after a battery-timer wake**, which did not rejoin on image 144. With the driver and
  start-up fixes it rejoined 7 of 7 times on image 155; watch daily use.
- **The A72s**: in use in the performance profile on the charger; asleep the station draws 49.5 mA with their supply
  off (image 159), against 62 to 67 mA before. Next: a whole night's draw
  ([all-cores record](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-11-01-mt6797-all-cores/README.md)).
- [Power accounting](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-11-01-gemini-power-accounting/README.md) remains a
  design proposal only.

### 3. Small device checks already written down

None needs new design. They go with the next convenient boot.
- [LEDs](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-11-04-gemini-aw9120-leds/README.md#follow-up): step 9 and two
  open questions.
- [Bluetooth T15](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-11-02-gemini-bluetooth/README.md#t15-prepared-where-the-signal-goes-on-a-walk):
  where the signal goes on a walk, with the owner's phone as the control.
- [Keys](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-11-03-gemini-pmic-keys/README.md#analysis): whether Esc reaches the
  console as a key.
- [Display](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-11-02-gemini-native-display/README.md#after-the-review-fixes):
  the lid on the current image, a bind behind a closed lid, and the battery run.

### 4. Each subsystem's next step

In no fixed order. Each record owns the detail.

| Subsystem | Next, from its record |
| --- | --- |
| [A72](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-11-01-mt6797-all-cores/README.md#follow-up-full-support-before-loading-by-default) | On in the performance profile on the charger, parked under hot loads of three tasks or more; never on battery |
| [GPU](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-11-02-mali-t880-first-job/README.md#follow-up) | A cap under real heat; VGPU and the LDOs off at idle; clocks above 520 MHz are a separate decision |
| [Display](hardware/display-panel.md) | Linux's own panel init; the [review items](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-11-02-gemini-native-display/README.md#what-stands-before-upstream) |
| [Camera](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-11-04-gemini-camera-receiver/README.md#what-this-does-not-show) | A call on battery; the GPU timeouts seen in a call; colour in other lights; suspend while streaming; an SMI driver; M4U in place of the bypass; ruling out stray writes |
| [Audio](hardware/mt6351-accdet.md) | Headset classification and buttons; the earpiece; other rates |
| [Touch](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-11-02-gemini-touchscreen-module/README.md#follow-up) | Positions on screen, a panel power cycle, suspend |
| [Sensors](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-10-06-gemini-i2c1-sensors/README.md#limitations) | The IMU's interrupt, buffered capture, suspend |
| [Bluetooth](hardware/mt6797-bluetooth.md#open-questions) | Range first; voice works with one headset, so longer calls and other headsets next |
| [GNSS](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-11-10-gemini-gnss-daemon/README.md) | A position is reached; why the receiver sometimes goes silent is open |
| [Charging](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-11-02-gemini-kernel-charge-guard/README.md) | A real charge reaching the limit; charge flow after a resume |
| [microSD](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-11-05-gemini-microsd/README.md#follow-up) | Works on the station at UHS SDR104 with exFAT, hotplug and at boot; eMMC at HS400 (one boot; writes and repeat boots open); suspend |
| USB host and role switching | Right-port host works with modules loaded by hand (full and high speed, PIO). Left-port host failed its first test: the boost gave no VBUS and switching back to device needed a replug. DMA, loading at boot and detach handling open. [Hardware page](hardware/usb-c.md), [record](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-11-05-gemini-usb-c/README.md) |
| [Modem](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-12-25-pdalinux-4g-enduser/README.md) | 4G data on one Gemini 4G with Linux 7.3.8. A first boot of v2.6.0 (Linux 7.4) on a Gemini 4G; a Wi-Fi-only unit with the driver; bindings for its device tree nodes; deep sleep with the modem on |

### 5. Upstream

Owner action throughout: real authorship, a truthful DCO and the choice of targets.

- [The series as it stands](RELEASE_READINESS.md#code-quality) can't be reviewed. The proposed
  cut is a release profile first, then deleting what's off, then about 60-80 patches by area,
  SoC foundation first and A72 last.
- Small topics already prepared: the [MT6797 infracfg reset](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-09-05-mt6797-infracfg-upstream-preparation/README.md),
  the [BQ25890 IRQ preflight](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-09-12-bq25890-irq-preflight/README.md), the
  [MT6397 RTC wake errors](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-09-08-mt6397-rtc-irq-fix/README.md) and the
  [TOPRGU restart](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-09-06-mt6797-toprgu-minimal-restart/UPSTREAM_READINESS.md).
  Check the kernel's current rules on assisted contributions first.
- Refresh against mainline `b3b75d4f18c4`, 2026-12-11: infracfg, RTC and BQ25890 apply
  cleanly and none has been merged. TOPRGU still has no current-base patch. The rules on
  assisted contributions are in the [RTC record](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-09-08-mt6397-rtc-irq-fix/README.md#the-kernels-rules-on-assisted-contributions),
  and each record's refresh section lists the owner's steps.
- [Review findings](RELEASE_READINESS.md#upstream-blockers-from-the-patch-review) to resolve
  in each topic.

## Phase B: usable Wi-Fi

The ordered path from the station's Wi-Fi to daily use by any owner is the
[daily-use plan](WIFI_DAILY_USE_PLAN.md). Phases 1 and 2 passed and phase 3 is part done;
phase 5's interrupt holdoff (0872) and firmware-left-running unload (0876) are on the card. What remains is 2.4 GHz transmit, security modes beyond WPA2-PSK, rekey, the idle disconnect
and `ip link down`. 802.11 power save is on by default.

## Rules of the road

- One question per boot is not the default. A candidate carries a
  runner-driven, re-triggerable executor; a new kernel is for new code.
- New drivers start as `=m` and load by hand until proven. Boot-time protections stay
  built in. Batch changes that need a new image.
- Diagnostics live in named profiles, default off, and leave the manifest when
  their experiment is consumed. Profiles are retired, not accumulated.
- Every new patch has a human author who can certify it, or it is marked
  experiment-only. `check-repository` rejects new synthetic sign-offs.
- Every experiment directory has a README, and new records state a
  controlled status. The [index](https://github.com/ixoo/gemini-pda-experiments/blob/main/README.md) is generated and
  checked by `check-repository`.
- Before a boot, state its hypothesis, unique observation and decision
  branches. Do not repeat identical artifacts.

## Parked

DA9214 beyond the read-only contract. Receive-path firmware RAM sampling
(proposal 0085). Wi-Fi DMA and transmit aggregation. Loader and preloader replacement.

## Gates

<a id="a53-development-system-release-gate"></a>
- **A53 development-system release.** Ten attributable cold boots per the
  [cold-boot protocol](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-09-09-standard-kernel-package/A53_COLD_BOOT_PROTOCOL.md):
  CPU0–7, console and log capture, keyboard, authenticated USB, CPU8/9 offline.
  Not a daily-driver, storage-reliability or thermal claim. Not yet run.
<a id="upstream-delivery-gate"></a>
- **Upstream delivery.** Real author, truthful DCO, focused compile and schema
  checks, the right maintainer tree and binding review.
- **Device safety.** `boot2` only, verified live identity, full readback,
  clean shutdown, owner physical selection; see [safety](SAFETY.md).

## Milestones

The right-hand column is how far each has got, read from the matrix. It isn't an acceptance.

| Milestone | Acceptance outcome | Furthest along |
| --- | --- | --- |
| M0: lab | Tested recovery, exact provenance, enforced safe tooling, automated checks | In daily use |
| M1: boot | Ten attributable cold boots; RAM, topology, timers, interrupts, PSCI, watchdog checked; loader mutations documented | Cold boots not run |
| M2: headless system | Safe PMIC, RTC, restart, power-off; bounded storage; USB administration; Wi-Fi association and traffic; charger telemetry | Each shown on one unit |
| M3: input and ports | Keyboard incl. wake and LEDs; lid; microSD hotplug; both USB ports and roles | Keyboard with wake, lid, LEDs, microSD hotplug; USB host on the right port only |
| M4: local interaction | Native DRM, panel, backlight, repeated modesets, calibrated multitouch | A Wayland desktop on Panfrost with touch at boot; panel adopted from the loader |
| M5: power | Validated OPP transitions, thermal trips and cooling, charging protection, suspend and wake | A53 DVFS, charge guard, armed trips and deep suspend in daily use; SODI on since 2026-12-12, under watch; A72s on the charger only |
| M6: peripherals | GPU, audio, Bluetooth, GNSS, FM and sensors through upstream interfaces; explicit firmware boundaries | All local; FM plays, stereo by the owner's ear; GPS position in the browser |
| M7: distribution | Released host support, standard artifacts, maintained loader path, distro packaging, tested updates | Arch Linux ARM root with this project's packages and one full upgrade, on one unit |
| Full variant coverage | Cellular and cameras on equipped variants, or explicit feasibility and rights blockers | Front camera from modules; 4G data on one Gemini 4G |

Issue seeds #1–#30 on GitHub, untouched since July, were closed on 2026-10-05
in favour of this file; their links stay stable.

## Historical anchors

Older records link to sections of the pre-consolidation roadmap. Their content
is in the [historical roadmap](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-10-05-repository-consolidation/ROADMAP_2026-10-04.md)
under the same headings.
<a id="parallel-work-that-does-not-block-the-a72-sequence"></a>
<a id="parallel-delivery"></a>
<a id="owner-away-progress"></a>
<a id="after-wi-fi-remaining-driver-gaps"></a>
<a id="shared-dependencies"></a>
<a id="ordered-gaps"></a>
<a id="ordered-gates"></a>
<a id="0-repair-the-profile-series-invariant"></a>
<a id="2-implement-and-validate-an-isolated-profile"></a>
<a id="6-prove-one-bounded-writable-operation"></a>
<a id="7-bring-up-cpu8"></a>
<a id="8-validate-cpu9-and-the-complete-cluster"></a>
