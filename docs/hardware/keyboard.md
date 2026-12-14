# Gemini PDA keyboard

This document records the durable keyboard hardware and software boundary for
the named Gemini PDA development unit. Candidate construction, artifact
identity, installation records, failed branches, and raw captures remain in
the linked experiments.

## Current hardware boundary

| Area | Current fact | Evidence boundary |
| --- | --- | --- |
| Controller | AW9523 at I2C5 address `0x5b`; the working mainline path binds `aw9523-pinctrl`, then `matrix-keypad`, and exposes a matrix-owned input event device | Observed on the named unit; the vendor device tree and source agree |
| I2C transport | MT6797 uses the `mt8173_compat` controller data for the AW9523 one-byte register write plus one-byte read | The direct match cleared the earlier combined-read timeout and produced working input. This does not constitute a physical bus-waveform measurement |
| Reset | GPIO58 is the expander shutdown/reset signal | The upstream driver's active-high logical contract is intentional: its logical low-to-high sequence produces the required physical low pulse and high release |
| Interrupt | GPIO87 maps to EINT10 | Observed in the vendor topology and active vendor interrupt state. On the station, row interrupts run through it, with idle I2C5 at 0 per second ([record](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-10-31-keyboard-eint10/README.md)) |
| Matrix | AW9523 port 0 provides eight rows; port 1 bits 0–6 provide seven columns | Source-derived 8×7 wiring; complete electrical contact coverage remains unverified |
| Polarity | The selected column is driven low, inactive columns high, and a low row is pressed | Source-derived. The generic matrix consumer needs `gpio-activelow`. `drive-inactive-cols` was used to copy the inactive-high level, but on the named unit it makes two keys in one row cancel; 0374 removes it, confirmed on station 14. 0385 drives the inactive columns only for one rescan when a scan holds a ghost rectangle, which settled Ctrl+Alt+7 and Ctrl+Alt+2 on station 20 |
| Keycodes | The active vendor binary contains 52 assigned positions and four `KEY_UNKNOWN` positions in the 56-position matrix, all on row `P0_7` at columns `P1_3`–`P1_6`; the shared Planet keyboard documentation calls those four unconnected | The four positions remain omitted as `KEY_RESERVED` in the reusable Linux map until a physical trace identifies them |
| Accepted runtime | H, E, L, P, Enter, A, and S press/release events have been retained across bounded runs; the owner separately reported working physical typing and the current VT map | This is partial legend coverage, not a complete keyboard certification |

The complete sanitized coordinate table is
[`keyboard-keymap.txt`](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-input-backlight-recovery/results/keyboard-keymap.txt).
The current reusable map has 52 matching `MATRIX_KEY()` entries and omits four
unassigned positions. An omitted Linux matrix slot remains zero-initialized as
`KEY_RESERVED`, suppressing its `EV_KEY` event while still permitting a scanner
to expose the coordinate as `MSC_SCAN`. An explicit `KEY_UNKNOWN` would instead
advertise and emit keycode 240. Omission is therefore a conservative policy,
not evidence that those contacts are electrically absent.

### Physical Fn-key discrepancy

The modifier at physical matrix position `(row=4,col=3)` is
`KEY_LEFTMETA` on Gemini. The vendor source table names it `META-L`
(`aw9523_key.c:163`) and the active vendor binary advertises `KEY_LEFTMETA`,
so source and binary agree. `KEY_FN` at the same electrical position belongs to
the Astro Slide variant of the shared keyboard; the earlier "source says
`KEY_FN`" reading was a device-family mix-up, not a snapshot difference. The
shared Planet keyboard documentation states the same split: Gemini and Cosmo
report `KEY_LEFTMETA`, Astro reports `KEY_FN`.

The installed XKB symbols independently treat `<LWIN>`/`KEY_LEFTMETA` as the
Gemini function-layer modifier. No retained evdev trace isolates a physical Fn
press by itself, so the electrical contact-to-keycode conclusion is based on
the exact active binary plus the userspace layout rather than a dedicated
single-key runtime capture.

## Current VT console map

The accepted console policy keeps the AW9523 kernel keycode map unchanged and
loads a deterministic eight-table VT map in Unicode mode. A live
`KDGKBENT` query verified all declared entries, the untouched upper table
halves, and the absence of undeclared tables before the interactive prompt was
accepted.

The durable policy is:

- physical keycode 125 (`KEY_LEFTMETA`) acts as VT `K_ALTGR`, providing the Fn
  layer;
- the backslash key emits `\` and `|` in its plain and Shift states, with the
  standard Ctrl file-separator and Alt meta-backslash behavior;
- the comma and period positions provide `,`/`/` and `.`/`?`;
- Fn provides the photographed printable and navigation layer, including
  U+263A WHITE SMILING FACE, Caps Lock, Home, Page Up, Page Down, and End;
- Shift+Fn with digits 1 through 0 maps to F1 through F10; and
- Shift, Ctrl, Alt, and Fn have explicit release entries so a modifier cannot
  remain logically stuck when changing tables.

The owner reported the resulting keymap working. Retained A/S events and the
live table query establish that the map was loaded while the expected input
device was active. Physical F1–F10 and Page Up/Page Down behavior remains
unconfirmed, not failed: those presses had no visible discriminator during the
accepted session. The four vendor-unknown contacts, full modifier combinations,
rollover, ghosting, autorepeat and LEDs also remain open. One wake is shown: a key
press ended an SPM SODI period with CPU0 powered down, through the expander's
EINT cloned in SYS_CIRQ, and reached the keyboard driver after resume (one press,
D6g in the [SODI record](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-11-13-mt6797-sodi-idle/README.md)). Waking from `mem` suspend by key is not recorded here.

Media, brightness, phone, airplane-mode, launcher, voice-assistant, and Sym
actions are userspace policy. They must not be guessed into the kernel matrix
map from printed legends.

### Console and reboot acceptance

A readable foreground shell and the larger `TER16x32` console font were part
of the successful owner-assisted keyboard acceptance. The accepted path stayed
interactive without an automatic watchdog reset, accepted a typed bare
`reboot`, and reached the kernel restart path on the named unit. This is useful
end-to-end evidence that physical input reached the VT and shell; restart
handler attribution and timing belong to the watchdog/restart experiment, not
to the keyboard hardware contract.

Kernel logs must not be directed onto the same VT used for keyboard acceptance.
A future regression result is incomplete if logging obscures the prompt or if a
timer-driven reboot prevents deliberate key testing.

## XKB and kernel boundary

The installed userspace model is `planetgemini`, layout `us`, with symbols in
`/usr/share/X11/xkb/symbols/planet_vndr/gemini`. It implements an
ISO-Level3/Mod5 function layer, media and brightness actions, navigation, and
F1–F10 symbols over ordinary Linux keycodes. It does not require a
Gemini-specific kernel keyboard driver.

The kernel should model the hardware as the upstream AW9523 GPIO/pinctrl
provider feeding `gpio-matrix-keypad`, using the active-binary-normalized 8×7
map. VT keymaps and XKB symbols are separate policy layers:

```text
AW9523 matrix coordinate
        -> Linux input keycode
        -> VT console map or XKB userspace symbols
```

Do not put XKB media policy into the hardware map, and do not copy the vendor
input ABI or an older custom AW9523 platform-data driver. The reusable board
description should preserve:

- I2C5 pinctrl and the working MT6797 controller-data match;
- `gpio-ranges = <&aw9523 0 0 16>`;
- GPIO58 with the upstream driver's active-high logical reset contract;
- GPIO87/EINT10 for a later IRQ-specific experiment;
- `gpio-activelow`, without `drive-inactive-cols`: driven-high inactive
  columns make two keys in one row cancel, which was observed for Left
  Shift+Z and Ctrl+Alt (see
  [keyboard scan cost and ghosting](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-10-31-keyboard-scan-cost/README.md));
- `needs-ghost-filter`, because the vendor's ghosting workaround indicates
  the matrix has no per-key diodes; and
- the normalized 52-entry matrix map with the four unknown positions omitted.

## Interrupt chain

The vendor path is two-level:

1. The AW9523B latches an input change on its row port and asserts the shared
   INT pin; reading `P0_INPUT` clears the latch. The driver enables the port
   interrupt through `P0_INT` (`0x00` enables, `0xff` disables).
2. The INT pin is muxed to **GPIO87 as EINT10** and reaches the GIC through the
   MTK `pio` controller. The mainline board DTS expresses this as
   `interrupt-parent = <&pio>; interrupts = <10 IRQ_TYPE_LEVEL_LOW>` on the
   AW9523 node, with `interrupt-controller` and `#interrupt-cells = <2>`.

The vendor driver requests the EINT from a separate
`mediatek,aw9523-eint` node, disables the IRQ in the handler, schedules work
after 1 ms, disables the AW9523 port interrupt, reads `P0_INPUT` to clear the
latch, and runs a fast scan. When the matrix returns to idle it restores the
column state, clears the latch again, re-enables the port interrupt and calls
`enable_irq()`.

Two limits matter:

- In the public vendor DTS the `mediatek,aw9523-eint` node carries only a
  `compatible` — no `interrupts`, no `interrupt-parent`, no `debounce`. The
  driver ignores the setup failure, so the public tree would bind the keyboard
  without ever scanning. The live vendor DTB must carry the real node, in the
  same way its charger node differs from the public one.
- Upstream `pinctrl-aw9523` does implement a threaded per-pin IRQ chip
  (both-edge, shared parent INT), and `matrix-keypad` requests one IRQ per row
  plus `enable_irq_wake`. The first accepted Gemini path used polling; the
  station has since moved to row interrupts through EINT10
  ([EINT10 record](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-10-31-keyboard-eint10/README.md)), and a key
  has woken CPU0 from an SPM SODI period (D6g in the [SODI record](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-11-13-mt6797-sodi-idle/README.md)).

## Timing, IRQ, and polling boundary

The retained vendor source uses this policy:

1. the external IRQ queues work after 1 ms;
2. work starts the first scan after another 1 ms;
3. subsequent scans run every 10 ms; and
4. a transition can retain 100 rescans, while the ghost-suppression branch can
   skip 50 cycles.

The vendor device tree requests a debounce tuple, but the retained MT6797
pseudo-node supplies no value and the driver passes its initialized zero tuple
after ignoring the property-read error. These are source facts, not a measured
bounce interval or a Linux DT timing contract.

Linux 7.1.3 `gpio-matrix-keypad` normally uses row interrupts followed by a
full scan after optional debounce and column-settling delays. The local generic
polling extension instead skips row-IRQ and wake setup, schedules scans through
managed delayed work, and serializes suspend/resume with input open/close. Its
non-polling behavior is unchanged.

The accepted named-unit path used:

- a 20 ms polling interval;
- a 2 us column scan delay;
- no claimed polling debounce; and
- the upstream AW9523 reset implementation.

That configuration produced working input once and was the serviceability
baseline until the [station moved to row interrupts](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-10-31-keyboard-eint10/README.md),
which keeps scanning every 20 ms while a key is held (`held-poll-interval`). Returning to
polling needs a DT change. The polling result does not measure event latency, contact bounce, or
the upstream reset waveform. It also does not validate EINT10 delivery,
interrupt masking, wake, or equivalence to the vendor 100 Hz post-transition
rescan policy.

Independent bsg100 hardware results corroborate physical typing through an
AW9523 polling path and keyboard/USB-gadget pinctrl coexistence on another
Gemini unit. They support the architecture and integration direction, but do
not prove this unit's exact electrical behavior or justify importing the
custom driver, platform-data API, or reset polarity.

## Vendor scan, ghosting, lid and wake

The active vendor source (`aw9523_key.c`) adds several behaviours beyond the
retained timing policy above:

- **Scan cadence.** The EINT handler schedules work after 1 ms; the work
  performs a fast scan (1 ms period) while the matrix changes and a slow scan
  (10 ms) while keys are held.
- **Ghosting is explicitly limited.** The driver blocks ambiguous positions
  until a modifier is released; the source comment names Ctrl+Left Shift+N as
  a combination that also shows M. A dedicated branch masks z/x/c/v during
  Ctrl+Shift so those shortcuts still work. This is a firmware workaround, not
  evidence of diode isolation between keys.
- **Event ordering.** Presses are reported before releases so a release that
  unblocks a key cannot drop a held modifier. Columns 3 and 6 are swapped
  before event generation, with an "I'm not sure why" source comment.
- **Lid suppression is active in source.** The driver registers a hall
  notifier, and while the lid is closed it ignores scans and forces all keys
  released. The hall device is built (`CONFIG_MTK_HALL=y`) and its pin is
  **GPIO66**, the same signal as the project's lid work. Screen-off gating
  (`CONFIG_AW9523_FB`) is commented out, so display state does not gate the
  matrix.
- **The matrix is not a wake source.** The driver registers no
  `device_init_wakeup`, `enable_irq_wake` or input-device wakeup capability.
  Wake belongs to the PMIC power key.

The shared Planet keyboard documentation agrees on the matrix, the Meta key and
the scan timing, but lists hall suppression as absent on Gemini and claims an
FM-radio wakeup guard that this file does not contain. Those two rows are
unverified; the source above is the vendor behaviour.

## Power key, boot chain and backlight

- **Esc and the side key are PMIC keys, not matrix positions.** Both are read
  from MT6351 `TOPSTATUS` (`0x0220`), where a clear bit means pressed: bit 1 is
  the power key, which Gemian reports as `KEY_ESC`, and bit 2 is the home key,
  which the vendor device tree maps to keycode 231, `KEY_SEND`. LK selects boot2
  from the home key, and the owner confirms the outside side key is the button
  held to select boot2. On mainline both report through `mtk-pmic-keys`, as
  `KEY_ESC` and `KEY_SEND`, and the side key also reports with the lid closed. See the
  [side-key record](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-11-03-gemini-pmic-keys/README.md).
- The physical power button is a PMIC key, not a matrix position. On Android a
  bare press reports `KEY_ESC`, and `Meta + Esc` is the power action; the Gemini
  HAL does not implement that interlock, so the combination is userspace
  policy. Treat power routing as a PMIC/input-policy topic, not a keyboard-map
  entry.
- The preloader detects the power key, logs PMIC press/release, sets KPD GPIO
  mode and uses power state in RTC and USB-enumeration decisions. LK calls
  `set_kpd_pmic_mode()`, detects the PMIC power key, and drives boot menus with
  PMIC volume keys. Neither bootloader stage scans the AW9523 matrix.
- Gemini has **no keyboard backlight**. The AW9523 LED-mode and `DIM0..15`
  registers are defined but never written by the keyboard driver.
- The legacy header value `IIC_ADDRESS_WRITE 0xB0` is a stale 7-bit `0x58`; the
  driver uses the device-tree `reg = <0x5b>`, which matches the live device.

## Observation and inference limits

Directly observed on the named unit:

- AW9523, the matrix consumer, and the matrix-owned input device bound;
- bounded H/E/L/P/Enter and A/S press/release events;
- a live exact VT-map query passed while the expected input device was active;
- the owner reported working physical typing and the current map;
- a typed command reached the shell and kernel restart path; and
- with `drive-inactive-cols`, two pressed keys in one row both read as
  released: Left Shift+Z and Ctrl+Alt lost both keys, while keys in different
  rows worked. Without it (patch 0374, station 14), Left Shift+Z and
  Ctrl+Alt are reported together
  ([keyboard scan cost and ghosting](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-10-31-keyboard-scan-cost/README.md)).

High-confidence implementation inference:

- the direct MT6797 controller-data match fixed the AW9523 combined-read
  failure, because that was the keyboard-causal kernel change and the provider
  subsequently bound. No physical I2C waveform was captured.

Source- or binary-derived rather than electrically measured:

- the complete 8×7 coordinate assignment and scan polarity;
- the GPIO58 reset waveform and vendor timing policy;
- EINT10 routing for the future interrupt path; and
- the active-binary resolution of the Fn position as `KEY_LEFTMETA`.

Not established:

- electrical confirmation that the four unconnected positions are truly
  unpopulated (the shared PCB documentation says so, but this unit was not
  measured);
- IRQ-driven scanning latency, debounce, rollover, autorepeat, suspend/resume,
  or long-duration repeatability;
- hardware confirmation of lid-closed suppression, and the independent Planet
  table's conflicting hall and FM-wakeup rows; and
- equivalence across all Gemini hardware revisions.

The [roadmap](../ROADMAP.md#parallel-work-that-does-not-block-the-a72-sequence)
owns scheduling for the remaining acceptance work. Map coverage, multi-key
behavior, interrupt-versus-polling behavior, wake/suspend, LEDs, and
console/USB coexistence require separate attributable experiments; this
hardware document does not prescribe their order or candidate construction.

## Focused console startup and modifier check

A closed diagnostic VT can retain input that an immediate empty read does not
expose. Requeueing the existing N_TTY buffer worker recovered an owner-typed A
without another keypress. The readiness helper now preserves such input before
its prompt and keeps the console open through the fresh Space press/release.
See the [controlled comparison and startup correction](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-09-05-owner-away-experiment-preparation/keyboard/TTY_PATH_COMPARISON.md#closed-console-comparison-result-and-startup-correction).

A subsequent [focused physical capture](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-09-05-owner-away-experiment-preparation/keyboard/TTY_PATH_COMPARISON.md#focused-physical-validation-after-corrected-startup)
observed correct plain 1, Shift+Fn+1 → F1, and lowercase A after modifier release.
Each repeated F1 corresponded to a reported repeat of the held 1 key. This is
one bounded diagnostic, not rollover or wake acceptance.

The subsequent [twenty-step capture](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-09-05-owner-away-experiment-preparation/keyboard/COVERAGE_TEST.md#attended-result)
observed correct F1–F10, Home/End/Page Up/Page Down, both Shift keys, Ctrl+A,
Alt+A, Fn release and a short typing sequence, including all recorded repeat
bytes. Nineteen instructed physical sequences matched. The Ctrl step recorded
A released first, so Ctrl-first release while A remains held is still untested.
The owner reported a readable and responsive console throughout. These are
bounded mapping observations, not rollover, wake or long-duration acceptance.

## Evidence index

- [Input and keyboard recovery](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-input-backlight-recovery/README.md),
  including the [sanitized matrix](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-input-backlight-recovery/results/keyboard-keymap.txt),
  [map consistency result](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-input-backlight-recovery/results/keymap-consistency-active-boot-20260714.txt),
  [active-binary map](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-input-backlight-recovery/results/active-aw9523-elf-keymap-20260714.txt),
  and [capability comparison](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-input-backlight-recovery/results/live-keyboard-capability-compare-20260714.txt)
- [Keycode semantics](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-input-backlight-recovery/results/keyboard-keycode-semantics-20260714.txt),
  [matrix polarity](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-input-backlight-recovery/results/keyboard-polarity-contract-20260714.txt),
  and [timing contract](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-input-backlight-recovery/results/keyboard-timing-contract-20260714.txt)
- [Working MT6797 controller comparison](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-19-keyboard-watchdog-diagnostic/results/working-3.18-aw9523-i2c-binary-audit-20260719.txt)
  and [first retained working-input result](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-19-keyboard-wrrd-diagnostic/results/runtime-candidate-w-attempt-1-20260719.txt)
- [Current VT layout reference](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-20-keyboard-console-map-diagnostic/results/layout-reference-aa-r1-20260721.txt)
  and [hardware acceptance result](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-20-keyboard-console-map-diagnostic/results/runtime-candidate-aa-r1-attempt-1-20260721.txt)
- [Typed kernel-restart acceptance](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-20-mt6797-kernel-restart-diagnostic/results/runtime-candidate-ab-attempt-1-20260721.txt)
- [Independent bsg100 comparison](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-13-bsg100-gemini-linux-comparison/results/audit-current-20260714.txt)
- [Vendor-kernel input boundary](vendor-kernel-abi.md#input-and-keyboard)
  and [Gemian hardware baseline](gemini-gemian-baseline.md)
- [2026-10-31 keyboard input research](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-10-31-gemini-keyboard-input/README.md)
  — vendor scan/ghosting, lid suppression, power-key routing, boot-chain keys
  and the independent Planet keyboard documentation.
