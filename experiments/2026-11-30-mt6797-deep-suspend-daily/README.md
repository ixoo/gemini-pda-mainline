# Experiment: deep SPM suspend as the station's daily suspend on MT6797

## Record

| Field | Value |
| --- | --- |
| ID | `2026-11-30-mt6797-deep-suspend-daily` |
| Status | `running`: deep SPM suspend is the station's daily suspend since gemini-base 75 (2026-12-07); overnight on image 143 about 60 mA average (8.28 h asleep, 49 re-sleeps); about 54 mA in 600 s windows whatever the loaded driver groups, gap to D3's 41-45 mA not traced; idle suspends after SODI residency returned 0 of 3, then 1 of 2 in a watchdog-kept console capture, so `gemini-sodi` is masked; 0879's CPU0 timer backstop: 4 of 4 idle suspends after SODI returned on image 145 but the backstop never fired, so recovery is unproven; a timer wake now idles back to sleep with Noctalia 5.7.0-1.1 |
| Subsystem | System suspend, SPM `mem` program, `mt6797-spm-sleep` module, s2idle, systemd sleep |
| Device variant | Named Gemini PDA development unit, mainline station on boot2, card-32 Arch root |
| Date(s) | 2026-11-30 to 2026-12-10 |
| Investigator(s) | Julien Etienne; Claude (analysis); device runs by the custodian session |
| Tracking issue | none; [roadmap](../../docs/ROADMAP.md) section 2, Power |

## Question or hypothesis

Can the vendor's SPM `mem` suspend program (Route A, S1 in the
[cpuidle record](../2026-11-07-mt6797-cpuidle/README.md#s1-implementation-2026-11-08))
serve as the station's unattended daily suspend, how much does it draw over
a night, and does it coexist with the SODI idle state?

This record was split out of the cpuidle record on 2026-12-10; the
observations below were moved unchanged. In them, "above" refers to the
cpuidle record (S1, D3) and to the "Suspend stall" entry, now in the
[SODI record](../2026-11-13-mt6797-sodi-idle/README.md#daily-use-the-path-its-risks-and-a-soak-proposed-2026-11-24).

## Summary

- **s2idle never froze the tick.** The 2026-11-24 "suspend stall" was a
  journald read-time artefact; the real defect is that s2idle never
  suspended timekeeping, because CPUs 1-7 have no cpuidle driver and
  CPU0's states had no `->enter_s2idle`.
- **Deep SPM suspend is the daily suspend.** 0873 re-sleeps after a PCM
  timer period with no wakeup pending; gemini-base 75 (2026-12-07) makes
  `deep` the default. The first real sleeps measured on the station
  followed, with USB, Wi-Fi, Bluetooth and CPUs 0-7 back.
- **Draw.** Overnight on image 143: about 60 mA average over 8.28 h with
  49 timer re-sleeps. Five 600 s windows on 2026-12-09: about 54 mA,
  unchanged within about ±1 mA by `pmic_modes` or unloading the camera,
  sensor, touch, haptic, LED, decoder, Bluetooth and FM groups. The gap to
  D3's 41-45 mA is not traced; the display, GPU and audio drivers and D3's
  other differences are untested.
- **SODI then deep suspend hangs.** Idle suspends after SODI residency
  returned 0 of 3, then 1 of 2 in a console capture; every suspend without
  SODI residency returned. The hang
  lies between the CPU step and the resume (a watchdog-kept console
  record). `gemini-sodi` is masked on the station.
- **0879's CPU0 timer backstop (image 145):** 4 of 4 idle suspends after
  8,946 SODI entries returned on the PCM timer, and the backstop never
  fired, so it is shown to leave normal suspends alone but not to recover
  a hang.
- **A timer wake goes back to sleep** since Noctalia 5.7.0-1.1 re-arms its
  idle behaviours on resume
  ([arch-root record](../2026-11-06-gemini-arch-root/README.md#the-roots-first-full-upgrade-and-noctalia-570-noctalia-570-11-owner-2026-12-09)).

## Observations

**The suspend stall was a log artifact; s2idle never froze (custodian,
image 140, boot `66234876`, 2026-11-30 and 2026-12-07).** This withdraws
the "Suspend stall" entry and its correction above (2026-11-24).

- **Observation.** Every stall figure came from journal timestamps
  (`journalctl -o short-monotonic` or wall time). journald stamps a
  kernel line when it reads it, and it read the sync line only after the
  wake. The kernel's own timestamps (`dmesg`, `_SOURCE_MONOTONIC_TIMESTAMP`)
  show the sync finishing 0.12 s after "PM: suspend entry" on 2026-11-30
  (journal: 46 min) and 0.04 s after it on 2026-12-07 (journal: 3 min).
  An ftrace of that suspend (`workqueue:*`, `sched:*`, `timer:*`, `ipi:*`)
  shows `pm_fs_sync_work_fn` queued, its kworker woken on CPU4 by IPI and
  run within 50 µs.
- **SODI.** The 2026-11-30 suspend was on a cold boot whose SODI usage
  stayed 0, so the boot-with-SODI-never-entered check is done; there was
  no stall to discriminate.
- **The real defect.** After every suspend, `CLOCK_BOOTTIME` minus
  `CLOCK_MONOTONIC` stayed 0.0 s, and no `timekeeping_freeze` trace event
  fired, so timekeeping was never suspended. The station sat in the
  s2idle loop with ticks running until the lid or a key woke it; it slept
  in the sense of user space being frozen, not in power. This held with
  CPUs 0-7 online (2026-11-30, 2026-12-07) and with CPU0 alone
  (2026-12-07, 30 min, 1191 `arch_timer` interrupts).
- **Why, from the 7.1 source.** `tick_freeze()` suspends timekeeping only
  when every online CPU has entered it (`kernel/time/tick-common.c:519-541`).
  It is called from `enter_s2idle_proper()`, which runs only for a state
  with an `->enter_s2idle` callback (`drivers/cpuidle/cpuidle.c:100`,
  `:166`). CPUs 1-7 have no cpuidle driver and take `default_idle_call()`
  (`kernel/sched/idle.c:196-199`), and neither of CPU0's states in
  `mt6797-spm-sleep` has `->enter_s2idle`.
- **Consequences.** gemini-base 73's pre hook (bring CPUs back) fixed
  nothing and can be dropped. "Suspend saves little" on the trip card is
  this defect. Also measured: radio power-off alone with a 1 s logger kept every
  timer on schedule for 305 s (2026-12-07), which only showed the radios
  are not involved.
- **Ways forward, not decided.** The SPM `mem` suspend (`deep`, S1 above;
  about 41-45 mA on D3, with the USB, thermal and charger-wake fixes
  0681, 0683, 0685 and 0686 in the series) is the measured low-power path;
  its PCM wake timer (`timer_sec`, 1-600 s) wakes it at least every 10 min,
  so systemd needs a re-suspend after a timer wake with the lid closed.
  Or give s2idle a frozen tick: an `->enter_s2idle` on the WFI state
  and a WFI-only cpuidle device for CPUs 1-7.

Raw traces private (`artifacts/card-32/66234876/`).

**Deep SPM suspend as the station's suspend (custodian, 2026-12-07).**
Owner's choice after the correction above: the SPM `mem` path, with s2idle
fixed as a fallback.

- **0873** (module): when only the PCM timer ends a `mem` period (`r12`
  `0x1`) and no wakeup is pending, `spm_enter()` runs the program again
  before any device resumes (`timer_resleep`, default on). **0874**
  (module): the WFI state gets `->enter_s2idle`, so s2idle can freeze the
  tick with CPU0 alone. Both compile with W=1 and no warning; checkpatch
  reports only the missing sign-off.
- **Image 141** (boot2 `3f70c5d2…`): image 140 with only
  `mt6797-spm-sleep.ko` changed (`46112b33…` to `da60ba74…`), from Buildbox
  package `6af43a25…` at `6a71b1150`, whose `Image.gz` matches image 140's.
  The module cannot be swapped live (its cpuidle owner reference), and
  `/usr/lib/modules` is filled from the boot image, hence an image. Written
  by `flash-boot2` from the station, verified by full readback.
- **Deep on image 140** (boot `66234876`, runtime `MemorySleepMode=deep`,
  `timer_sec=600`): one lid close of about 3 minutes entered `deep`,
  returned on the lid (`r12=0x40`), and BOOTTIME moved 190 s ahead of
  MONOTONIC: the first real sleep measured on this station. USB answered
  at the replug (the November defect stays fixed), Wi-Fi rejoined,
  Bluetooth came back.
- **0873 on image 141** (boot `15fab5b5`, `timer_sec=60`): one lid close of
  about 5.5 minutes: `wake: after 5 timer periods slept again`, then one
  resume on the lid, BOOTTIME 335 s ahead of MONOTONIC, Wi-Fi, Bluetooth
  and CPUs 0-7 back, taint 0.
- **Not measured:** the draw (the cable was back before the counter was
  read; D3's 41-45 mA stands), 0874's s2idle freeze, a long or
  overnight deep suspend, and the Wi-Fi `-110` at the sleep hook.
- **gemini-base 75 installed** (`28433900…`, from `6a5ed7df`, image 141,
  boot `15fab5b5`): with nothing set by hand, one lid close of about
  11 minutes entered `deep`, slept again after 1 timer period (600 s),
  resumed once on the lid; BOOTTIME gained another 671 s on MONOTONIC;
  Wi-Fi, Bluetooth and CPUs 0-7 back, taint 0. Deep suspend is the
  station's daily suspend.
- **Overnight deep suspend on image 143** (boot `56315b76`, gemini-base
  76, cable out, `timer_sec=600`, `timer_resleep` on, the consys default
  that leaves the WLAN firmware running at unload): one lid close from
  02:48 to 11:06 UTC on 2026-12-08. `wake: after 49 timer periods slept
  again`, then one resume on the lid (`r12=0x40`); BOOTTIME gained
  29,797 s on MONOTONIC (8.28 h asleep of 8.29 h), `suspend_stats` 2
  passed, 0 failed. The fuel gauge `charge_now` fell 500,410 µAh
  (`charge_counter` the same), capacity 98 % to 84 %: **about 60 mA
  average** over the night. Not like for like with D3's 41-45 mA: D3 had
  the radios unloaded, CPUs 1-7 offline and windows of 60-300 s; image 143
  suspends with 68 modules loaded (display, GPU, camera, touch, sensors,
  Bluetooth, audio) and `pmic_modes` off. The skipped WLAN stop is not the
  cause: the CONSYS unload switches VCN33-WIFI, CONN, VCN28 and VCN18 off on
  every path (read in source). Which loaded driver costs the difference is
  not measured.
- **Draw by driver group on image 143** (boot `94113c70`, 2026-12-09,
  owner-approved, cable out, lid open, idle inhibited): five deep suspends
  started over Wi-Fi, each woken by the PCM timer after 600 s
  (`timer_resleep` off). A script on the station read the fuel gauge just
  before `systemctl suspend` and as soon as BOOTTIME moved, so each window
  holds about 4 s awake (604 s wall, 600.4 s asleep).

  | Run | Change | Δcharge (µAh) / wall (s) | Average |
  | --- | --- | --- | --- |
  | R0 | none (68 modules) | 9,129 / 605 | 54.3 mA |
  | R1 | `pmic_modes=Y` | 9,112 / 604 | 54.3 mA |
  | R2 | camera, sensors, touch, haptic, LED, decoder unloaded | 8,920 / 604 | 53.2 mA |
  | R3 | R2 plus Bluetooth, FM and `rfcomm` unloaded | 9,039 / 604 | 53.9 mA |
  | R4 | all reloaded | 9,050 / 604 | 53.9 mA |

  Every run resumed with no error; the unloads and reloads logged nothing.
  Analysis: none of these groups, and not the PMIC sleep modes, explains
  the gap to D3's 41-45 mA; the spread is within about ±1 mA. The
  overnight 60 mA is about 6 mA above these windows, which may be the 49
  timer wakes (not measured separately). Still untested: the display, GPU
  and audio drivers (held by the session), and D3's other differences
  (CPUs 1-7 offline before suspend, the hand-staged vendor program).
- **A hang after the draw test** (boot `94113c70`, image 143): the idle
  auto-suspend that followed, 8 min after `cpus-dark` (screen off, CPUs
  1-7 offline, SODI enabled), began a deep suspend at 2,432 s and never
  returned; the journal ends at `PM: suspend entry`. Found about 20 h
  later at 25 % (95 % before): about 120 mA average, so it hung partway
  and then drew more. No pstore record. The WLAN stop was skipped, so no
  HIF register write preceded this hang.
- **0878 on the station** (image 144, boot2 `26496364…`, boot `7299efc7`,
  2026-12-09, owner-approved): image 143 with only `mt6797-spm-sleep.ko`
  changed (`953fbf60…`). With `reserve_pct=99` and `timer_sec=60` the
  driver logged `suspend: battery wake after 60 s`, the PCM timer woke it
  (`r12=0x1`) and the station woke fully, as designed. The next idle
  auto-suspend (screen off and `cpus-dark` 8 min earlier) hung; neither
  the lid nor the power key woke it.
- **Which part of the idle path** (boots `9e520f02` and `1f882f0d`, cable
  out, every suspend woken by the 60 s battery period):

  | Before the deep suspend | Suspends | Came back |
  | --- | --- | --- |
  | Screen on, CPUs 0-7 online | 2 | 2 |
  | Screen on, CPUs 1-7 offline, SODI disabled | 3 | 3 |
  | Screen on, CPUs 1-7 offline, SODI enabled, 300 s idle (SODI entered 0 times) | 3 | 3 |
  | Natural idle: screen off, `cpus-dark`, SODI enabled, 8 min, idle suspend | 1 | 0 |
  | Natural idle as above with SODI disabled (`gemini-sodi` stopped) | 1 | 1 |

  With the 94113c70 and 7299efc7 hangs, idle suspends after SODI
  residency stand at 0 of 3; every suspend without SODI residency
  returned (9 of 9 here, plus the draw test's 7 and the overnight lid
  suspend). Analysis: the hang follows time in the SODI idle state before
  a deep suspend; CPU hotplug and the panel being off are cleared by the
  rows above. The single no-SODI natural idle is one run. Owner decision
  (2026-12-09): `gemini-sodi` is masked on the station until the SODI to
  deep-suspend handoff is fixed.
- **Where the hang stops** (boot `40530f56`, image 144, 2026-12-09,
  owner-approved, cable out, natural idle, SODI enabled, 15 s battery
  period). For this boot the TOPRGU watchdog was released from Linux by a
  magic close and a temporary `systemd-sleep` hook armed it for 31 s
  before each suspend and disarmed it after, with `console_suspend` off and
  console log level 8, so a hang ends in a warm reset that keeps the
  ramoops console record. A self-test first confirmed that a watchdog reset
  keeps the record (read back through Gemian). Round 1: SODI entered 2,081
  times, then the idle suspend returned on its timer. Round 2: the idle
  suspend hung and the watchdog reset the station. The record ends at
  `Disabling non-boot CPUs ...` with CPUs 1-7 already offline from
  `cpus-dark`; every device had suspended and the driver had logged its 15 s
  battery period. In a returning suspend nothing is printed between that
  line and `Enabling non-boot CPUs ...`. Analysis: the hang lies between
  the CPU step and the resume, that is in `syscore_suspend`, the program
  run in `spm_enter` or `syscore_resume`; the most likely reading is that
  the deep program did not return after SODI residency, since the suspend
  scenario, unlike a SODI period, has no CPU0 timer backstop. Not yet
  shown which. The hook was removed and `gemini-sodi` masked again
  afterwards.
- **A timer wake stays awake** (same boot): after round 1's timer wake the
  session lit the screen and its idle behaviours did not fire again, so
  the station stayed awake with the screen on until a key press. With 0878
  a battery-period wake on its own therefore does not lead back to a
  suspend.
- **0879 on the station** (image 145, boot2 `a3aa6824…`, image 144 with
  only `mt6797-spm-sleep.ko` changed to `e5e70edb…`; boot `ab49b33c`,
  2026-12-09, owner-approved, cable out). Same setup as the capture above
  (SODI enabled through sysfs for this boot, 15 s battery period, watchdog
  hook, console kept): four natural-idle rounds, 8,946 SODI entries in all,
  and four idle suspends, each returned by the PCM timer (`returned=1
  backstop=0 r12=0x1`). The backstop never fired and nothing hung. With
  the two hangs in four earlier idle suspends, this does not yet show
  whether 0879 recovers a hang; it shows the backstop leaves normal
  suspends alone. SODI disabled and the hook removed afterwards;
  `gemini-sodi` stays masked.

**The RTC alarm as a deep-suspend wake (2026-12-10 to 11).** On image 148 (boot
`135084ab`, cable out) a 40 s RTC alarm fell about 37 s into a deep suspend that
ran 310 s (`timer_out` `0x009b11e9`) and ended on a key (`r12=0x40`, `raw=0x40`):
the alarm did not wake the SPM [O]. The PCM-timer battery wake was not involved:
it programs the SPM timer, not the RTC. On boot `c5534ac6` (cable in, owner away)
two attempts were refused before sleeping, first by CONSYS (`-16`, Wi-Fi on, from
a direct `echo mem`) and then by `bq25890_suspend` (`-16`, cable in); the station
came back each time with its settings restored. The first attempt's alarm then
fired while awake and the RTC interrupt counted it (0 to 1) [O]. In the PMIC's
interrupt chip, the RTC's `enable_irq_wake` in its suspend runs the bus-sync
that rewrites `INT_CON` with every enabled line, so the RTC stays unmasked during
sleep like CHRDET, which does wake deep sleep [O, source]. So the alarm works
awake and is not masked in the PMIC; why it does not end an SPM sleep is open.
The draft [wake-order patch](../../patches/upstream-4d7d9486/mt6351/0010-mfd-mt6397-order-wake-masks-after-child-suspend.patch)
is a valid cleanup but not this bug. Next: one cable-out deep suspend with a 20 s
alarm and re-sleep off (script kept privately), reading the RTC and PMIC
interrupt counts and the wake line.

**Cable-out run (image 151, boot `27c21806`, 2026-12-11, owner-approved).** On
battery at 100%, the same script (20 s alarm, `timer_resleep` off) was started
through `systemctl suspend`. More than 12 minutes later the station answered
neither SSH nor ping over Wi-Fi, past the SPM period of at most 600 s; USB was
unplugged [O]. Whether it is still asleep, awake without Wi-Fi or hung is not
known yet; the owner is away from the device. Next: replug USB (CHRDET wakes a
deep sleep) and read the kernel log's wake line before anything else.

## Analysis

- Deep suspend sleeps for real on this station (BOOTTIME advances), and
  0873's re-sleep keeps a lid-closed night asleep across the PCM timer's
  600 s cap.
- The 600 s windows rule out the driver groups tried and the PMIC sleep
  modes as the cause of the gap to D3. The overnight figure's extra 6 mA
  may be the 49 timer wakes; that is not measured.
- The hang follows time in the SODI idle state before a deep suspend; CPU
  hotplug and the panel being off are cleared by the table above. Its most
  likely reading is that the deep program does not return after SODI
  residency, since the suspend scenario has no CPU0 timer backstop; which
  of `syscore_suspend`, `spm_enter` and `syscore_resume` stops is not shown.
- 0879's four clean idle suspends after SODI are too few, against the
  earlier hangs, to separate "fixed" from "not reached".

## Conclusion

`inconclusive` so far. Confirmed for this unit on images 141-145: deep SPM
suspend works as the daily suspend with SODI masked, at about 54-60 mA.
Not established: why it draws more than D3, and whether 0879 recovers the
SODI to deep-suspend hang.

## Follow-up

- Trace the gap to D3's 41-45 mA: the display, GPU and audio drivers, CPUs
  1-7 offline before suspend, the hand-staged vendor program.
- Show whether 0879 recovers a hang (enough SODI-then-suspend rounds to
  expect hangs), then unmask `gemini-sodi`.
- s2idle with a frozen tick (0874) is not measured.
