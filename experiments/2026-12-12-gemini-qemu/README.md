# Experiment: a QEMU model of the Gemini PDA

## Record

| Field | Value |
| --- | --- |
| ID | `2026-12-12-gemini-qemu` |
| Status | `running`; milestones 1 to 3 done |
| Subsystem | tooling |
| Device variant | Gemini PDA, MT6797X (the model; no device is used) |
| Date(s) | 2026-12-12 |
| Investigator(s) | Julien Etienne, Claude |
| Tracking issue | none |

## Question or hypothesis

Can a QEMU machine, built only from what we have observed of the Gemini and from
the interfaces its drivers document, boot our flashed station image unmodified?

## What this is not

- **Not hardware evidence and not hardware support.** A driver that works here has
  been tested against our own understanding of the chip, mistakes included. Nothing
  seen in the model may be recorded as a hardware fact.
- **Not cycle accurate.** QEMU has no timing model. Boot times, power draw, DVFS
  energy, temperature, memory bandwidth, cache and bus effects, analog behaviour and
  anything radio are outside it, and so are the races that depend on them.
- **Not for upstream QEMU.** QEMU
  [declines contributions](https://www.qemu.org/docs/master/devel/code-provenance.html)
  believed to include or derive from AI-generated content. This model was written
  with an AI assistant, so it stays here.

It is for what a register-level model is good at: booting a candidate image before
it is flashed, seeing every register a driver touches, and replaying a fault we have
recorded.

## Provenance and environment

- QEMU `v11.1.4`, commit `d82d183997549b1c62836a19621dad1cb48fbaf5`, which had no
  MediaTek SoC. Our part is GPL-2.0-or-later, as QEMU's own files are.
- Image 155's `boot.img`, exactly as flashed, with its kernel 7.3.8 from package
  `ee2e1f79fde08d2702af571664ef6c28922f42e5` and its device tree and initramfs.
- The card is the image card 32 was written from
  ([`build-card.sh`](../2026-11-06-gemini-arch-root/build-card.sh)), never booted, so
  it holds no identifiers. It stays private with the other artifacts.
- The comparison log is a real boot of image 154, which has the same kernel and
  device tree. It is private; only its differences are quoted.
- Register meanings come from the station kernel's drivers and from
  [`docs/hardware`](../../docs/hardware/README.md).

## Safety assessment

Offline. Nothing here reaches the device. Identifiers and calibration in the model
are made up or blank; the image and the comparison log stay under ignored
`artifacts/`.

## Associated code

- [`qemu/`](qemu): the machine's source, which `build.sh` links into QEMU as
  `hw/arm/mt6797`, and [`qemu-11.1.4.patch`](qemu/qemu-11.1.4.patch), the few changes
  QEMU itself needs: the build hook, the PSCI version, and firmware that keeps FIQs.
- [`build.sh`](build.sh): fetches the pinned QEMU and builds it under
  `artifacts/qemu`.
- [`run.sh`](run.sh): boots an image with the serial console in the terminal.
- [`emmc.py`](emmc.py): makes a blank eMMC with the `linux` partition the station's
  `init` looks for. Without one it waits 30 s and does not start the display itself.
- [`dmesg.py`](dmesg.py): reads the guest's kernel log from its memory, because the
  station's forced command line keeps most of it off the console.
- [`compare.sh`](compare.sh): the early boot of two logs, side by side.
- [`probes.sh`](probes.sh): the driver probes that end differently in two logs.

## Procedure

```sh
experiments/2026-12-12-gemini-qemu/build.sh
experiments/2026-12-12-gemini-qemu/run.sh artifacts/station-work-155/image/boot.img
```

With an eMMC and a card, the station hands over to the card's root:

```sh
experiments/2026-12-12-gemini-qemu/emmc.py artifacts/qemu/emmc.img
experiments/2026-12-12-gemini-qemu/run.sh artifacts/station-work-155/image/boot.img \
    -drive if=sd,index=0,format=raw,file=artifacts/qemu/emmc.img \
    -drive if=sd,index=1,format=qcow2,file=artifacts/qemu/card.qcow2 \
    -display cocoa
```

The window is the panel as it is mounted, 1080x2160, so its text runs sideways. Keys go
to the Gemini's keyboard matrix; a key the Gemini does not have does nothing. Keep the
card image as a qcow2 base and boot an overlay of it, as the root writes to it.

`artifacts/qemu/unmodelled.log` then lists the first read and the first write of
every register the model does not know. Nothing is accepted silently.

For the whole kernel log, add `-qmp unix:/tmp/g.sock,server=on,wait=off` to `run.sh`
and run `dmesg.py /tmp/g.sock SYSTEM_MAP` from a second terminal.

## Plan

| Milestone | Content | State |
| --- | --- | --- |
| 1 | CPUs, memory map, GIC, timer, UART, PSCI, LK's handoff; the image reaches its own `/init` | done |
| 2 | clocks, resets, pins and EINT, watchdog, power domains, PMIC wrapper and MT6351, I2C and its devices | done |
| 3 | microSD as root, keyboard, then the display pipeline up to a visible frame | done |
| 4 | SPM sleep, USB, audio, thermal: only where a real question needs them | not started |

Wi-Fi, Bluetooth, GNSS, the modem and the GPU stay absent. Their behaviour lives in
firmware or in cores we cannot model from evidence.

## Fidelity

"Observed" means our records of the real device show it. "Source" means it is taken
from a driver or an Arm specification and not separately checked. A stub stores what
is written and reads it back, and every register it has is logged as unmodelled.

| Block | Basis | What the model does |
| --- | --- | --- |
| CPUs | observed | 8 Cortex-A53 `0x410fd034` and 2 Cortex-A72 `0x410fd081`, with the recorded affinities, starting at EL2 |
| Generic timer | observed | 13 MHz, physical timer |
| GIC | observed | GICv3 at `0x19000000`/`0x19200000`, 352 SPIs, two security states, `SCR_EL3.FIQ=1` |
| Interrupt polarity | source | sysirq inverts a line when its bit is set. Lines are active low, except EINT and PMIC wrapper as the device tree says |
| PSCI | observed | Version 0.2, no `SYSTEM_SUSPEND`, `PSCI_FEATURES` refused. On hardware a core is torn down at `AFFINITY_INFO`; here at `CPU_OFF`. `CPU_SUSPEND` is QEMU's plain WFI |
| SiP calls | stub | all return "not supported" |
| LK handoff | observed | Load addresses, kernel limit, model string, memory, reservations, initrd and Android nodes of a recorded boot. The calibration words are zero and the serial number is made up |
| UART0 | source | QEMU's 16550, always fast enough; MediaTek's extra registers are a stub |
| PMIC wrapper | source | WACS2 commands complete at once; already initialised, as LK leaves it |
| MT6351 identity, buck states, VCN28, card rails | observed | from the recorded register reads |
| MT6351 other rails | derived | the voltage the kernel found without having to change it. VSYS rails and unrecorded LDOs are zero and logged |
| MT6351 interrupts, RTC | source | status, enable and EINT 176; the RTC gives the host's time |
| MT6351 ADC and fuel gauge | made up | a 4.0 V battery at 25 C with no current and no charger. Conversions are instant |
| Pins and EINT | source | direction, level, mode, edge and level interrupts, and the pin-to-EINT table. No debounce, pulls or drive strength; the lid is open |
| I2C controllers, AP DMA | source | FIFO, DMA, write-then-read, held restarts and NACK. A transfer is instant: no bus speed, timeouts or arbitration |
| DA9214, RT5735, FUSB301/301A, AW9523, AW9120, BMI160, STK3311 identities | observed | recorded registers, others zero. Only the AW9523 behaves: keyboard matrix, interrupt, reset |
| BQ25896 | mixed | LK's recorded settings with no cable; the status and ADC registers are made up |
| Touch and camera | absent | they do not answer |
| Clock muxes and PLLs | mixed | two mux words and the CPU PLLs are observed. The MAINPLL, UNIVPLL and MSDCPLL words are derived from the rates the kernel reported. The rest are zero. Nothing runs slower or faster |
| Clock gates, bus protection | source | set, clear and status registers; protection acknowledges at once. Using a block with its clock off is not caught |
| Power domains | observed and source | the recorded status words with CONN off, as the bootloader leaves it; each domain acknowledges at once |
| DVFS processor | observed | stopped, with the register values seen on every boot |
| Watchdog | source | counts, interrupts, then resets the machine; software reset |
| MMC controllers | source | commands, automatic CMD23, descriptor DMA, interrupts. The cards are QEMU's: no UHS or HS400, nothing is tuned and nothing fails in transit |
| Display at the handoff | observed | OVL0 scanning LK's buffer, the DSI, PHY, clock-gate, mutex and interrupt words read on the station. The routing words are derived from the driver's table |
| Overlays | source | layers, position, flips, constant and pixel alpha, RGB formats. YUV is logged and left out |
| RDMA, mutex, MMSYS | source | interrupts, and a mutex that is always free. Routing is stored and not followed |
| DSI and panel | source and observed | video and command mode, `VM_DONE` at the frame's end, 54.00 frames per second, DCS sleep and display on or off, and the two panel registers we have read. Porches and lane rate change nothing |
| Colour, CCORR, AAL, gamma, OD, dither, UFOe | stub | logged; the picture is not altered |
| M4U, SMI | source and observed | page tables with the observed 4 GiB mode, per-port enable and translation faults. No TLB, and a read happens only when the host draws the window |
| Backlight | stub | the picture does not dim |
| AUXADC | made up | the board thermistor at 25 C |
| Everything else | stub | logged |

## Observations

Image 155's early boot log, up to all CPUs being up, has 145 distinct lines. The
model gives 144 of them word for word: memory map and reservations, PSCI 0.2,
`GICD_CTLR.DS=0, SCR_EL3.FIQ=1`, 13 MHz, CPU features and errata, and eight CPUs with
their redistributors. The one that differs is where an early allocation landed.

The kernel then goes through its whole initcall sequence and starts `/init`.

With the blocks of milestone 2, the PMIC and its regulators, RTC, keys and gauge, all
seven I2C controllers, the charger, the keyboard, the notification LEDs, the watchdog
and the DVFS handoff with its I2C6 guard probe with the stock drivers. With milestone 3,
the station mounts its eMMC data partition, loads the M4U and the display modules as it
does on the device, and the console moves to the native display. With a card it hands over
to Arch, which reaches a login prompt on the serial port and its first-boot setup on the
panel. The setup took a keyboard layout typed on the emulated matrix and went on.

Of the probes in the real log, 90 end the same in that run. When the RAM root starts the
display, the 34 lines of the M4U and display binding are the real boot's, word for word.
`probes.sh` shows what still differs:

- USB and the GPU fail: their blocks are stubs. Touch and the camera do not answer.
- CPU frequency scaling, Wi-Fi, Bluetooth, FM and the video decoder are not tried:
  the card's older `gemini-base` or the missing firmware keeps them off.
- The SoC thermal driver fails with `-EINVAL`. It needs the eFuse calibration, which is
  unique to a unit, so the model has none.
- The cards are other cards, without the fast modes of the real ones.
- I2C6 gets its bus number earlier. The handoff ends with a fixed 100 ms delay; on the
  device the I2C drivers are tried before that is over, and here after it. This is the
  kind of ordering the model cannot predict.

These things on the way were about the firmware's part, not the kernel's:

- The non-secure side cannot open the interrupt priority mask while the firmware keeps
  FIQs. The firmware has to leave it open, on every CPU it starts.
- The device's recorded power status has the CONN domain on, because it was read with
  Wi-Fi up. The kernel refuses to take over that domain if the bootloader left it on,
  so it must be off at the handoff.
- Card detect is active high, as the device tree says. The model had it low first, and the
  card was not seen.
- LK does not only add reservations. It also removes the two dynamic modem ones from
  the board's device tree.

## Analysis

The boot protocol, interrupt controller, timer and CPU bring-up are described well
enough by our records for an unmodified image to start. The same
goes for the PMIC and I2C protocols. This says nothing about the blocks that are still
stubs.

## Conclusion

`confirmed` for milestone 1: the unmodified image 155 starts in the model and reaches
its own `/init`.

`confirmed` for milestone 3: the unmodified image runs an Arch root from the emulated
microSD, shows it on the panel through the native display driver and the M4U, and takes
keyboard input.

`confirmed` for milestone 2: the stock PMIC, I2C, pin, clock and keyboard drivers bind
to the model without changes.

Not tested: translation faults, panel sleep and wake, the lid, the watchdog's reset, and
writing to the eMMC beyond its mount.

## Follow-up

Milestone 4 only when a question needs it. Each part has its own cost:

- **SPM sleep** needs an interpreter for the SPM's program. The programs are described in
  [their own record](../../docs/hardware/mt6797-spm-programs.md); how the modem and the
  connectivity processor answer them would be a guess.
- **USB** is the best next piece of use: the gadget's network would give a shell. Its
  controller is documented only by its driver.
- **Thermal** needs made-up calibration for the eFuse and a temperature to report.

These values would replace derived or zero ones. They are reads of always-on blocks that
a running station can give, for the device's custodian to decide on:

| Block | Offsets | Now |
| --- | --- | --- |
| topckgen `0x10000000` | `0x40`, `0x70`, `0x80`, `0x90`, `0xa0`, `0xb0`, `0xc0`, `0x104` | `0x70` derived, others zero |
| apmixed `0x1000c000` | `0x220`-`0x2f0` | three PLLs derived, others zero |
| infracfg `0x10001000` | `0x90`, `0x94`, `0xb0` | zero: all clocks open |
| MT6351 | LDO control `0x0a00`-`0x0abe`, LDO selectors `0x0ac0`-`0x0b22` | mostly zero |
| BQ25896 | registers `0x00`-`0x14` | several made up |
| MMSYS `0x14000000` | `0x034`-`0x0a0` | derived |

A station that is up has already changed some of them, so the state LK leaves can only be
read by a driver that runs before their owners.
