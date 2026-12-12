# Experiment: MT6797 M4U and SMI recovery

## Record

| Field | Value |
| --- | --- |
| ID | `2026-07-12-mt6797-m4u-smi-recovery` |
| Status | `inconclusive` for mainline runtime; source, live, and port contracts recovered |
| Subsystem | MT6797 multimedia IOMMU and Smart Multimedia Interface |
| Device variant | Gemini PDA running Gemian |
| Date | 2026-07-12 |
| Investigator | Repository maintainer with Codex assistance |

## Question

What exact M4U, SMI-common, larb, port, clock, power-domain, and fault-ID
contract must Linux 7.1 model before multimedia DMA consumers can safely be
enabled on MT6797?

## Provenance and environment

- Exact Gemian GPL tree: the vendor's kernel, paths below
  the vendor's `mt6797` code and the vendor's `smi` code.
- Planet board tree: the vendor's kernel.
- Mainline comparison: checksum-verified Linux 7.1.3 source prepared by the
  repository workflow.
- Live target: Gemini PDA running its current Gemian kernel; unique device
  identifiers are excluded.

## Safety assessment

The collector's default path reads kernel-exported state only. The optional
`--read-registers` path was audited against the exact downstream
`m4u_debug.c` and MT6797 `m4u_hw.c`: reading the debugfs file performs ordinary
32-bit reads from M4U offsets `0x000` through `0x17c` and logs them. Because
that vendor log level is disabled on the target, the same opt-in path performs
twelve targeted ordinary reads in that audited range. It also reads always-on
INFRACFG_AO `REG_INFRA_MISC` at `0x10001f00`. It does not write a register,
issue a TLB read-entry command, or change a clock or power state. Neither path
attaches or detaches an IOMMU consumer.
Private raw output is retained below the Git-ignored
`artifacts/device-inventory/` tree.

## Associated code

- [`scripts/collect-live-m4u-smi.sh`](scripts/collect-live-m4u-smi.sh) collects
  interrupts, resources, IOMMU groups, bindings, runtime-PM state, clocks,
  device-tree identities, and matching kernel messages.
- [`scripts/compare-port-table.py`](scripts/compare-port-table.py) mechanically
  compares every downstream port name and larb/port tuple with the proposed
  DT binding header and checks compact-ID uniqueness.
- [`scripts/analyze-mt6797-m4u-smi-contract.sh`](scripts/analyze-mt6797-m4u-smi-contract.sh)
  records vendor/Linux source hashes, bounded M4U/SMI register-generation
  anchors, and the MT8167-versus-MT8173 larb-register distinction before
  running the port comparison.
- The source-backed mainline boundary is recorded in
  [`results/mt6797-m4u-smi-mainline-design.md`](results/mt6797-m4u-smi-mainline-design.md).
- The default collector requires no arguments. `--read-registers` opts into
  the audited read-only M4U register snapshot. Root access improves debugfs and
  kernel-log coverage but does not change either path's read-only behavior.

## Procedure

1. Audit every collector input against the script and confirm it is read-only.
2. Run the collector as root on the authorized Gemini and retain raw output
   privately.
3. Compare live bindings with the two pinned downstream trees.
4. Derive the smallest Linux 7.1 platform-data and device-tree contract.
5. Validate bindings, objects, DTBs, and the canonical patch-series build.

## Observations

The normalized live capture is committed as
[`results/runtime-summary.txt`](results/runtime-summary.txt). Private captures
are retained at `artifacts/device-inventory/20260712-live/m4u-smi.txt`,
`m4u-smi-registers.txt`, `m4u-smi-registers-v2.txt`, and
`m4u-smi-registers-v3.txt`, with SHA-256 values
`8ada54423c0a830ad03beffebbe38d39d0585ef5c7261f3999bf3d116b3de1a6`
`b8d385596928ca792bd5f106ddc490a0f14efc7322d16fffeddf6861993fff54`,
`f82b8b7b921033939fb2f55128b85dd8f68d7948a383fef0315e594dfeb6df2f`,
and `cf890abac1db39cf04f7b0705b9fadbe1a313fc2bc94577f0d98f6ceacb68254`.

Source analysis has established one M4U at `0x10205000`, IRQ SPI 156
level-low, one shared translation domain, seven larbs, and 71 named ports.
Larb0 routes to internal M4U slave 1; larbs1 through 6 route to slave 0. The
fault transaction ID is `(larb << 7) | (port << 2)`, which matches the
generation-two format already decoded by the upstream driver.

The seven larb bases are `0x14020000`, `0x16010000`, `0x1a001000`,
`0x17001000`, `0x12002000`, `0x14021000`, and `0x15001000`; SMI common is at
`0x14022000`. The live platform devices match all eight addresses. Linux IRQ
188 is the expected SPI156 plus the GIC SPI base; it had zero interrupts at
capture. The vendor stack exposes no IOMMU groups.

All nine SMI/larb gate clocks used by the topology were prepared once by the
vendor M4U driver and disabled at capture. They reported 325 MHz except the
VDEC engine clock, which is a separate 338 MHz gate. No distinct M4U block
clock exists in debugfs. This agrees with the downstream `m4u_clock_on()`
being a no-op and rejects the upstream `HAS_BCLK` flag for MT6797.

The audited debugfs register read produced no output because `m4u_dump_reg()`
logs through a disabled vendor information level. No log level was changed.
This is a negative result, not a zero-valued register snapshot.

## Analysis

The register layout matches the older generation-two M4U family: generation-1
invalidate select, legacy IVRP encoding, the `STANDARD_AXI_MODE` register at
`0x48`, and the older fault-ID layout. The source-backed IOMMU flags are
`HAS_4GB_MODE`, `RESET_AXI`, `HAS_LEGACY_IVRP_PADDR`, and
`MTK_IOMMU_TYPE_MM`, with invalidate select at `0x38`; `HAS_BCLK` and
`TF_PORT_TO_ADDR_MT8173` are false. The latter is important: MT6797 programs
the generic translation-fault protection value `2 << 4` (`0x20`), whereas the
MT8173-special path writes `0x50`.

The MT6797 M4U source's larb MMU-enable register is `0xfc0`; Linux's existing
MT8167 SMI helper writes that same offset, while the MT8173 helper writes
`0xf00`. The dedicated MT6797 compatible therefore reuses the MT8167 helper,
not the superficially similar MT8173 record. The full source comparison and
bring-up boundary are in the [mainline design result](results/mt6797-m4u-smi-mainline-design.md).

A direct read of always-on INFRACFG_AO offset `0xf00` returned `0x6d403a00`.
Bit 13 is set, directly confirming the upstream `HAS_4GB_MODE` detection path
on this Gemini rather than inferring it from installed RAM size.

Targeted ordinary M4U reads also reproduce the vendor initialization contract:
invalidate select is `3`; standard AXI and DCM-disable are zero; control is
`0x22`, containing the generic `0x20` fault-protection selection; write-length
bit 5 is clear; and the legacy coherence/in-order/table-walk trio is exactly
`3`, `0`, `0`. L2 interrupt enable is `0x6f`, main fault status is zero, and
the vendor main interrupt mask is `0x003fffff`. The IVRP value is deliberately
excluded from normalized evidence because it derives from a live allocation
address.

This evidence adds `WR_THROT_EN` and a narrowly scoped legacy-misc flag to the
MT6797 record. The latter makes mainline reproduce the three explicit vendor
writes at offsets `0x80`, `0x84`, and `0x88` rather than relying on reset state.

MT6797 differs from existing upstream SMI records in its seven-larb topology,
larb MMU-enable register at `0xfc0`, and SMI common bus-select value `0x1554`.
The latter assigns the seven two-bit route fields exactly as initialized by
the SMI_EV vendor configuration; it must not be replaced by MT6795's one-bit
larb0 mask.

Linux 7.1 lacked CAM and MJC clock providers, blocking honest runtime-PM
descriptions for larb2 and larb4. Patches 21 and 22 add the public binding IDs
and compact gate drivers. Both objects build with `W=1`, and the focused clock
schema passes. This is compile validation only.

Patches 23 through 25 add the complete 71-port header, dedicated M4U/SMI
platform records, and disabled seven-larb SoC topology. The mechanical port
comparison passes with 71 unique DT IDs and independently recovers 63 ports
on downstream slave 0 plus the eight larb0 ports on slave 1. Both modified
driver objects compile with `W=1`; focused bindings and all three MT6797 DTBs
validate. Runtime support remains unproven because the fabric stays disabled.

The complete series builds as the checksum-clean package
`linux-7.1.3-gemini-56ac63222f6f`. Its patch-set SHA-256 is
`56ac63222f6f4c8e6460b302ffd1f116af47c3e41cd47e5595e5185ce86ab6bd` and
configuration SHA-256 is
`a393c946209c69a7678ab133e55543798470bb4af86efbfc4ce74448b77da04e`.
The packaged `Image` SHA-256 is
`0719316f6a8b8636704ddccee3da3e7f00b8188ad81ac90cf523f01be85627b9`,
and the Gemini DTB SHA-256 is
`9cd8a99a8f0b8d3f43147cb806d7d6895be2917ff5acffbe897b7c7c5985f969`.
All package manifest checks pass after export to the host's ignored artifacts
tree.

## What the display's swiotlb lines are (2026-12-10)

Observed on the station, image 146 (Linux 7.3.8), boot `781f7f5c`; the
same lines appear on the 7.1.3 images.

- The station runs the display without the M4U: `m4u` stays disabled,
  `CONFIG_MTK_IOMMU` and `CONFIG_MTK_SMI` are off in the station display
  fragment, and the station board tree deletes `iommus` from `ovl0`,
  `ovl0_2l`, `ovl1_2l` and `rdma0`. `/sys/kernel/iommu_groups` is empty.
- mediatek-drm uses `ovl0` as its DMA device with the default 32-bit mask.
  RAM runs to `0x13fffffff`, so 1 GB of it is above 4 GB.
- `mediatek-disp-ovl 1400b000.ovl: swiotlb buffer is full` was logged 9
  times in the first minutes, for 0.5, 2, 8 and 9 MB. Those are imports of
  panfrost-exported client buffers into the display: dma-buf debugfs shows
  the four panfrost buffers with no device attached, while the display's
  own five buffers are attached to the GPU.
- The display scans out one plane: plane-0 holds Umbriel's 1080x2160 XR24
  buffer allocated through mediatek-drm; plane-1 to plane-5 are unused.

Reading: Umbriel tries to put client buffers straight on the display, the
import fails, and it composites them with the GPU instead, which works.
Without an IOMMU the display can only scan out physically contiguous
buffers below 4 GB. A GPU buffer is scattered pages, so the import would
fail even below 4 GB; above 4 GB it fails first in swiotlb, whose bounce
slots take at most 256 KB, and that is the logged line. Nothing is shown
wrong on screen. What is lost is direct scanout and the overlay planes:
every frame is composited by the GPU. Enabling the M4U for the display
would give those back; it is the first runtime use of this record's
driver and has not been tried.

## The display behind the M4U: first runtime test (predeclared 2026-12-10)

**Change.** Patch 1037 adds the `mt6797-gemini-pda-station-m4u` board tree:
the DVFS station with `m4u`, `smi_common`, `larb0` and `larb5` enabled, and
the M4U ports given back to `ovl0`, `ovl0_2l`, `ovl1_2l` and `rdma0`. The
SMI nodes name no power domain, as the display blocks already do, so the MM
domain stays as the loader left it. The station display fragment builds
`mtk-smi` and `mtk_iommu` as modules. They are not packed into the RAM root,
so nothing loads them at boot; every other station tree keeps the nodes
disabled. `CHECK_DTBS` trades the four "`iommus` is required" warnings for
three "`power-domains` is required" ones on the SMI nodes; both modules
build with `W=1` and no warning.

**Candidate.** The `mt6797-a53-station-dvfs` package from the commit that
adds this section, composed as image 146 but with
`STATION_DTB=mt6797-gemini-pda-station-m4u.dtb`. Image 146 stays the
fallback.

Built: job `c7aa39eb…-mt6797-a53-station-dvfs-m1` (after `c7aa39eb` let the
M4U module select its page-table format, which the GPU fragment had turned
off), package `linux-7.3.8-gemini-11fba38e…`, checksums verified.
**Image 147**, boot2 `91b764566742c93e6e29688e793e3b2f2dd2798bc6db1c3d405827b6cb5ae997`,
13,121,536 bytes, the same packed module set as image 146.

**Hypothesis.** With the M4U translating the display's reads, mediatek-drm
binds, the panel keeps showing a picture, and client GPU buffers can be
imported for scanout.

**Procedure** (one boot, owner selects boot2):

1. At boot `display-start` should report `no-card`: the display blocks
   wait for the IOMMU. The loader's picture and simplefb stay; the card root
   comes up without a DRM device. USB SSH is the control path.
2. Copy `mtk-smi.ko` and `mtk_iommu.ko` from the package and `insmod` them
   in that order. Read `dmesg` for the M4U and larb probe, any translation
   fault, and the deferred OVL probe completing; `/dev/dri/card0` and the
   console on the DRM framebuffer.
3. Remove `/mnt/data/native-display-loading`, which the `no-card` boot
   leaves, so the next boot loads the display as usual. Restart the
   compositor's session.
4. Read `/sys/kernel/iommu_groups`, the dma-buf attachments, the plane
   state and the `swiotlb buffer is full` count.

**Readings.**

| Observation | Reading and next step |
| --- | --- |
| Card appears, picture correct, at most a few faults at the takeover | The M4U works for the display; next, load it at boot |
| Card appears, repeated faults or a wrong picture | Port, larb or 4 GiB-mode error; capture `dmesg`, write image 146 back from the station |
| No card, no fault | Probe ordering or larb binding; read the deferred-probe list |
| Hang | Power-cycle; the image still loads nothing at boot, so boot2 comes back without the M4U; write image 146 back |

**Video comparison, once the display runs behind the M4U.** The same
1080p30 clips (10 s, fullscreen, VA-API with CPU detile unless noted),
repeated on image 146 and on the M4U image in one session each, so that
only the display path differs:

| Row | Earlier result | Source |
| --- | --- | --- |
| mpv default (`gpu-next`, high-quality scalers) | 145 to 149 of 300 dropped | [Arch root, gemini-base 58](../2026-11-06-gemini-arch-root/README.md#mpvs-fast-profile-by-default-gemini-base-58-2026-11-12) |
| mpv `profile=fast` (the default since gemini-base 58) | 1 to 2 dropped; GPU fragment time 5.4 s per 7 s | same |
| mpv `--vo=dmabuf-wayland` | 1 dropped; BT.601 colours | same |
| zero-copy H.264, HEVC, VP9 (patched Mesa overlay) | 140 to 147 dropped, CPU idle 79 to 81 % | [video codec V20](../2026-11-09-mt6797-video-codec/README.md#v20-result-zero-copy-with-patched-mesa) |
| qutebrowser, VA-API | H.264 36, VP9 24 dropped | [video codec V18](../2026-11-09-mt6797-video-codec/README.md#v18-result) |

Each run reads dropped frames, CPU idle, Panfrost fragment time from
`fdinfo`, which planes carry a framebuffer, and the `swiotlb` count. The
earlier rows ran on 7.1.3 images, so image 146 is the baseline, not them.

### Result (boot `611b5b2c`, image 147, 2026-12-10, owner-approved)

Observed:

- **Baseline first.** On image 146 (boot `781f7f5c`) the video rows ran
  three times; the third, with Panfrost `profiling` on and each GPU client
  counted once, is the baseline below. The swiotlb count rose by 12 over
  the five rows. Raw output is private (`artifacts/card-32/vcmp-img146*.txt`).
- **The boot did not wait.** `display-start` loaded the display, the four
  display blocks returned `-EPROBE_DEFER` at 13 s, and at 23.5 s
  mediatek-drm bound them without the M4U: the deferred-probe timeout let
  them give up on the optional IOMMU. The desktop came up in bypass, as on
  image 146. So reading row 1 of the table did not happen as predicted.
- **Modules by hand.** `mtk-smi` probed SMI common, larb0 and larb5;
  `mtk_iommu` bound both larbs. The bound display blocks stayed in bypass.
- **Reload.** The display record's T4 reload: `gemini-session@julien`
  stopped, `rmmod mediatek_drm` (refcount 0), `insmod`. The four display
  blocks joined IOMMU group 0, the console moved to the DRM framebuffer,
  the panel answered, and the session restarted with Umbriel and Noctalia.
  Each block logged `late IOMMU probe at driver bind` (a `WARNING`, taint
  `W`), since it had bound once without an IOMMU.
- **No translation fault:** the M4U interrupt (SPI 156) stayed at 0
  through the reload and the five video rows.
- **Imports work.** Four panfrost-exported buffers are attached to
  `1400b000.ovl` (none on image 146), and no swiotlb line was logged during
  the video rows.
- **Still one plane.** plane-0 holds Umbriel's buffer at rotation 0; the
  other five stay empty. Umbriel's output is set to `transform = "90"`.

| Row (10 s, 1080p30, fullscreen) | Dropped, 146 → 147 | Compositor GPU, 146 → 147 | mpv GPU first 9 s, 146 → 147 |
| --- | --- | --- | --- |
| H.264, `profile=fast` | 1 → 3 | 2.03 → 2.02 s | 1.86 → 1.48 s |
| HEVC, `profile=fast` | 7 → 2 | 2.02 → 2.03 s | 1.86 → 1.86 s |
| VP9, `profile=fast` | 13 → 3 | 1.97 → 2.02 s | 1.85 → 1.86 s |
| H.264, `profile=high-quality` | 148 → 148 | 2.94 → 1.05 s | 6.27 → 6.61 s |
| H.264, `--vo=dmabuf-wayland` | 4 → 17 | 6.03 → 6.57 s | 0 → 0 |

CPU idle was within one point between the images in every row. The
compositor figure covers each run's whole window (about 10 to 13 s).

Analysis:

- The M4U translates the display's reads with no fault, so the MT6797
  M4U and SMI records work for the display ports: the first runtime use of
  this record's driver [O].
- Performance is unchanged within the run-to-run spread (the image 146
  reruns alone ranged 1 to 6, 7 to 30 and 11 to 13 dropped in the first
  three rows) [O]. The reason is the output rotation [I, strong]: the panel
  is portrait and the desktop landscape, so every frame needs a 90°
  rotation, and the OVLs scan out at 0° or 180° only. A client buffer can
  be imported now, but never shown as it is, so Umbriel composites every
  frame with or without the M4U. On image 146 the swiotlb lines were the
  failed attempts; on image 147 the attempts import and are then not used.
- What the M4U does give: scanout buffers no longer need contiguous memory
  below 4 GiB, so the display's 512 MiB CMA pool becomes optional; and the
  swiotlb failures are gone. Neither was measured as a performance change.

Conclusion: `confirmed` for the display behind the M4U on this unit
(display ports of larb0 and larb5, image 147, loaded after boot). Not
shown: loading it before the display at boot, suspend and resume with it,
and any other larb.

## The M4U at boot (image 148, predeclared 2026-12-10)

Direct scanout of fullscreen video is now the card's default (owner, 2026-12-10), and
it needs the display behind the M4U: without it every scanout attempt is a failed
buffer import. On image 147 the display bound without the M4U and needed a reload.

**Change.** `display-start` loads `mtk-smi` and `mtk_iommu` right after
`clk-mt6797-mm` and before `mtk-mmsys` and mediatek-drm, and keeps going if either
fails (the display then binds without the M4U, as before). `compose-station.py`
packs both modules. The kernel package and board tree are image 147's.

**Candidate.** Image 147's package and parent RAM root with this RAM-root change,
`STATION_DTB=mt6797-gemini-pda-station-m4u.dtb`: **image 148**, RAM root
`57f419c9…`, boot2 `5f446f07d31fde6f0ad2005a61b1f0b9169fcbf1f7b80e672fac9f74835c5c59`,
13,133,824 bytes. Image 147 stays the fallback.

**Hypothesis.** The four display blocks join IOMMU group 0 at their first bind:
no `-EPROBE_DEFER` wait, no `late IOMMU probe` warning, no taint, and the session
starts with direct scanout available.

**Unique observation.** The kernel log between `display-start` and the session:
deferrals, IOMMU groups and warnings; then `umbriel outputs` with a fullscreen mpv.

**Branches.**

- Groups at first bind, no warning: the M4U at boot works; then check a suspend
  and resume with the cable out.
- Deferral or a bind without the M4U: the SMI or M4U did not probe in time; read
  their probe order before changing anything.
- No picture: if the station's USB SSH answers, write image 147 back with
  `flash-boot2` and power off; otherwise recover through Gemian's reviewed guard.

**First boot (`b781f66f`, image 148).** Boot2 read back `5f446f07…`, the kernel
untainted. The display bound without the M4U as on image 147: the four blocks
deferred from 13 s, `mtk_smi` and `mtk_iommu` were never loaded, and no IOMMU
group exists. Cause: on the card root the display is started by gemini-base's
`gemini-display.service`, which runs the card's own copy of `display-start`, and
gemini-base 77 was built before the script changed. The RAM root's copy is not
the one that runs there. gemini-base 78 carries the current script; the modules
were already in the card's module directory. Not a negative result for the
change itself: retest on the next boot.

**Second boot (`135084ab`, image 148, gemini-base 78).** Observed:

- `mtk_smi` and `mtk_iommu` loaded from `display-start`; the M4U bound both larbs
  at 13.02 s, and the four display blocks joined IOMMU group 0 at 13.01 s and bound
  at their first probe (13.25 to 13.27 s). No `late IOMMU probe` warning; taint 0.
- Seven M4U faults during the handover, all larb 0 port 0 (OVL0) reading
  `0x7e00e000` to `0x7e478000`, between 13.250 and 13.264 s, then none: the overlay
  was still scanning the loader's splash framebuffer (`0x7dfb0000`, 1080x2160)
  when its port switched to translation, and that region is not mapped [I, strong].
  No visible effect was reported.
- No swiotlb failure in the whole boot.
- `mpv --fs`, the system config, no reload: direct scanout active for H.264 (4
  dropped, compositor GPU 0.68 s), HEVC (9, 0.54 s) and VP9 (14, 0.66 s). A first
  VP9 run was composited for its whole window (28 dropped, 3.74 s); the rerun
  scanned out. What was on top in the first run was not caught [I, weak: a
  transient surface such as a notification].

Analysis: the M4U at boot works [O]: the display binds behind it at first probe,
and scanout needs no reload. The handover faults are the remaining blemish; the
upstream way to avoid them is an identity mapping of the splash region for the
display ports (a reserved-memory node with `iommu-addresses`), not yet tried.

**Suspend and resume (same boot, 2026-12-10, cable out, battery 100%).** A
40 s RTC alarm was armed and `systemctl suspend` run. The SPM sleep lasted about
310 s (BOOTTIME minus MONOTONIC) and ended at the owner's key press (`returned=1`,
`r12=0x40`): the RTC alarm did not wake it [O]; why was not traced. The M4U, the
display blocks and mediatek-drm suspended and resumed with no error, the panel
answered, the M4U interrupt count stayed at 7, the kernel stayed untainted, and
right after the resume `mpv --fs` scanned out directly (H.264, 5 dropped,
compositor GPU 0.62 s) [O].

Conclusion: `confirmed` for the display behind the M4U from boot, through a
suspend and resume, on this unit (image 148, gemini-base 78). Open: the seven
handover faults, and the RTC alarm as a wake source under SPM sleep.

## The splash mapping (image 149, predeclared 2026-12-10)

**Change.** [1038](../../patches/v7.3.8/1038-iommu-mediatek-honour-device-tree-reserved-regions.patch)
makes `mtk_iommu` append the generic device-tree reserved regions, as the Arm SMMU
drivers do. [1039](../../patches/v7.3.8/1039-arm64-dts-mediatek-gemini-pda-map-the-splash-for-OVL.patch)
gives OVL0 a 1:1 mapping of the splash (`0x7dfb0000`, `0x1f90000` bytes) through
`iommu-addresses`. The mapping hangs off the existing `simple-framebuffer` node, not a
`/reserved-memory` entry: the retained loader appends its own splash reservation
and loops forever on any overlapping DT reservation
([LK audit](../2026-07-13-lk-fdt-fixup-recovery/README.md)). The schema does not
expect `iommu-addresses` on that node; the kernel code does not check where it is.

**Candidate.** Package `4365338c…` from commit `31fb868d1`
(`mt6797-a53-station-dvfs`), image 148's parent RAM root and tools,
`STATION_DTB=mt6797-gemini-pda-station-m4u.dtb`: **image 149**, boot2
`9c128d419a5ed351b383808f638f328165302f02eaa885c0e2b7b1b30cdcc878`, 13,133,824 bytes.
Image 148 stays the fallback.

**Hypothesis.** IOMMU group 0 lists a `direct` reserved region at `0x7dfb0000`, and
the handover logs no M4U fault; everything else is as on image 148.

**Unique observation.** M4U faults and the group's `reserved_regions` after the
display binds, then one fullscreen mpv run for direct scanout.

**Branches.**

- Region listed, no fault: the fix works; check scanout once and record it.
- Region listed, faults remain: the faulting addresses decide; read them before changing anything.
- Region missing: the DT region did not reach the group; read the IOMMU probe log.
- No picture: if the station's USB SSH answers, write image 148 back with
  `flash-boot2` and power off; otherwise recover through Gemian's reviewed guard.

**Boot (`aae5f7ce`, image 149).** Boot2 read back `9c128d41…`. The graphical session
did not start; the owner saw kernel messages on the console [O].

- At 12.77 s, as the four display blocks joined IOMMU group 0, `mtk_iommu_probe`
  oopsed: a NULL dereference in `mtk_iommu_iova_to_phys`, called from
  `iommu_create_device_direct_mappings` in `iommu_setup_default_domain` [O].
- At 13.17 s a second oops in `mtk_smi_larb_config_port_mt8167` from the larb's
  runtime resume, since the M4U never finished probing [O]. Taint `D`; reading the
  group's `reserved_regions` hung; Wi-Fi SSH dropped soon after, USB SSH stayed.
- Recovery as predeclared: image 148 written back over USB SSH with `flash-boot2`
  (predecessor `9c128d41…`, readback `5f446f07…`), the kernel log and journal kept,
  then power off.

Analysis: the region did reach the IOMMU core, which maps direct regions before
the first attach. `mtk_iommu` allocates its page table and picks its bank only at
attach, so the lookup dereferenced a NULL page table [O, from the trace and the
source]. The core already retries after the attach when the first try returns an
error. Patch 1038 now makes `iova_to_phys` return 0, `map` return `-ENODEV` and
`iotlb_sync` return early until the domain is attached, as `flush_iotlb_all`
already does; a zero-length unmap does not reach the driver. The mapping then
lands at attach (12.77 s on this boot), before the display binds and switches its
ports (13.25 s on image 148) [I, strong]. Negative result for image 149; the
corrected patch goes to a new image.

**Image 150 (predeclared).** Package `ff46f700…` from commit `c4eaf6e39`, otherwise
as image 149 (same board tree): boot2
`aaf73e2cca1d2c28aab74526495fd550418e785a038916d04fc4fa247351e078`, 13,133,824
bytes. Image 148 stays the fallback. Hypothesis: one `not able to establish FW
requested direct mapping` warning, no oops, a `direct` region at `0x7dfb0000` in
group 0, and no M4U fault at the handover. Branches as for image 149; an oops or
no session means image 148 goes back over USB SSH.

**Boot (`45dc99b8`, image 150).** Boot2 read back `aaf73e2c…`.

- The M4U side behaved as predicted: one `not able to establish FW requested
  direct mapping` warning at 13.10 s, no oops, group 0 lists
  `0x7dfb0000 0x7ff3ffff direct`, and no M4U fault at all [O].
- The display did not run. mediatek-drm bound, the session started on a
  1080x2160 framebuffer, but OVL0, OVL0_2L, OVL1_2L and RDMA0 raised no interrupt;
  every commit then logged `flip_done timed out` and `vblank wait timed out`,
  about every 32 s (4 vblank, 9 flip timeouts) [O].
- Image 148 went back over USB SSH (predecessor `aaf73e2c…`, readback
  `5f446f07…`), logs and display state kept, power off.

Comparison, same image 148 between the two image 149/150 boots (`874ccebd`):
4 handover faults, then one vblank and one flip timeout at the first modeset
(14.49 s, the same moment as on image 150), after which the session ran. Image
148's first boot (`135084ab`): 7 faults and no timeout [O].

Analysis: the mapping removes the faults but the pipeline then never produces a
frame interrupt [O]. On image 148 the first modeset can also stall, so the stall
is not caused by the mapping alone; what lets image 148 recover and image 150
not is unknown [I, weak: the overlay keeps reading the splash through the mapping
instead of aborting on the fault]. Further boots would repeat a guess; the next
step is reading the OVL, RDMA and mutex status at the stall. Conclusion for the
splash mapping: `negative` on this unit as built. 1039 is out of the station
series, so station builds keep image 148's tree; 1038 stays, since it changes
nothing without a device-tree region.

**Register dump, checkpoint (incomplete, 2026-12-10).** [`display-regs.py`](scripts/display-regs.py)
reads the display blocks, colour stages, DSI, mutex and MMSYS routing read-only
from `/dev/mem`. It runs only while `mm_sel` is enabled and skips any block whose
MMSYS gate is off. Baseline on image 148 (boot `c5534ac6`, 10 handover faults, no
timeout, untainted): it ran cleanly, the gates read `cg0=00110004 cg1=ffffff00`, and
OVL0's interrupt count rose during the dump (2,687 to 2,716) while RDMA0's stayed at
0 [O]. So OVL0's interrupt is the frame interrupt on this pipeline, and image 150's
zero OVL0 interrupts mean OVL0 never finished a frame [I, strong]. Not done: the
image 150 dump at the stall and the comparison. The raw dumps stay private.

**Image 151 (predeclared 2026-12-11).** Offline reading of image 150's stall: the
first CRTC enable programs the mutex and pulses OVL0's reset before starting it,
and never stops it, since a cold start leaves it idle. Under the loader OVL0 is
still enabled and streaming the splash. On image 148 the M4U faults abort those
reads before the reset; on image 150 the reads succeed, so the reset lands on a
busy engine [I, moderate: from the source and the zero OVL0 interrupts, not
measured]. [1040](../../patches/v7.3.8/1040-drm-mediatek-stop-a-loader-s-running-overlay-at-prob.patch)
clears OVL0's enable bit at probe, next to 0681's interrupt quiesce and behind
the same open-gate check. Profile `mt6797-a53-station-m4u-splash` is the station
profile plus 1039 and 1040; `mt6797-a53-station-dvfs` is unchanged.

- **Candidate.** Package `a5ba0132…` from commit `1eef44b1a`, image 148's parent
  RAM root and tools, image 150's board tree: **image 151**, boot2
  `f991ef0b37ba7f9de7c2aae28631eaad0110cb5affaead2e103aaae8cbf0c19f`, 13,133,824
  bytes. Image 148 stays the fallback.
- **Hypothesis.** No oops, no M4U fault, the `direct` region in group 0, OVL0
  interrupts counting and no vblank or flip timeout; the session draws. The panel
  shows no splash from OVL0's probe to the first modeset.
- **Unique observation.** OVL0's interrupt count and the timeouts, then
  `display-regs.py` once while running.
- **Branches.** Works: the stall was the reset on a busy overlay; check direct
  scanout once and decide on 1039/1040 for the station series. Still stalls:
  `display-regs.py` at the stall shows the engine state with OVL0 stopped, then
  image 148 goes back over USB SSH. Oops or no USB SSH: image 148 through
  Gemian's reviewed guard.

**Boot (`27c21806`, image 151, 2026-12-11).** Boot2 read back `f991ef0b…`.

- One `not able to establish FW requested direct mapping` warning at 13.61 s, as
  expected; group 0 lists `0x7dfb0000 0x7ff3ffff direct`; no oops, no M4U fault,
  no vblank or flip timeout, taint 0 [O].
- OVL0 raised frame interrupts from the start (1,171 by the first check), and
  the session drew. `display-regs.py` matched image 148's working pipeline but
  for the interrupt enables and status of that instant [O].
- `mpv --fs` on a 10 s 1080p H.264 clip: direct scanout active, 2 dropped,
  470 OVL0 frame interrupts, still no fault or timeout [O].

Analysis: stopping the loader's overlay at probe lets the first CRTC enable
reset an idle engine, and with the splash mapped the handover is clean [O for
the outcome; the busy-reset mechanism stays inferred, since image 150's stall
itself was not dumped]. Conclusion for the splash mapping: `confirmed` on this
unit with 1038, 1039 and 1040. All three are now in `series-a53-station`; the
`mt6797-a53-station-m4u-splash` profile, which differed only by those two, is
removed. Open: the occasional first-modeset vblank timeout seen once on image 148
(`874ccebd`), which this change may also cover but was not shown to.

Timing across the five boots with kept logs (OVL0 probe, M4U faults, mediatek-drm
init, vblank timeouts) [O]:

| Boot | Image | Faults | First-last fault (s) | OVL0 probe | DRM init | Timeouts |
| --- | --- | --- | --- | --- | --- | --- |
| `135084ab` | 148 | 7 | 13.251-13.333 | 13.251 | 13.329 | 0 |
| `874ccebd` | 148 | 4 | 13.340-13.354 | 13.340 | 13.411 | 1 |
| `c5534ac6` | 148 | 10 | 13.296-13.398 | 13.296 | 13.391 | 0 |
| `45dc99b8` | 150 | 0 | - | 13.362 | 13.441 | 4 |
| `27c21806` | 151 | 0 | - | 13.850 | 13.939 | 0 |

The faults start within a millisecond of OVL0's probe, so its port moves to the M4U
there. The one image 148 boot that stalled had the fewest faults; that fits a reset
landing on an overlay still partly reading the splash, but one boot is weak support
[I, weak]. 1040 stops the overlay at probe on every boot, so it covers that path
too; more boots of image 151 or later will show whether the stall is gone.

**The stall on image 152 (boot `dde57b52`, 2026-12-11).** Image 152 has 1038-1040
and only a changed suspend module. Its first boot (`84a420e0`) drew normally. The
second, after the owner forced a power-off from a suspend hang, stalled like image
150: a vblank timeout at the first modeset (15.4 s, a warning, taint 512), then a
flip timeout every 10 s and no OVL0 interrupt; no M4U fault [O]. So 1040 does not
prevent the stall on every boot [O]. `display-regs.py` at the stall, against image
151's running dump [O]:

- OVL0 enabled (`EN=1`) with no layer on (`SRC_CON=0`, layer RDMA control 0), the
  layer-0 address still the splash's `0x7dfb0000` (151 running: `0xfd000000`),
  `INTSTA=0x2000`, `STA=0x0d` (151: `0x1d`).
- RDMA0 and the mutex as on 151 but for one RDMA status word and zero debug
  counters; DSI0's line counter moving.

So the first commit's layer state never reached OVL0's working registers: the
overlay sits enabled but empty, with the loader's address [O]. Which boot path
leaves OVL0 unable to latch is open; this boot came after a forced power-off, the
working ones after a clean `poweroff` [I, one boot]. Not iterating further
without a new diagnosis.

The next boot (`a26b3470`, image 152, after a clean `poweroff`, cable out) stalled
the same way: the first-modeset warning, repeated timeouts, no OVL0 interrupt [O].
So the forced power-off is not the trigger. Image 151/152 now stand at two working
boots and two stalled ones.

**Where OVL0 is stuck (boot `a26b3470`, 2026-12-11).** `display-regs.py` now also
reads each overlay's 0x200-0x29f debug block. At the stall, with the CRTC
enabled, it read as follows [O]:

- OVL0's flow-control debug word (0x240) is `0x2806ae00`. Its state field reads
  the soft-reset wait state, the read channels for layers 0 and 3 are not idle,
  and the blend and output stages are idle. The field meanings come from the
  vendor's driver.
- The read-channel debug words for layers 0 and 3 (0x24c, 0x258) are
  `0x40000004`, with the SMI-busy bit set. Layers 1 and 2 read `0x00000001`.
- The display path uses no command queue: the mailbox has no driver, and the
  MMSYS node has no `mboxes`. So plane setup is written only from OVL0's
  frame interrupt. A stuck OVL0 never raises it, and that explains why the
  loader's layer registers stay in place.

So the CRTC enable's reset waits for two layer read channels, and those
channels wait for SMI reads that never return [O for the state; I, strong, that
the reads were lost, since the state persisted through a CRTC disable and
enable and through every suspend since boot]. The loader used layers 0 and 3:
image 148's handover faults come from SMI IDs 0 and 3. Mainline pulses the
reset without waiting, and the vendor's driver polls this register for up to
20 ms after its reset. Where the reads are lost is open: at the IOMMU port
switch, at 1040's stop, or at the first reset. Each points to a different fix.

This boot also logged one M4U fault, at iova 0 from larb 0 port 0, at 14.08 s,
between the DRM bind and the first-modeset timeout. Stalled boot `dde57b52`
had none, so the fault is not required for the stall [O].

**Image 153 (diagnostic, prepared 2026-12-11).** Patch 1042 (commit `f01981a1b`, retired once 1040 took over its wait),
MT6797 only, logs the flow-control and read-channel words in two places. At
probe it logs them before and after 1040 stops the loader's overlay. After
each overlay's first reset it logs them again. After every reset it waits up
to 20 ms for idle, as the vendor's driver does. Profile
`mt6797-a53-station-ovl-diag` is the station series plus 1042. It changes only
`mediatek-drm.ko`.

- **Candidate.** Package `a665eac4…` from commit `f01981a1b`, which differs
  from image 152's package only in `mediatek-drm.ko`. It reuses image 152's
  parent RAM root, tools and board tree (`1022250e…`). That makes **image 153**,
  boot2 `c4d3c1e3903b6bd188085f5c8ea48866bc95d585f2256c4cabea5b24e39bba53`,
  13,133,824 bytes. Image 152 is the fallback and has the same display
  behaviour.
- **Hypothesis.** The lost SMI reads happen at one step, either before or at
  the probe stop, or at the first reset. Whether a boot stalls should not
  change, since 1042 does not recover anything.
- **Unique observation.** The `loader overlay`, `probe stop`, `before reset`
  and `reset` lines for `1400b000.ovl`, on a stalled boot and on a working
  one.
- **Branches.**
  - Read channels 0 and 3 are still busy after the probe stop: the reads were
    lost before or at the stop. The next step is to stop or drain the overlay
    before the IOMMU switches its port.
  - Idle at probe and not idle after the first reset: the reset or start
    sequence loses them. The next step is to change how that reset waits
    and starts.
  - A working boot logs the baseline. Another boot is needed for a stall.
  - An oops, or no USB SSH: go back to image 152 over USB SSH, or through
    Gemian's reviewed guard.

**Boot `ce143fc9` (image 153, working, 2026-12-11).** Boot2 read back `c4d3c1e3…`.
No vblank or flip timeout, no M4U fault, taint 0, and 1,108 OVL0 interrupts at
the first check [O]. The order was: IOMMU group attach at 12.72 s, probe stop at
12.99 s, first reset at 13.10 s. OVL0's lines [O]:

- At probe the loader's overlay was enabled, with layers 0 and 3 on
  (`src 00000009`) at `0x7dfb0000`. Its state field read engine-active, so it
  was mid-frame (`flow 08061020`).
- After the stop, within about 4 ms of the first log line, the state was idle
  (`000f8c01`) and all four read channels were idle (`00000001`).
- Before and after the first reset the state was still idle, with the channels
  idle.

So on a working boot, the reads of a loader overlay stopped mid-frame drain
within milliseconds, even after the IOMMU attach. A stalled boot of the same
image is still needed for the comparison.

Boot `7d251d53` (image 153, after a clean `poweroff`) also worked: 833 OVL0
interrupts, no timeout or fault, taint 0. Its OVL0 lines matched `ce143fc9` word
for word: mid-frame at probe, idle after the stop, and idle around the first
reset [O]. Image 153 now stands at 2 of 2 working, against 2 of 4 for images
151/152. The wait after each reset never ran past its first poll on these boots,
so it cannot explain the difference [I]. More boots are needed to catch a stall.

Boot `c1e1548c` (image 153) worked too: 829 OVL0 interrupts, taint 0, and the same
OVL0 lines [O]. That makes 0 stalls in 3 boots, against 2 in 4 for images 151/152.
At an unchanged 50% rate, three working boots in a row has a 1-in-8 chance, so this
is not yet a result [I].

One thing differs between the images [O]. Image 153's probe polls OVL0 until it is
idle and logs two lines per overlay. Its OVL0 probe takes 5-6 ms instead of
0.5-3.8 ms, and each 2L probe takes about 18 ms. RDMA0's probe then comes about
37 ms after OVL0's stop instead of 2.5-9 ms. The loader's overlay needs about
4 ms to drain after the stop. So on image 153, nothing else in the display path
probes until OVL0 is idle. On images 151/152, RDMA0 and the 2L overlays can probe
while OVL0 is still draining. That race is a candidate cause, not shown [I, weak].
Against it: the two stalled boots had longer, not shorter, gaps from OVL0's probe
to RDMA0's (4.9 and 8.8 ms, against 2.5 ms on both working boots). On each
stalled boot one 2L probe took 3-6 ms with nothing logged, against about 0.4 ms
on the working boots [O]. The meaning of that is open.

Boot `a058815c` (image 153) worked: 988 OVL0 interrupts, taint 0, the same OVL0
lines, and RDMA0's probe 38 ms after OVL0's stop [O]. That is 0 stalls in 4 boots,
a 1-in-16 chance at an unchanged 50% rate.

Boot `6351ff70` (image 153) worked: 630 OVL0 interrupts, taint 0, the same OVL0
lines, and RDMA0's probe 39 ms after OVL0's stop [O]. That is 0 stalls in 5 boots,
a 1-in-32 chance at an unchanged 50% rate.

Boot `3a892149` (image 153) worked: 522 OVL0 interrupts, taint 0, the same OVL0
lines, and RDMA0's probe 39 ms after OVL0's stop [O]. That is 0 stalls in 6 boots
(`ce143fc9`, `7d251d53`, `c1e1548c`, `a058815c`, `6351ff70`, `3a892149`), against
2 in 4 for images 151/152 [O]. At an unchanged 50% rate that has a 1-in-64 chance.

Analysis: in every image 153 boot the loader's overlay was mid-frame at probe and
idle after the stop, and every first reset found it idle. Image 153's only
change is 1042, and its only effect on hardware ordering is to hold probe until
OVL0 is idle (and to slow the following overlay probes with logging). So waiting
for the loader's overlay to drain before anything else touches the path most
likely prevents the stall [I, strong; the mechanism by which an undrained overlay
loses its reads remains unmeasured, since no stall occurred with the new lines].
Conclusion for the stall: `fix candidate` on this unit. The next step is to
fold the wait into 1040 without the diagnostic lines: stop the overlay, then
poll its flow state until it is idle, as the vendor's driver does after a reset.
That change goes into the station series, and its boots will confirm or
reopen the stall.

**1040 now drains the overlay (2026-12-11).**
[1040](../../patches/v7.3.8/1040-drm-mediatek-stop-a-loader-s-running-overlay-at-prob.patch)
still clears the enable bit at probe. On MT6797 it now also polls the
flow-control state until it reads idle or wait-for-frame-start, with up to 50 ms
and a warning on timeout. 1042 and the `mt6797-a53-station-ovl-diag` profile are
retired. One difference from image 153 remains: without 1042's log lines, the
2L overlay and RDMA0 probes follow OVL0's drain within milliseconds rather than
about 37 ms. If the logging delay, not the drain, was what helped, the stall will
come back on this image.

**Image 154 (predeclared 2026-12-11).**

- **Candidate.** Package `b0fc7f9c…` of the station profile
  (`mt6797-a53-station-dvfs`) from commit `f4cf0cff8`. It differs from image
  152's package only in `mediatek-drm.ko`, and reuses image 152's parent RAM
  root, tools and board tree (`1022250e…`). That makes **image 154**, boot2
  `d280e84e2ec9cd51fdae2b984fe8c7d012098ec54769bf7861839bbf728f830d`,
  13,133,824 bytes. Image 153 is the fallback.
- **Hypothesis.** The drain wait alone prevents the stall. Every boot shows no
  `did not drain` warning, no vblank or flip timeout, and OVL0 interrupts
  counting.
- **Unique observation.** Whether the screen stalls over several boots, with
  the 2L and RDMA0 probes following OVL0's within milliseconds, unlike image 153.
- **Branches.**
  - No stall in six boots: the drain wait is the fix, and 1040 stays as it is.
  - A stall with no warning: the drain was not the whole cause, and image
    153's logging delay mattered. The next step is to read the stall with
    `display-regs.py` and look at what the 2L and RDMA0 probes touch.
  - A `did not drain` warning: the overlay could not drain at probe. Read the
    stall the same way.

**Boot `95ad870c` (image 154, 2026-12-11).** Boot2 read back `d280e84e…`. No
`did not drain` warning, no vblank or flip timeout, no M4U fault, taint 0, and
527 OVL0 interrupts at the first check [O]. Probe times: OVL0 4.4 ms, each 2L
overlay about 18.5 ms, RDMA0 0.5 ms [O]. So the 2L probes' 18 ms on image 153 came
from their own drain wait, not from 1042's logging. The loader leaves both 2L
overlays enabled with no layer, and they take about a frame to reach idle [I].
The probe ordering of image 153 is therefore unchanged on image 154, and the
logging-delay alternative predeclared above does not arise. Image 154 is at 1 of
1 working; drained probes overall are at 7 of 7.

## Conclusion

The static MT6797 M4U/SMI contract is recovered and its live, source, and
mechanical evidence agree. The implementation is compile- and schema-tested,
but runtime support remains unproven: all new fabric nodes intentionally stay
disabled and no mainline image has been booted or flashed.

## Follow-up

Complete the canonical patch-series package, then recover and connect one
multimedia consumer at a time. Enable the M4U/SMI fabric only with the first
consumer whose clocks, power domain, reset, interrupts, and DMA port bindings
have all been independently recovered; validate that step on hardware before
expanding the graph.
