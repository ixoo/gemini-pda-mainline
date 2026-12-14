# Experiment: the front camera's CSI-2 receiver on the station

## Record

| Field | Value |
| --- | --- |
| ID | `2026-11-04-gemini-camera-receiver` |
| Status | `completed`: the front camera streams through libcamera to the panel (L2, 150 of 150 frames, owner "reviewed and ok"), mirrored by default, and reaches web pages in qutebrowser (L3, L4: a video call with another person, sound both ways); a colour matrix is fitted for one light (L4); auto exposure in bright light (offered, not run), colour accuracy under other lights and upstreaming remain open |
| Subsystem | SENINF second interface, MIPI RX analog, CSI-2, Hi-556 streaming |
| Device variant | Planet Computers Gemini PDA, MT6797X, boot2 station |
| Date(s) | 2026-11-04 |
| Investigator(s) | project session, device custody with the custodian session |
| Tracking issue | none |

## Question or hypothesis

With the vendor library's receiver setup, does the sensor's test pattern reach the second interface's
mux at the right size, without CSI-2 errors?

Hypothesis: with colour bars on, `+0x1d0c` reports 2592 by 1944, the frame and line register at `+0x1730`
changes between reads, and `+0x1714` shows no error bits.

This proves a link. It needs no DMA and produces no image: the data stops at the mux.

## Provenance and environment

- Linux 7.1.3 with the station series, profile `mt6797-a53-station-a72`.
- The vendor camera library `libcam.halsensor.so`, SHA-256 prefix `6faba2ed96b8`, decompiled in the
  development VM. Only the register use below is recorded.
- Prior records: [the sensor from modules](../2026-11-04-gemini-camera/README.md) and
  [the Gemian driver split](../2026-11-04-gemian-camera-driver-re/README.md).

## Design

`mt6797-seninf` gains the receiver for the second interface
([0555](../../patches/proposals/0555-media-mediatek-mt6797-seninf-add-the-CSI-2-receiver.patch)): analog
block at `0x10217400` and `+0x200`, NCSI2 at `+0x1700`, calibration at `+0x1838`, mux at `+0x1d00`. It binds
the sensor through the graph, which also creates the sensor's sub-device node. The graph needs a new DTB
([0554](../../patches/proposals/0554-arm64-dts-mediatek-mt6797-describe-the-sensor-interf.patch)), so this
takes one boot.

With no capture node to start a stream, a debugfs file does it and reads the status
([0556](../../patches/proposals/0556-media-mediatek-mt6797-seninf-DIAGNOSTIC-debugfs-to-s.patch)), to be dropped
later.

Choices that may need revisiting, each adjustable with no build except the first:

- The per-unit trim the library writes to the analog block from fuses is left out.
- The settle count is computed from the vendor's 14 ns at the 325 MHz this kernel runs `mm_sel` at, giving 5.
  The vendor's clock may differ. Debugfs `settle` sets it.
- `hsrx_delay` is on by assumption. Debugfs sets it.

## Safety assessment

- No calibration data, no protected partition. Sensor register writes are the driver's tables, to RAM.
- The analog and NCSI2 writes run only from the stream path, with the ISP domain held by runtime PM.
- A stream is short and bounded in each test.
- A new image goes to boot2 through `flash-boot2`.

## Associated code

Patches 0554 to 0556.

## Procedure

R1 below.

## Observations

See R1 below.

## Inference

See R1 below.

## Negative results

None yet.

## Limitations

- No frame has been captured, so pixel content is unknown.
- 437 MHz is not known to be the link rate at 24 MHz.

## R1: the first stream

Image `da1894c0`, package `e3799238`, commit `7d5269ff`, boot `c1ab6349`, one run, as reported by the
custodian. The owner approved the image write, the boot and the stream's effects. Colour bars selected,
stream on for 3 s, status read once a second.

Observed:

- `/dev/v4l-subdev0` appeared, and the sensor bound to the receiver.
- The stream started and stopped cleanly, with no fault, rails off and the ISP domain off afterwards.
- `+0x1d10`, the mux's first debug word, read `7690c01e`, `8690c03c`, `7690c05a`: its low byte moved by 30 a
  second.
- `+0x1d14` and `+0x1d18` read `0a200798` on all three reads. These are 2592 and 1944.
- `+0x1714` read `0x00001014` and `+0x1d08` read `0x00000058`, unchanged on all three, cleared by each read.
- `+0x1d0c`, where the size was expected, and `+0x1730`, where a frame number was expected, read 0.
- The calibration status words read 0. The vendor library treats 0 as a failed calibration and carries on.
- `+0x172c` moved between `01011010` and `01010101`.

Inference:

- The sensor's CSI-2 data is reaching the mux, and 2592 by 1944 is being measured there, at about 30 frames a
  second. This holds with the receiver's analog setup from the library and no per-unit trim.
- The hypothesis's register choice was wrong for size and frame number. The size is seen elsewhere.
- Status bits remain to explain, so "no errors" is not shown. Bit 4 of `+0x1714` looks like a header error
  flag, and three bits of `+0x1d08` look like size checks, which may just be against a configured size that
  is still 0. R2 varies the settle count to separate them.
- Nothing shows the pixels are correct. Nothing has been captured.

## R2: the settle count

Same boot, script `5361e336`, ten streams of about 3 s, as reported by the custodian, under the approval for
R1.

Observed: settle counts 5, 10, 14, 24 and 40, each with the HSRX delay on and off, gave the same picture.
`+0x1714` read `0x00001014`, `+0x1d08` read `0x00000058`, `+0x1d14` and `+0x1d18` read `0a200798`, the low byte of
`+0x1d10` read `3c` after 2 s, and calibration read 0, every time. The top bytes of `+0x1d10` varied, and its second
byte fell to `00` at the last setting, which is not interpreted.

Inference: the receiver takes the link across this whole range, so settle is not critical here and is not
what sets those bits. Whether they are errors stays open. Capturing a frame would answer more than further
status reads.

## C1: one frame to memory

Image `b7b2cbbe`, package `490eea01`, commit `a2462905`, boot `5e582d21`, one run, as reported by the custodian.
The owner approved the write, the boot and the DMA. Before the run the custodian unmounted the data partitions
and set the eMMC read-only, as a precaution against corruption, and treats this boot as suspect.

[`0558`](../../patches/proposals/0558-media-mediatek-mt6797-seninf-DIAGNOSTIC-capture-one-.patch) ran the first CAMSV into a
coherent buffer at `0xfeb00000`, with `larb2` in its reset state and no M4U.

Observed: the capture returned 0 with no fault. All 6298560 bytes kept their fill value, and no guard byte
changed. The generator read enabled, and `CAMSV_INT_STATUS` read 0 with its enable written 0.

Inference: nothing landed in the buffer, and this does not show that nothing was written elsewhere. A likely cause
is in the code: the vendor library gates this DMA behind frame buffer control, which this test left off.
Whether the sensor's data reached the first CAMSV at all was not logged.

## C2: through frame buffer control

Module `5fe9b698`, fresh boot `89e2dfe5`, one run, as reported by the custodian. The owner approved it, and the eMMC was
set read-only first. [`0559`](../../patches/proposals/0559-media-mediatek-mt6797-seninf-DIAGNOSTIC-capture-thro.patch)
added frame buffer control with one buffer.

Observed, with register names from the vendor kernel:

- `CAMSV_TG_DAT_NO` reached `0x4ce2ff`, one short of 2592 by 1944 pixels, and `CAMSV_TG_FRMSIZE_ST` read `0a200799`.
- `CAMSV_INT_STATUS` went through `0x87` to `0x0010040f`: vertical sync, the two generator states, the start of frame,
  and both pass-done bits. `SV_TG_ERR`, `SV_TG_GBERR`, `SV_IMGO_ERR` and `SV_IMGO_OVERRUN` stayed clear.
- `CAMSV_FBC_IMGO_CTL1` read `01408000` on every line, `CTL2` and `CUR_ADDR` read 0, and the CAM mux read `11111110`.
- All 6298560 bytes kept their fill value. No guard byte changed. No fault.

Inference: this shows the sensor's data reaching CAMSV as a full frame with this CAM mux. Which entry matters is still
not separated. The DMA did not write the buffer. The registers are double-buffered, so one frame in single mode may
run before they load, which is what C3 tests. Writes elsewhere are not ruled out.

## C3: continuous

Module `14ebc561`, script `ac9d99a1`, fresh boot `4d00c1ce`, one run, as reported by the custodian. The owner approved it,
and the eMMC was set read-only first. [`0560`](../../patches/proposals/0560-media-mediatek-mt6797-seninf-DIAGNOSTIC-capture-with.patch)
ran the generator continuously for about 264 ms.

Observed:

- All 6298560 bytes kept their fill value. No guard byte changed. No fault, no taint.
- `CAMSV_FBC_IMGO_CTL2` went from 0 to `04000000`. Only its top byte moved. `CUR_ADDR` read 0 on every line.
- The top bytes of `CAMSV_TG_INTER` reached 8, about one step per 33 ms.
- `CAMSV_INT_STATUS` bit 19 was set on exactly the four lines where the top byte of `CTL2` stepped, and clear on the two
  where it did not. The vendor header does not name bit 19.
- `SV_IMGO_ERR` and `SV_IMGO_OVERRUN` stayed clear. `SV_SW_PASS1_DON_ST` appeared only on the first line.

Reading the public vendor kernel's layout for these registers, on the CAM block at the same offsets:

- The top byte of `CTL2` is `DROP_CNT`. `FBC_CNT`, `RCNT` and `WCNT` below it stayed 0.
- In `CTL1`, bit 16 is `FBC_MODE`, which the same kernel reads as queue mode, and the top byte is `SUB_RATIO`. The vendor
  library logs the value it writes there as the subsample.

Inference: the block counted these frames as dropped, and it counted no write. Four drops in eight frames fits a
subsample ratio of 1 skipping every other frame. That is a correction to `0559`, which is wrong in two places: it named
bit 16 a flush and cleared it, where the vendor library sets it and leaves it set, and it wrote 1 to the top byte as a
buffer count. With queue mode off and `FBC_NUM` 0, no buffer was ever available. This also replaces the double-buffer
idea from C2, which C3 does not support. The evidence for no stray writes is these counters, not a check of memory:
the layout comes from the CAM block, and nothing read the rest of memory.

## C4: queue mode and larb2

[`0561`](../../patches/proposals/0561-media-mediatek-mt6797-seninf-DIAGNOSTIC-queue-mode-a.patch) sets `CTL1` the way the
vendor library does. This should make the DMA write for the first time, so it first reads larb2 and refuses to start
CAMSV if `0x380-0x3fc` or `0xf00-0xffc` is non-zero, the check the display path made on larb0 and larb5.

Read step: module `fad7c14c`, script `1e788988`, fresh boot `d9722def`, one run, as reported by the custodian. No DMA ran.

Observed: `0xfc0` read `00003fff`, and nothing else in either window was set. The check refused, as designed, and no
capture ran. No fault.

Inference: `0xfc0` is the larb's MMU enable, per the [M4U and SMI record](../2026-07-12-mt6797-m4u-smi-recovery/results/mt6797-m4u-smi-mainline-design.md)
and the mainline SMI driver. The vendor kernel writes one bit per port, and larb2 has 14 ports, which are the 14 bits
set. So every larb2 port, CAMSV0's among them, goes through an M4U that nothing here has set up. A physical address
would be wrong on this path, and the earlier check would not have made it right. This differs from display: larb0 and
larb5 read zero. Not known: whether `0x3fff` is the reset value or set by earlier firmware, and what the hardware does
with such a write while M4U is off.

C1 to C3 are not explained by this: C3's counters show drops before any write was attempted.

## The display timeouts after C3 and C4

Observed, as reported by the custodian: on the C4 read boot `d9722def`, "vblank wait timed out on crtc 0" and a warning in
`mtk_crtc_atomic_disable` at the first blank after the read, 27 s later, tainting the kernel. Blanks before the read on
the same boot gave none. C3's boot has the same timeout. `mm_smi_common` read `en=0 prep=0` afterwards. The earlier "no
fault" reports for C1 to C4 checked straight after the capture, before any blank, so they did not cover the display.
The C1 and C2 boots were powered off before a blank, so they neither show it nor clear it.

Inference, from the code rather than a read of the gate: my capture path caused this.
[`0558`](../../patches/proposals/0558-media-mediatek-mt6797-seninf-DIAGNOSTIC-capture-one-.patch) enabled and disabled
`CLK_MM_SMI_COMMON`, bit 0 of the MMSYS gate at `0x14000100`. The station has no SMI driver, so nothing counts that
clock while the display relies on the gate the loader left open. The count went from 1 to 0 and closed it.

Other clocks on this path: `cam_*` gates are in CAMSYS, in the ISP domain, so the display does not use them. `mm_sel`, the
parent of most of them, is a plain mux with no gate, and `camtg_sel`'s gate belongs to the sensor clock.

[`0563`](../../patches/proposals/0563-media-mediatek-mt6797-seninf-DIAGNOSTIC-leave-the-sh.patch) stops touching the clock,
reads the gate, and refuses to capture if it is closed. Holding the clock from here instead would close the gate at
unload. A real driver needs a proper owner for this clock.

## C5: CAMSV0 bypasses M4U

Module `edd4aa70`, scripts `ca621f8a` then `2b1d42b8`, fresh boot `be93adeb`, one run each, as reported by the custodian.
The owner approved each step and checked the screen after the first. The eMMC was read-only throughout.
[`0562`](../../patches/proposals/0562-media-mediatek-mt6797-seninf-DIAGNOSTIC-bypass-M4U-o.patch) clears bit 6 of `0xfc0`,
port 6 being `M4U_PORT_CAM_SV0` in the mainline port header, and leaves the other ports alone.
[`0563`](../../patches/proposals/0563-media-mediatek-mt6797-seninf-DIAGNOSTIC-leave-the-sh.patch) leaves the shared gate
alone.

Observed:

- `0xfc0` went from `00003fff` to `00003fbf`, and nothing else in either window was set.
- MMSYS `CG0` read `00110000` at every read, so the SMI common bit stayed clear. Blank and unblank returned 0, with no
  timeouts and tainted 0, before the load, after the set and after the capture. The screen was asked about after the set
  only.
- "0 of 6298560 bytes still fill, 0 guard bytes changed". No fault.
- `CAMSV_FBC_IMGO_CTL2` started at `00000101` (`FBC_CNT` 1, `RCNT` 1) and moved to `01010100`, then `WCNT` stayed 1 and
  `DROP_CNT` rose to 7. `CUR_ADDR` read `feb00000` and then 0.

Decoding the frame, which stays private:

- The whole frame holds two distinct lines, one for the even rows and one for the odd, so no line was corrupted.
- Packing: 10-bit little-endian, 4 pixels in each 5 bytes, stride 3240.
- Eight bars of about 324 pixels, plus 4 pixels at the right edge that differ. Read as the usual white, yellow, cyan, green,
  magenta, red, blue, black, the cell is Gr, R on even rows and B, Gb on odd. That agrees with the vendor driver's Gr first
  pixel. The order of the bars is assumed.

Inference: this is the first frame in memory on mainline. CAMSV wrote one frame and dropped the rest, as queue mode
with one buffer should, and the two faults above were the blockers. Bypass is shown to reach the buffer. Stray writes
elsewhere are not ruled out by this, and the display check is the only evidence on that.

## D1 and D2: the camera on the panel

Module `3e157761`, boot `6a422120`, fresh, no image write, as reported by the custodian. The owner approved each step, and
the eMMC stayed read-only. [`0564`](../../patches/proposals/0564-media-mediatek-mt6797-seninf-DIAGNOSTIC-a-rough-pict.patch)
builds a panel-sized picture from each frame, and a script copies it to the framebuffer: one RGB pixel per Bayer cell, black
level off, a square-root curve, no colour balance or shading correction, and no auto exposure.

D1, colour bars, script `ea49f4bc`, once: all return codes 0, 0 guard bytes changed, no timeouts, tainted 0. The owner: "it
works yes I see the bars". Colour wasn't judged by eye, and the edges were not reported.

D2, the real view, script `8d95fc84`, five stills at default exposure and gain, about 3.8 s each: every capture and copy
returned 0, 0 guard bytes changed each time, and 70 to 130 bytes matched the fill value, which real data would do by
chance. Blank and unblank returned 0, with no timeouts, tainted 0, rails disabled, and MMSYS `CG0` `00110000`. The owner:
"it all worked!!!!". Colour wasn't judged by eye. Orientation, mirroring and exposure were not reported, so nothing here
says the picture was upright or well exposed. No frame was saved.

Limits of this result:

- Debugfs and a script, not a V4L2 capture node. Stills only, with the sensor powered up and down around each.
- CAMSV0 bypasses M4U through a larb2 bit cleared by hand. The other 13 larb2 ports still have MMU enabled.
- Stray writes elsewhere are not ruled out. The evidence is the guard, the counters and a clean display check.
- The SMI common clock has no owner. The capture relies on the loader leaving it open.
- One boot on one unit, with the diagnostics of `0556` and `0558` to `0564` in the module. Status bit 4, the mux status,
  the CAM mux entry and the receiver calibration reading zero remain unexplained.

## N1 and N2: the capture node

- [`0568`](../../patches/proposals/0568-media-mediatek-mt6797-seninf-add-a-capture-node.patch) replaces the debugfs capture with
  a video node and a media graph from sensor to receiver to CAMSV0. It uses vb2-dma-contig and keeps one buffer in frame
  buffer control at a time, because whether the hardware holds more than one address has not been tested. The interrupt
  completes a buffer when the write count moves.
- [`0566`](../../patches/proposals/0566-media-v4l-add-the-MediaTek-packed-10-bit-Bayer-forma.patch) adds a local format code for
  this packing, which is not the MIPI one. The vendor library sets no unpacked mode. The fourcc is not settled upstream, and
  libcamera support for it has not been checked.
- [`0565`](../../patches/proposals/0565-clk-mediatek-mt6797-mm-keep-the-SMI-common-gate-open.patch) marks the SMI common gate
  critical, so a camera consumer can no longer close it behind the display. An SMI driver should own it instead.
- [`0569`](../../patches/proposals/0569-media-i2c-hi556-add-red-and-blue-balance-controls.patch) adds standard red and blue
  balance controls on the sensor's separate gains, for the owner's request that userspace can control colour.
- [`0570`](../../patches/proposals/0570-media-i2c-hi556-write-the-analogue-gain-to-its-own-r.patch) writes the analogue gain at
  `0x0076`. From the source, not yet observed: upstream's 16-bit write at `0x0077` puts the value in the Gr gain's high
  byte, so analogue gain never applies. The vendor driver for this register map uses `0x0076`.
- [`0567`](../../patches/proposals/0567-arm64-dts-mediatek-mt6797-give-the-sensor-interface-.patch) adds SPI 252 and larb2's
  window to the sensor interface node. CAMSV0 still bypasses M4U.

[`cam-view.c`](cam-view.c) streams from the node, checks colour bars line by line, and shows a rough picture on the panel.

N1, boot `68f2ec68`, combined image `c894320e` from `01bbd719` with the camera modules byte-identical to `aae632bb`, script
`aaa10cca`, as reported by the custodian. The owner approved the image write and the eMMC was read-only.

- `/dev/video0`, `/dev/media0`, `v4l-subdev0` the receiver and `v4l-subdev1` the sensor. Format `MBgA` 2592x1944, stride 3240.
- Colour bars: 60 of 60 frames, none with a bad line. Sequence reached 220, so 161 frames were skipped while the tool drew,
  at 7.82 delivered per second.
- SMI count 1 before and after, blank and unblank clean, no timeouts, tainted 0, no fault, no interrupt storm, 232 interrupts.

N2, same boot, five-second runs of a real scene on the panel, all 150 of 150, no fault, tainted 0:

- Default: ran. Which way up was not reported.
- `-g 60`: brighter, by the owner's eye. So the analogue gain has an effect, which fits `0570`.
- `-e 500`: darker, by the owner's eye. The tool's `-f 1` mirror worked.
- `-R 512`: ran, 9.36 delivered per second.

N3, same boot, script `19a4fa96`, a still scene, nothing drawn or saved. Means of the four cell positions, 10-bit:

| Exposure | Run | p00 | p01 | p10 | p11 |
| --- | --- | --- | --- | --- | --- |
| 2000 | Baseline | 83.3 | 80.9 | 74.1 | 83.3 |
| 2000 | Red 512 | 83.4 | 93.5 | 74.1 | 83.3 |
| 2000 | Blue 512 | 83.4 | 80.9 | 80.9 | 83.3 |
| 2000 | Analogue gain 60 | 137.4 | 127.0 | 97.6 | 137.2 |
| 2000 | Baseline again | 83.4 | 80.9 | 74.1 | 83.4 |
| 500 | Baseline | 70.9 | 70.1 | 68.0 | 70.9 |
| 500 | Red 512 | 70.9 | 74.0 | 68.0 | 70.9 |
| 500 | Blue 512 | 70.9 | 70.1 | 70.3 | 70.9 |
| 500 | Analogue gain 60 | 86.2 | 83.3 | 75.5 | 86.2 |
| 500 | Baseline again | 71.0 | 70.1 | 68.0 | 70.9 |

Inference: only p01 answers the red control and only p10 the blue, so the order at upstream's `0x000e = 0x0100` is GRBG as
the driver reports. Red and blue are not swapped. This corrects my reading of the vendor driver's notes on that register.
Analogue gain raises all four, by a similar factor, which fits `0570`. Doubling the balance would imply a black level near
66 to 68, not the 64 assumed, but the levels are low, so that is only a suggestion. This is channel response, and colour
accuracy is unmeasured. There are no guard bytes around these buffers, and stray writes are not
ruled out.

## N4: the flip

[`0574`](../../patches/proposals/0574-media-i2c-hi556-add-a-horizontal-flip-control.patch) adds `V4L2_CID_HFLIP`, writing
`0x000e`. [`0575`](../../patches/proposals/0575-media-mediatek-mt6797-seninf-take-the-sensor-s-flipp.patch) carries the flipped
order through the receiver and node. [`0576`](../../patches/proposals/0576-media-i2c-hi556-LOCAL-mirror-the-front-camera-by-def.patch)
is local: the owner chose mirrored by default and changeable from userspace, while the upstream-bound control defaults off.

Modules from `a203831e`, boot `a41d3aa7`, image `c894320e` with no write, script `f35f7535`, one run, as reported by the
custodian. The owner approved it, and the eMMC was read-only. No fault, tainted 0, no timeouts, blank and unblank clean.

Before the flip existed, on `0x000e = 0x0100`, the owner reported the picture "Upright" in the landscape hold.

The driver's default view: format `MBRA`, 150 of 150 frames, 9.26 delivered per second. The owner: "Mirrored and upright".

Exposure 2000, a still scene, nothing drawn or saved:

| Flip | Format | Run | p00 | p01 | p10 | p11 | Left half | Right half |
| --- | --- | --- | --- | --- | --- | --- | --- | --- |
| Off | `MBgA` | Baseline | 77.6 | 75.9 | 70.9 | 77.5 | 73.1 | 77.9 |
| Off | `MBgA` | Red 512 | 77.5 | 85.2 | 70.8 | 77.4 | 74.9 | 80.6 |
| Off | `MBgA` | Blue 512 | 77.4 | 75.7 | 75.5 | 77.3 | 73.6 | 79.4 |
| On | `MBRA` | Baseline | 75.7 | 77.3 | 77.3 | 70.6 | 77.9 | 72.5 |
| On | `MBRA` | Red 512 | 85.1 | 77.3 | 77.3 | 70.6 | 80.8 | 74.4 |
| On | `MBRA` | Blue 512 | 75.7 | 77.3 | 77.3 | 75.4 | 79.6 | 73.3 |
| Off | `MBgA` | Baseline again | 77.4 | 75.8 | 70.6 | 77.4 | 72.5 | 78.1 |

With the flip on and the node left at GRBG, the stream refused at start with `EPIPE` and delivered no frames.

Inference: bit 8 alone mirrors each line. Red moves from p01 to p00 and blue from p10 to p11, which is RGGB as the driver
reports, and the lines do not swap. The halves swap, which is the measured evidence of the flip, on a dim scene.

## What this does not show

- Colour accuracy. Only channel response is measured, and colour wasn't judged by eye. No colour correction exists.
- A camera application. The format codes are local and libcamera has not been tried; `cam-view` is the only client.
- Frame rate beyond the tool. The sequence count fits about 29 frames a second. Delivered rates of about 8 to 9 are with
  the tool drawing, and one buffer at a time may lose frames on its own.
- Sizes other than 2592 by 1944, buffer import through dma-buf, or `v4l2-compliance`.
- Stray writes. There are no guard bytes, and CAMSV0 bypasses M4U through a larb2 bit. M4U itself is unused, and the other
  13 larb2 ports have MMU enabled.
- Unbinding the sensor and loading it again, which would register the node a second time, is untested. So is unloading
  `mt6797-seninf` with the node in place.
- Suspend, and a second unit. The SMI clock is critical only until an SMI driver owns it.
- Receiver status bit 4, the mux status, which CAM mux entry matters, and calibration reading zero remain unexplained.

## L1: libcamera

libcamera at `be7e83e91348250c015aad6d6f59f1468555bae8` with [`libcamera/mt6797.patch`](libcamera/mt6797.patch) applied:

- `mt6797-seninf` in the simple pipeline, with the software ISP.
- The MediaTek packing as a new format. The software ISP's CPU path turns each line into CSI-2 packing as it copies it, and
  everything after that is its existing code.
- A gain helper for `hi556`, from the vendor driver's formula.

These are local and have not been offered upstream, and the kernel format code is not settled.
[`libcamera/cam-fb.cpp`](libcamera/cam-fb.cpp) shows the camera on the panel through libcamera's API. libcamera sets the sensor's
flip itself, starting from 0, so the local default of on does not apply under it, and the tool asks for a mirrored picture
by its orientation setting. The station needs a DMA heap for the software ISP, in the camera fragment, which needs a new image.

Image `aac84ef4` from `ac950a5e`, boot `8ad50648`, script `410721d2`, as reported by the custodian. The owner approved it, and
the eMMC was read-only.

Observed: libcamera listed the camera and configured 1296x972 XRGB8888, mirrored. It reported its input as 2592x1444. No frame
arrived: "timed out at frame 0". 18 warnings at `v4l_enum_fmt` tainted the kernel, 512. Blank and unblank stayed clean, with
no timeouts and no fault. The boot is treated as suspect.

Causes, from the source, three of them mine:

- The warnings: my format descriptions in `0566` were longer than the 31 characters the ioctl holds. `cam-view` never enumerates
  formats, so N1 to N4 did not reach it.
- The timeout: libcamera starts the stream before queueing. vb2 then reports streaming while handing over the first buffer,
  just before `start_streaming`, so `0568` enqueued it with the block off and clocks gated. That address was lost and every
  frame would be dropped. Inferred: no status line ran to show it. `0578` keeps its own flag.
- The `PISP1` label on the input: my `MTISP` packing took the value 3, which `PISP1` already has. Now 5.
- The 2592x1444 input: not a fault. The software ISP's output must be smaller than its input, so 1296x972 did not fit that
  mode and libcamera chose a larger one. `cam-fb` now asks for 1280x960.

## L2: libcamera streams

Modules from `d060cfa8` with `0578`, fresh boot `a09c7951`, image `aac84ef4` with no write, script `3daeff10`, bundle `31c70755`,
as reported by the custodian. The owner approved it, and the eMMC was read-only.

Observed:

- `cam -l` listed `hi556`. The tool's 1280x960 picture took 150 of 150 frames in about 8 s, about 19 a second.
- No warning, no timeout, tainted 0, blank and unblank clean.
- Exposure 33282 and analogue gain 16 on every report. That is about one frame time and the gain helper's maximum, so auto
  exposure sat at both limits for the whole run. The scene was dim: N3's baseline at a near-full-frame exposure was 10 to 20
  counts above black. Colour gains came with 2 of 10 reports, near 1.4 and 1.8.
- The owner reviewed the picture: "reviewed and ok".
- At exit, libcamera logged that the media device was removed while still in use.

Not shown: whether auto exposure leaves its limits in bright light. A bright-light run was offered and closed without running,
so this stays open. Colour accuracy is unmeasured. libcamera's warnings ask for a rotation control, a location, static
properties and a tuning file for `hi556`, none of which exist yet. The libcamera changes are local.

## L3: the camera in qutebrowser

2026-12-13, image 159, boot `af90d742`, on the charger. The modules now load at boot, and the capture node is `/dev/video1`.
The system side is in [gemini-pda-arch](https://github.com/ixoo/gemini-pda-arch): `libcamera-mt6797` (libcamera 0.7.2 with
`libcamera/mt6797.patch` refreshed) and `gemini-base` 88.

Observed, libcamera alone, `cam` writing XRGB8888 converted on the processor with eight cores on:

| Size | Frames a second | Processor time |
| --- | --- | --- |
| 640x480 | 30 | 1.7 s in 5.3 s |
| 1280x720 | 30 | 5.0 s in 5.8 s |
| 1280x960 | 15, at times 30 | 6.5 s in 7.5 s |

- libcamera 0.7's GPU converter rejects the MediaTek packing, and libcamera then offers raw frames only. The package leaves it out.
- **PipeWire route: fails.** With `pipewire-libcamera` and the camera portal, PipeWire listed `hi556`. With
  `WebRtcPipeWireCamera` on, QtWebEngine (qt6-webengine 6.140.0) never called the portal; its enumeration hung until its
  video capture service was reported crashed. The cause was not looked for, and those packages were removed.
- **V4L2 route: works.** QtWebEngine finds no webcam format on the raw node. Under libcamera's V4L2 shim (`libcamerify`) it
  lists one camera.

A local test page opened the camera and sent it to itself over WebRTC, encoded in software (libvpx):

| Cores on | Asked for | Shown a second | Encoded a second |
| --- | --- | --- | --- |
| 1 (screen off) | 640x480 | 10 to 20 | 4 to 6 |
| 10 | 640x480 | 30 | 29 to 30 |
| 10, with a muted microphone track | 1280x720 | 31 | 30, at 1280x720 after about 16 s of bandwidth ramp |

- Started from the desktop with the packages installed, qutebrowser asked before giving the page the camera, and the page then ran.
- The browser asked Noctalia to keep the screen on ("Video Wake Lock"), so the cores stay on in a call.
- With the browser open and the camera unused, the sensor and receiver stayed runtime suspended.
- Hardware video decoding still works under the shim: 46 and 51 late frames of 360, against 49 without it. One
  `mt6797-vdec: decode timed out` was logged around these playback runs; which run, and why, is unknown.
- No camera error and taint 0. The picture was upright. No frame was kept.

Not shown: sound, since the microphone was muted in PipeWire throughout; a call with another person or on a public service, left and right, use on battery (eight cores, balanced
profile), suspend while streaming, colour accuracy, or a name better than the device-tree path that pages show for the camera.

## L4: a real call, and colour

Same boot, 2026-12-13. The owner made a video call from qutebrowser on the charger: the other person saw and heard them. The
picture was "all greyscale".

During the call the kernel logged four `panfrost: gpu sched timeout` lines between 6210 and 6215 s, with no taint and no
lasting fault. Their cause is unknown
([GPU record, run 24](../2026-11-02-mali-t880-first-job/README.md#run-24-2026-12-13-image-159-boot-af90d742-job-timeouts-in-a-video-call)).

Observed:

- The sensor's colour bars came through libcamera as pure cyan, green, magenta and red, so the colour filter order is right.
- Raw averages at 6 lines of exposure: 64.1 to 64.2 at gain code 0, 65.3 to 66.3 at 240. The black level is 64 of 1023.
- `hi556` had no black level in our helper and no tuning file, so libcamera guessed the level and applied no colour matrix.
- The camera faced a laptop screen showing 16 flat sRGB colours besides black, at fixed exposure and gain, reading raw averages
  of the frame's centre less the black frame. The screen's white fell by 16 percent between the first and last reading, so the first
  was dropped and each colour was fitted with its own scale.

The fitted matrix, after white balance (red 1.79, blue 1.48), with rows summing to 1:

| | R | G | B |
| --- | --- | --- | --- |
| R | 1.6347 | -0.6904 | 0.0557 |
| G | -0.2428 | 1.5176 | -0.2748 |
| B | 0.0509 | -0.5982 | 1.5473 |

Before it, the coloured patches had about half to two thirds of their target chroma. On the same patches, the error in CIELAB a*b*
fell from 70 to 1 for green, 69 to 1 for blue, 49 to 21 for red and 11 to 2 for a skin tone. These are the patches it was
fitted to, so this is the fit's residual, not an independent test.

With `libcamera-mt6797` 0.7.2-2, which has both, six stripes on the same screen came out more saturated through the whole
chain (green 0.27 to 0.58, yellow 0.31 to 0.50, blue 0.36 to 0.45), with libcamera's own white balance and the room in view.
1280x720 still ran at 30 frames a second on eight cores. Only averages were kept, no frame.

Not shown: colour under daylight or room lamps, since one screen gave one light; lens shading; noise; a second unit.

## L5: white balance and exposure

Same boot, 2026-12-13, on the charger. The owner found the L4 colours "much better" but not right, in a dark room with only a
laptop screen lighting the scene. The camera faced that screen from about a hand's width. White was repeated after every third
colour and stayed within 0.2 percent. Only averages were kept, no frame.

Raw averages of the frame's centre, 21 chart colours, six skin tones and six saturated colours, at fixed exposure and gain:

- Grey and near-white patches need gains of 1.58 for red and 1.64 for blue. Full white on that screen needs 1.71 and 1.59, so
  white was a poor reference in L4.
- A new matrix, fitted in CIELAB with the skin tones counted twice and the three primaries at about a third:
  `1.4194 -0.4855 0.0661 / -0.3229 1.5130 -0.1901 / -0.0165 -0.5706 1.5871`. The mean a*b* error over those colours, balanced on the
  greys, is 2.3, against 3.8 for the L4 matrix and 5.3 for the L4 matrix balanced on white. For the skin tones the two
  matrices are equal (1.6). This is again the fit's residual.

So the matrix was not the main fault. Through the finished 1280x720 picture, the centre of the frame read:

| Screen | L4 settings | 0.7.2-3 |
| --- | --- | --- |
| Skin tone `c68863` (198, 136, 99), oval on mid grey | 230, 203, 173 | 221, 172, 134 |
| Skin tone `f1d1b8` (241, 209, 184), oval on mid grey | 254, 254, 249 | 219, 196, 176 |
| Skin tone `8d5524` (141, 85, 36), oval on mid grey | 163, 131, 91 | 176, 122, 77 |

- **White balance.** libcamera's software converter makes the picture's average grey, so a face turns the picture blue and loses
  its own colour. The package now uses the geometric mean of that gain and the measured neutral one. This is a compromise: it
  halves the error from a coloured scene, and leaves half of a warm lamp's cast.
- **Exposure.** It aimed at half of full scale before gamma, so a light face clipped to white. The target is now 1.7 on its scale
  of 1 to 5 instead of 2.5. 1.5 gave the same picture, 2.0 a brighter one.

Both are settings in the sensor's tuning file, in `libcamera-mt6797` 0.7.2-3. The test call still encoded 29 frames a second at
1280x720 on eight cores.

Still seen: on a flat grey screen the centre reads reddish (189, 182, 175) and the left edge blue (116, 130, 144), so colour and
brightness change across the frame. The lens and the screen's viewing angle were not separated. Skin tones are still paler
than their targets.

Not shown: daylight or room lamps, and the picture in a call with another person.

## L6: red and blue were swapped in the browser

Same boot, 2026-12-13. After L5 the owner compared a test call with a phone photo of the same scene: navy blue parts were
orange-brown in the call, and a warm ceiling was blue.

The sensor's "100% Colour Bars" test pattern, at 1280x720, read in eight places:

| Path | Order seen |
| --- | --- |
| libcamera's `cam`, as XRGB8888, BGR888 and RGB888 | white, yellow, cyan, green, magenta, red, blue, black |
| A page in qutebrowser, camera and received video | white, cyan, yellow, green, magenta, blue, red, black |
| The same page with the fix | white, yellow, cyan, green, magenta, red, blue, black |

The browser takes `V4L2_PIX_FMT_RGB24` from libcamera's V4L2 shim, which holds red first as V4L2 defines it, and reads it as blue
first. The fix is local: with `LIBCAMERA_V4L2_SWAP_RGB24` set, the shim (`libcamera-mt6797` 0.7.2-4) swaps the two 24-bit formats, and
the qutebrowser wrapper (`gemini-base` 89) sets it. Other programs see no change. Chromium's source was not read.

This corrects L3 to L5: every picture in a page until now, the first real call included, had red and blue swapped. L4 and L5
measured colours with `cam`, before the fault, so their matrix, white balance and exposure figures stand, but they say
nothing of what a page showed. The L4 colour bar check also used `cam`.

The test call then encoded 26 to 29 frames a second on eight cores, with taint 0. Not shown: the fixed colours in a call with another
person.

## L7: the lens, the shadows and the factory's tuning

Same boot, 2026-12-13, on the charger. After L6 dark areas were still hazy, and greenish towards the edges.

**Dark level.** With the camera covered, raw averages were 64.1 at gain code 0, 64.2 at 112 and 64.3 at 240. The level of 64 is right, and
the finished picture was black.

**Lens.** Raw averages in 16 by 9 cells through white paper held on the camera, facing a white screen, then with the Gemini turned
half round. The colour ratios of the two agreed within about 5 percent everywhere, and their geometric mean gives, against the centre:

| | Left and right edges | Corners |
| --- | --- | --- |
| Green light | 0.39 to 0.50 | 0.32 to 0.42 |
| Red to green | 0.86 to 0.87 | 0.86 to 0.88 |
| Blue to green | 1.02 to 1.05 | 1.04 to 1.07 |

The colour matrix exaggerates that loss of red in dark areas.

**Factory tuning.** Read from the retained 64-bit `libcameracustom.so`, without running it or booting Gemian. It holds separate tables
for the sensor IDs `0x0556` and `0x0557`; ours reads `0x0556`. The tables stay private. What they show:

- Eight colour matrices. The first scores a mean a*b* error of 3.7 on the L5 chart readings, against 2.3 for ours, which was fitted
  to them. The two were made independently. Which light each matrix is for is inferred.
- White balance gains for several lights. From lamp to daylight red and blue trade off, and their product stays between 2.5 and 3.0.
  Our measured neutral gives 2.6.
- An automatic exposure target of 47 of 255.
- A contrast curve with a toe: 1 percent of light comes out near 5 percent, where a plain 2.2 gamma gives 12.
- Lens tables, packed, not decoded.

**Changes**, in `libcamera-mt6797` 0.7.2-7, with our own measured numbers and no table of the factory's:

- Lens shading: the whole colour shift and half of the darkening, in stops, as a polynomial in the squared distance from the centre. On a live
  scene a first version gave the edges gains of 1.76 to 1.78 in red, 1.49 to 1.55 in green and 1.43 to 1.44 in blue, close to
  the fit. The final one uses vector instructions and matched the first within 1 of 255 levels on random input.
- A gamma of 3.9 with a toe at 0.07, which has the shape of the factory's curve.
- The white balance moves only between warm and cold, still half of the way. The exposure target is 1.5 instead of 1.7.

| Time to convert a 1280x720 frame | |
| --- | --- |
| Before lens correction | 22.6 ms |
| First version | 35.2 ms, and the call fell to 13 frames a second |
| Final version | 22.9 ms |

The owner, looking at a test call in the same room: "much better the colors look correct now".

**The call's size.** It starts at 640 wide while the browser estimates bandwidth, and reaches 1280 within 30 s. After 45 s the browser
gave "cpu" as its reason to go down to 960: encoding went from 23 to 36 ms a frame as the SoC reached 76 C, at 20 to 24 frames a
second. An earlier call was at 320 after five minutes. The encoder is software (libvpx).

Not shown: daylight, a warm-light matrix of our own, noise reduction, a second unit, the final colours in a call with another person.
