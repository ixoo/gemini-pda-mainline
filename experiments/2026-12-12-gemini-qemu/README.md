# Experiment: a QEMU model of the Gemini PDA

## Record

| Field | Value |
| --- | --- |
| ID | `2026-12-12-gemini-qemu` |
| Status | `running`; milestones 1 and 2 done |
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
- [`dmesg.py`](dmesg.py): reads the guest's kernel log from its memory, because the
  station's forced command line keeps most of it off the console.
- [`compare.sh`](compare.sh): the early boot of two logs, side by side.
- [`probes.sh`](probes.sh): the driver probes that end differently in two logs.

## Procedure

```sh
experiments/2026-12-12-gemini-qemu/build.sh
experiments/2026-12-12-gemini-qemu/run.sh artifacts/station-work-155/image/boot.img
```

`artifacts/qemu/unmodelled.log` then lists the first read and the first write of
every register the model does not know. Nothing is accepted silently.

For the whole kernel log, add `-qmp unix:/tmp/g.sock,server=on,wait=off` to `run.sh`
and run `dmesg.py /tmp/g.sock SYSTEM_MAP` from a second terminal.

## Plan

| Milestone | Content | State |
| --- | --- | --- |
| 1 | CPUs, memory map, GIC, timer, UART, PSCI, LK's handoff; the image reaches its own `/init` | done |
| 2 | clocks, resets, pins and EINT, watchdog, power domains, PMIC wrapper and MT6351, I2C and its devices | done |
| 3 | microSD as root, keyboard, then the display pipeline up to a visible frame | next |
| 4 | SPM sleep, USB, audio: only where a real question needs them | |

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
and the DVFS handoff with its I2C6 guard probe with the stock drivers. `probes.sh`
against the real boot shows what still differs:

- Drivers the station loads later, from its card or after it: the display pipeline, the
  CPU regulators and clocks, the sensors, touch and camera. They need milestone 3.
- MMC and USB fail: their blocks are stubs.
- The SoC thermal driver fails with `-EINVAL`. It needs the eFuse calibration, which is
  unique to a unit, so the model has none.
- I2C6 gets its bus number earlier. The handoff ends with a fixed 100 ms delay; on the
  device the I2C drivers are tried before that is over, and here after it. This is the
  kind of ordering the model cannot predict.

Three things on the way were about the firmware's part, not the kernel's:

- The non-secure side cannot open the interrupt priority mask while the firmware keeps
  FIQs. The firmware has to leave it open, on every CPU it starts.
- The device's recorded power status has the CONN domain on, because it was read with
  Wi-Fi up. The kernel refuses to take over that domain if the bootloader left it on,
  so it must be off at the handoff.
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

`confirmed` for milestone 2: the stock PMIC, I2C, pin, clock and keyboard drivers bind
to the model without changes.

## Follow-up

Milestone 3.
