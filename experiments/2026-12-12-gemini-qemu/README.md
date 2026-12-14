# Experiment: a QEMU model of the Gemini PDA

## Record

| Field | Value |
| --- | --- |
| ID | `2026-12-12-gemini-qemu` |
| Status | `running`; milestones 1 to 5 done |
| Subsystem | tooling |
| Device variant | Gemini PDA, MT6797X (the model; no device is used) |
| Date(s) | 2026-12-12 |
| Investigator(s) | Julien Etienne |
| Tracking issue | none |

## Question or hypothesis

Can a QEMU machine, built only from what we have observed of the Gemini and from
the interfaces its drivers document, boot our flashed station image unmodified? Can it
take the stock Arch root to its desktop, so that both can be tested before a flash?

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

It is for what a register-level model is good at: booting a candidate image and root
before they are flashed, seeing every register a driver touches, and replaying a fault we
have recorded.

### What a pass can and cannot tell

A pass of `try-root.py` can catch an image that does not boot or hand over, a driver that
crashes or no longer binds, a new kernel warning, a failed unit, a package set that does
not start the desktop, rendering that faults or hangs, a broken USB gadget or its network,
and broken keys or power-off.

It cannot catch anything about timing, power, heat, clocks or voltages, suspend (the SPM's
firmware does not run), Wi-Fi, Bluetooth, GNSS, the modem, audio, cameras, USB host, card and
eMMC speed modes, or a register our records have wrong. A pass never replaces a device
test or any of the checks before a boot2 write.

## Provenance and environment

- QEMU `v11.1.4`, commit `d82d183997549b1c62836a19621dad1cb48fbaf5`, which had no
  MediaTek SoC. Our part is GPL-2.0-or-later, as QEMU's own files are.
- Image 155's `boot.img`, exactly as flashed, with its kernel 7.3.8 from package
  `ee2e1f79fde08d2702af571664ef6c28922f42e5` and its device tree and initramfs.
- The root is a card built for this with
  [`build-card.sh`](https://github.com/ixoo/gemini-pda-mainline/blob/4dc5cf370b2acaf94ca4a83aa16a61b9c96658df/experiments/2026-11-06-gemini-arch-root/build-card.sh) and nothing else, never
  booted on a device: image SHA-256
  `4f985db6fd06806904d79dc9a6da87d45899b30a6bd2e20a8f39171f6cd91f9e`, 443 packages with
  list SHA-256 `17dfffbf38ce9b078f81194dc1a55f23739bc570f8320dcd9795ca2caa850dc5`,
  `gemini-base` 79, Umbriel 1.0.0-1.2, Noctalia 5.7.0-1.1. Its only user is a throwaway
  made by the first-boot questions. It stays under `artifacts/`.
- GPU job, texture and shader encodings are those documented by Mesa's Panfrost and
  Midgard code (MIT). The model's code is its own; Mesa's disassembler was used to check it.
- The comparison log is a real boot of image 154, which has the same kernel and
  device tree. It is private; only its differences are quoted.
- Register meanings come from the station kernel's drivers and from
  [`docs/hardware`](../../docs/hardware/README.md).

## Safety assessment

Offline. Nothing here reaches the device. Identifiers and calibration in the model
are made up or blank; the image and the comparison log stay under ignored
`artifacts/`.

## Associated code

The code moved to [gemini-pda-qemu](https://github.com/ixoo/gemini-pda-qemu) on 2026-12-13, with its history. Paths below are in that
repository.

- [`qemu/`](https://github.com/ixoo/gemini-pda-qemu/tree/main/qemu): the machine's source, which `build.sh` links into QEMU as
  `hw/arm/mt6797`, and [`qemu-11.1.4.patch`](https://github.com/ixoo/gemini-pda-qemu/blob/main/qemu/qemu-11.1.4.patch), the few changes
  QEMU itself needs: the build hook, the PSCI version, and firmware that keeps FIQs.
- [`build.sh`](https://github.com/ixoo/gemini-pda-qemu/blob/main/build.sh): fetches the pinned QEMU and builds it under
  `artifacts/qemu`.
- [`run.sh`](https://github.com/ixoo/gemini-pda-qemu/blob/main/run.sh): boots an image with the serial console in the terminal.
- [`emmc.py`](https://github.com/ixoo/gemini-pda-qemu/blob/main/emmc.py): makes a blank eMMC with the `linux` partition the station's
  `init` looks for. Without one it waits 30 s and does not start the display itself.
- [`try-root.py`](https://github.com/ixoo/gemini-pda-qemu/blob/main/try-root.py): the test of an image with a root, with
  [`guest/check`](https://github.com/ixoo/gemini-pda-qemu/blob/main/guest/check), which it runs in the guest, and
  [`expected.txt`](https://github.com/ixoo/gemini-pda-qemu/blob/main/expected.txt), the complaints it accepts.
- [`dmesg.py`](https://github.com/ixoo/gemini-pda-qemu/blob/main/dmesg.py): reads the guest's kernel log from its memory, because the
  station's forced command line keeps most of it off the console.
- [`compare.sh`](https://github.com/ixoo/gemini-pda-qemu/blob/main/compare.sh): the early boot of two logs, side by side.
- [`probes.sh`](https://github.com/ixoo/gemini-pda-qemu/blob/main/probes.sh): the driver probes that end differently in two logs.

## Procedure

```sh
./build.sh
./run.sh BOOT_IMAGE
```

To test an image with an Arch root, answer the first-boot questions of a fresh card once,
then run the test on the result as often as needed, about three minutes each:

```sh
./try-root.py BOOT_IMAGE \
    artifacts/qemu/root.qcow2 /tmp/first --first-boot artifacts/qemu/prepared.qcow2
./try-root.py BOOT_IMAGE \
    artifacts/qemu/prepared.qcow2 /tmp/run1
```

It prints PASS or FAIL with everything unexpected, and keeps the serial log, the kernel
log, a picture of the desktop and the list of registers that are not modelled. The root is
never written: a run works on an overlay it deletes. `--shell` leaves the machine on, with
a root shell on the serial socket, for anything else one wants to try. The gadget's USB
network is up in every run, and `--shell` also forwards a port to the guest's SSH port; the
stock root masks its SSH server, so start that from the shell. The desktop session
owns the panel, so the test types its commands on the second text console.

To look and type oneself, use `run.sh`:

```sh
./emmc.py artifacts/qemu/emmc.img
./run.sh BOOT_IMAGE \
    -drive if=sd,index=0,format=raw,file=artifacts/qemu/emmc.img \
    -drive if=sd,index=1,format=qcow2,file=artifacts/qemu/try.qcow2 \
    -display cocoa
```

The window is the panel as it is mounted, 1080x2160, so its picture runs sideways. Keys go
to the Gemini's keyboard matrix; a key the Gemini does not have does nothing. The mouse
button is a finger. Give it an overlay of the prepared root, as the root writes to it. On a
Mac, `-M metal=on` at the end draws large GPU jobs with the Mac's GPU.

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
| 4 | touch, and the GPU with its shaders; the stock root reaches its desktop; a test of both | done |
| 5 | USB gadget network, as the stock kernel and root set it up | done |
| 6 | SPM sleep, audio, thermal: only where a real question needs them | not started |

Wi-Fi, Bluetooth, GNSS and the modem stay absent. Their behaviour lives in firmware we
cannot model from evidence.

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
| NT36772 touch | observed and source | recorded identity and firmware answers, one finger, its interrupt and reset. No pressure or gestures |
| Camera | absent | it does not answer |
| Mali-T880 identity, features, issues | observed | as the station's kernel printed them. `JS_FEATURES`, the thread limits and the texture features are guesses |
| Mali power, reset, MMU, job slots | source | cores power at once; Midgard page tables with faults; chains with dependencies, barriers, soft and hard stop, and their interrupts. No performance counters, no protected mode |
| Mali jobs | source | vertex, compute, tiler and fragment jobs run on the host's threads by interpreting the Midgard shaders. Nothing is ever reported done that was not drawn |
| Mali drawing | source | triangles, depth, stencil, blending, blend shaders, mipmaps, linear, tiled and AFBC surfaces. Multisampling, points, lines, occlusion counts, compressed textures and triangles that cross the eye plane are not done: they are logged, and the job fails where it can |
| Mali polygon list and AFBC bodies | made up | their layout is private to the GPU, so the model has its own. AFBC is stored uncompressed, in the space the driver sets aside |
| Mali on Metal (`metal=on`, macOS) | source | the same jobs, with large fragment jobs translated to Metal and drawn by the host's GPU; off by default. Rounding differs a little, and what it cannot do goes to the interpreter, which stays the reference |
| Mali speed | none | a full-screen pass takes up to a second in the interpreter. Panfrost gives up after half a second, so the guest's clock stops once a job has run for 150 ms and goes on when it ends. Frame rates and job times mean nothing here |
| MTU3 USB device | observed and source | size, endpoints and version as the station's kernel printed them. Endpoint 0, descriptor queues, high speed only. Transfers are instant; no isochronous transfers, suspend or wake |
| USB cable and host | made up | with a QEMU network, VBUS is present and the PMIC's charger detection finds a host port. The host takes the gadget's CDC Ethernet function and passes its frames. No cable and no other function is the other choice |
| USB host mode, the second port, Type-C roles | absent | the Type-C controllers see nothing attached |
| Chip identity | observed | the version word the sleep driver reads, nothing else |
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

- The camera does not answer. The video decoder finds its
  clock at 0 Hz, as that PLL's setting is not on record.
- Wi-Fi, Bluetooth and FM are not tried: their firmware is not on the card.
- The SoC thermal driver fails with `-EINVAL`. It needs the eFuse calibration, which is
  unique to a unit, so the model has none.
- The cards are other cards, without the fast modes of the real ones.
- I2C6 gets its bus number earlier. The handoff ends with a fixed 100 ms delay; on the
  device the I2C drivers are tried before that is over, and here after it. This is the
  kind of ordering the model cannot predict.

### The desktop

Image 155 and the stock root, neither changed, reach Umbriel and Noctalia on the modelled
panel. Panfrost's probe prints the lines of the recorded station boot, word for word, and
everything on the screen is drawn by GPU jobs the model runs, with no fault and no timeout.
The key overview, the launcher, a terminal, typing and a tap on a button work. The test
ends with a power-off that stops the machine through the PMIC.

The picture was checked against the same desktop rendered by Mesa in software. That
found four bugs of the model: shaders' spilled registers lost on triangle edges, depth a
rounding step above 1, texture numbers read four bits off, and uniform reads cut to nothing
at the end of a buffer.

### Drawing on the Mac's GPU

With `metal=on` (`--metal` for `try-root.py`), large fragment jobs are drawn through Metal.
The guest still runs its own kernel, Panfrost and Mesa and sees the same registers, tables
and interrupts; only the arithmetic of the pixels moves. Each Midgard shader is translated
to Metal's language and compiled once, textures are read where they are in the guest's
memory, and the pixels are written back there.

Measured on an Apple M3 by replaying fragment jobs captured from the desktop, outside QEMU,
on both paths, with a throwaway tool that is not kept here:

| Job | Interpreter | Metal | Same bytes | Largest difference |
| --- | --- | --- | --- | --- |
| screen, 9 draws | 266 ms | 19 ms | 99.994 % | 5 of 255 |
| screen, 7 draws | 230 ms | 19 ms | 99.997 % | 3 of 255 |
| 621x140 panel | 24 ms | 2 ms | all but 18 bytes of pixels | 2 of 255 |

Live, the 143 fragment jobs of the same boot took 12.0 s in the interpreter and 3.3 s on
Metal. Some 2.4 s of the latter is compiling shaders, 0.1 to 0.7 s each the first time one
is used, again in every run. The full-screen passes that took 0.5 to 0.9 s next to the busy
guest CPUs then took about 17 ms.

Depth, stencil, blend shaders, several targets, buffer writes, occlusion counts, textures
other than 8-bit 2D ones and targets other than RGBA8 are not translated. One such draw
sends its whole job to the interpreter, and `unmodelled.log` gives each reason once. On this
desktop only small text uploads did. The table's numbers are the Mac's and say nothing
about the Gemini's.

The test passed twice in a row with `--metal` and once without. It takes three minutes
either way, as most of that is the boot and fixed waits. A first run with `--metal` had
failed on the test's typing, not the picture: a lost key in a password, and then a retry
that typed on into the password prompt until the account was locked. It now cancels first.

### The USB network

With the gadget controller modelled, the stock `g_ether` and the root's own network setup
bring up `usb0` at its usual address, and the probe's lines are the real boot's. Frames of
every size around a packet boundary pass, 20 MB went each way with the same checksum, and a
port of the host reaches the guest. This needed no change in the guest and no network device
the Gemini does not have.

Found on the way, and not the model's:

- **The desktop does not start without a GPU.** `umbriel-session` asks Mesa for software
  rendering then, but Umbriel refuses it unless `WLR_RENDERER_ALLOW_SOFTWARE` is set, gives
  up after five tries and leaves a login prompt. With that variable set for one run, both
  programs came up. The root is not changed here: `gemini-base` should set it.
- On a card's first boot systemd cannot apply its unit presets, as the root is still
  read-only then. The units `gemini-base` needs are enabled when the card is built.
- A card built from the repository has no SPM firmware, as it may not be redistributed. The
  sleep driver says so and stays off.

These things on the way were about the firmware's part, not the kernel's:

- The non-secure side cannot open the interrupt priority mask while the firmware keeps
  FIQs. The firmware has to leave it open, on every CPU it starts.
- The device's recorded power status has the CONN domain on, because it was read with
  Wi-Fi up. The kernel refuses to take over that domain if the bootloader left it on,
  so it must be off at the handoff.
- Card detect is active high, as the device tree says. The model had it low first, and the
  card was not seen.
- The sleep driver reads the chip's version word. With nothing at that address the read
  aborted, and the module loader died holding a lock that stopped a later module in some
  boots. The word was on record.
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

`confirmed` for milestone 4: the unmodified image and root start the desktop, drawn by the
stock Panfrost driver and Mesa on the modelled GPU, and it takes keys and touch.

`confirmed` for milestone 5: the stock USB gadget network carries traffic both ways.

Three runs in a row of the test pass with nothing unexpected. With the GPU left out
(`--no-gpu`) it fails as it should, and names Panfrost's reset, the failed session unit and
the programs that are not running.

Not tested: display translation faults, panel sleep and wake, the lid, the watchdog's
reset, and writing to the eMMC beyond its mount. Of the GPU, only what this desktop uses
was exercised; a game or a browser will find what is missing.

## Follow-up

Two questions for the device's custodian:

- **Does the keyboard lose a press now and then?** Here the keypad driver missed 1 of 600
  presses, all of it, press and release, even one held for 120 ms. The model's interrupt
  follows the AW9523's description, so a gap between the driver's last scan and its
  interrupts going back on is possible on the device too. It may as well be the model.
- `gemini-base`: set `WLR_RENDERER_ALLOW_SOFTWARE=1` along with the software fallback.

Milestone 6 only when a question needs it. Each part has its own cost:

- **SPM sleep** needs an interpreter for the SPM's program. The programs are described in
  [their own record](../../docs/hardware/mt6797-spm-programs.md); how the modem and the
  connectivity processor answer them would be a guess.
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
| Mali `0x13040000` | `JS_FEATURES` `0xc0`-`0xfc`, thread limits `0xa0`-`0xac`, texture features `0xb0`-`0xb8` | guessed |
| MMSYS `0x14000000` | `0x034`-`0x0a0` | derived |

A station that is up has already changed some of them, so the state LK leaves can only be
read by a driver that runs before their owners.
