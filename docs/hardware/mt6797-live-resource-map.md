# MT6797 live resource map for mainline

This is the implementation-facing map of the Gemini's running MediaTek 3.18
device tree. It records resources that can seed Linux 7.1.x SoC nodes and
driver data while separating reusable hardware facts from vendor bindings.

Package identities, checksums, installation records, and boot-by-boot
chronology belong in the [experiment index](https://github.com/ixoo/gemini-pda-experiments/blob/main/README.md).
This document retains only the resource facts and current implementation
boundaries established by those records.

## Evidence chain

The strongest evidence is the read-only 2026-07-11 capture from the running
Gemian device. Its raw, sanitized output is private and Git-ignored at
`artifacts/device-inventory/20260711-live/device-tree-v5.txt`. The collector and
phandle decoder are committed in the hardware-inventory experiment.

Three public GPL source trees provide provenance and register semantics:

- the vendor's 3.18 kernel matching the running Gemian,
  including the running DT's CMDQ, display-mutex, and display-path contracts;
- another copy of the vendor's 3.18 kernel,
  including the board device tree, the MT6797 MSDC driver, and M4U port data;
- the partial Gemini 4.9 port at commit
  [`c65b8b5592a462041dce0d3058dc4e5f831704ce`](https://github.com/NotKit/kernel-4.9-geminipda/tree/c65b8b5592a462041dce0d3058dc4e5f831704ce),
  which describes UART0, MSDC0, PMIC wrap, MT6351 rails, and experimental M4U
  integration.

The live tree matches the `aeon6797_6m_n` naming, model, addresses, and
peripheral layout. Public source remains secondary evidence: it can contain
unused alternatives, board-family defaults, downstream hacks, and changes not
present in the running image. The display investigation found exactly such an
inactive alternative in the live root tree, so runtime binding takes priority
over node presence.

The 4.9 board DTS enables UART0 and internal eMMC only. It carries a dummy
40 MHz PMIC-wrap clock and vendor M4U code. It is valuable archaeology, not a
mainline-ready DTS and not proof that its untested nodes work.

## Core resource table

GIC interrupt numbers below are SPI numbers. `LOW` and `HIGH` are the trigger
polarity encoded by the vendor tree; they still require runtime validation
before upstream submission. The complete GIC/EINT/PPI map and handler audit is
in [MT6797 and Gemini interrupts](mt6797-interrupts.md).

| Block | Register windows | IRQ | Live clock/resource evidence | Linux 7.1.x consequence |
| --- | --- | --- | --- | --- |
| PMIC wrapper | `0x1000d000` + `0x1000` | 178 HIGH | 26 MHz PMICSPI mux/AP gate; vendor linear reset ID 64 maps to local compact input 1 and RST2 SET/CLEAR `0x140/0x144` | Master/slave regmap exists; the corrected local reset, wrapper, MT6351 VEMC/VIO18, and eMMC path passes a named runtime serviceability regression |
| EINT | `0x1000b000` + `0x1000` | 170 HIGH | 192 channels, 172 GPIO mappings, 16 hardware-debounce channels | The local series restores pinctrl EINT data/resource and virtual PMIC/built-in inputs |
| UART0–3 | `0x11002000`–`0x11005000` + `0x1000` each; vendor UART0–3 also describe AP-DMA windows | UART SPIs 91–94; vendor DMA IRQs 108–115 | `INFRA_UART0`–`INFRA_UART3`; vendor UART0 has `INFRA_AP_DMA`; live `ttyMT0` console and four `mtk-uart` ports | Linux 7.1.3 `8250_mtk` reuses the 16550/PIO path and standard `mediatek,mt6797-uart` binding; keep the vendor VFIFO/DMA windows disabled until channel/IRQ ownership is recovered |
| SPI0–5 | `0x1100a000`, `0x11012000`, `0x11018000`–`0x1101b000` + `0x1000` each | SPIs 122, 131–135 LOW | `CLK_TOP_MUX_SPI`/`syspll3_d2` parent and `INFRA_SPI`/`SPI1`–`SPI5` gates; vendor pad macros 0/1 | Patches 0072–0073 now map the recovered register/timing layout to Linux `spi-mt65xx` `mt6765_compat` (enhanced 16-bit timing, pad selection, mandatory TX, extended DMA) and add six disabled DT nodes with standard three-clock descriptions. SPI1 wiring is recovered as GPIO234–237 (`SPI1_*_B`), but the vendor DT's empty default plus explicit GPIO/SPI function switching is not yet reducible to a proven static mainline pinctrl state. Runtime transfer remains unproven. See the [SPI reuse audit](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-14-upstream-mt6797-coverage-audit/results/spi-mt6797-controller-reuse-20260714.txt), [SPI1 pinctrl contract](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-14-upstream-mt6797-coverage-audit/results/spi1-pinctrl-contract-20260714.txt), and [patch validation](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-14-upstream-mt6797-coverage-audit/results/spi-mainline-patch-validation-c2feb-20260714.txt) |
| Hall/lid input | GPIO66; no MMIO block | EINT5, level-low initial | Pinctrl pull-up; debounce `0xfa00` (64 ms); vendor switch class `hall`, shared `ACCDET` EV_SW | Standard `gpio-keys` `EV_SW/SW_LID` candidate; verify polarity, debounce units, and wake policy before enabling |
| Toggle input | GPIO93; no MMIO block | EINT16, level-low initial | Pinctrl pull-up; debounce `0x7d000` (512 ms); vendor source labels the board node `anti-tamper`, emits F9/F10 pulses, and exposes switch class `switch` | Do not copy Android switch class; identify physical function, then choose a standard EV_SW or key policy |
| TOPRGU watchdog | `0x10007000` + `0x1000` | 137 EDGE_FALLING | Vendor WDK keepalive; application TOPRGU bark line global IRQ169 | Linux 7.1.3 generic `mtk_wdt` is protocol-compatible. The no-IRQ path has registered `/dev/watchdog0` and reset the named unit at its 31-second timeout; the MT6797 TOPRGU restart callback also completed an ordinary reboot when ordered ahead of PSCI. SPI137 bark/pretimeout and repeatability remain untested, and the returned watchdog-class reason does not distinguish software reset from expiry. See the [watchdog record](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-mt6797-watchdog-recovery/README.md) and [restart record](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-20-mt6797-kernel-restart-diagnostic/README.md) |
| M4U | `0x10205000` + `0x1000` | 156 LOW | seven SMI larbs; 15 vendor clock/domain handles | Add MT6797 IOMMU platform data, binding, port header, SMI relationships, and DTS |
| CMDQ/GCE | `0x10212000` + `0x1000` | 152 LOW normal; 153 LOW vendor secure path | `infra_gce` ID 10, 136.5 MHz, gated when idle; live normal IRQ activity | Local binding/header and standalone mailbox provider use the 16-thread MT8173 register/address fallback; expose only normal SPI152 |
| USB 1 | `0x11200000` + `0x1000`; SIF `0x11210000` + `0x1000` | 73 LOW | infra ICUSB and SSUSB reference clocks | Standard MUSB-like core, but distinct MT6797 USB11 SIF/PHY, `0xa0`/`0xa4`/`0xa8` level-1 IRQ block, six-endpoint host contract, and two-clock glue; reuse MUSB core only after the USB11 boundary is modeled |
| AFE | `0x11220000` + `0x10000` | 151 LOW | upstream binding already names eight clocks and audio power domain | Add SoC node using `mediatek,mt6797-audio`; only `0x000`–`0x84c` is used by the upstream regmap |
| CONSYS/WMT | `0x18070000` + `0x200`; AP RGU `0x10007000` + `0x100`; TOPCKGEN `0x10000000` + `0x2000`; SPM `0x10006000` + `0x1000` | 284/285 LOW | `SCP_SYS_CONN`; VCN18/VCN28/VCN33 BT/VCN33 Wi-Fi; dynamic 2 MiB no-map reserve | New MT6797 consys power/clock/reset/firmware owner; keep disabled until ownership and protocol are specified |
| WMT Wi-Fi HIF | `0x180f0000` + `0x1100` | 283 LOW | `INFRA_AP_DMA` (`wifi-dma`) | Vendor gen3 AHB SDIO-like path over MT6797 AP-DMA; exact register/firmware protocol has no demonstrated upstream match. See the [Wi-Fi contract](mt6797-wifi.md) |
| BTIF | `0x1100c000` + `0x1000`; TX `0x11000a00` + `0x80`; RX `0x11000a80` + `0x80` | 130/116/117 LOW | `INFRA_BTIF` and `INFRA_AP_DMA`; consys BGF wake uses SPI 284 | Reuse Linux STP/H:4 and HCI layers where proven; add an MT6797 BTIF/DMA transport, not `/dev/stpwmt` |
| MSDC0 | `0x11230000` + `0x10000` | 79 LOW | `CLK_INFRA_MSDC0` | The local MT6797 `mtk-sd` path and Gemini eMMC node enumerate the DF4064 user area, boot areas, and GPT at 25 MHz with explicit VEMC/VIO18. Guarded inactive-`boot2` I/O works; reliability and suspend remain open |
| MSDC1 | `0x11240000` + `0x10000` | 80 LOW | `CLK_INFRA_MSDC1` | Add microSD only after pinctrl, rails, and voltage switching are modeled |
| USB 3 | `0x11270000`, `0x11280000`, `0x11290000`, each `0x10000` | MUSB 127 LOW; xHCI 126 LOW | vendor node combines dual-role and host views | Split MTU3 `mac = 0x11271000 + 0x3000`, `ippc = 0x11280700 + 0x100`, and xHCI child `mac = 0x11270000 + 0x1000`. The exact peripheral-only diagnostic path now has direct-link gadget-Ethernet runtime through interface/carrier/ping/TCP shell; host/xHCI, rail ownership, role switching, VBUS, and Type-C remain unproved |
| Mali-T88x/T880-family | `0x13040000` + `0x4000` | job 264 LOW; MMU 263 LOW; GPU 262 LOW | Runtime ID `0x0880`; 700 MHz DT target; 13 vendor clock/domain handles | Panfrost core model is reusable; MT6797 CCF/SCPSYS/reset/OPP integration remains disabled and unverified |
| MMSYS | `0x14000000` + `0x1000` | 232 LOW | upstream MT6797 MMSYS clock provider exists; retained active routing state | Local 29-route table, 64 resets, and GCE tuple; do not reuse the vendor aggregate `dispsys` ABI |
| Display mutex | `0x1401f000` + `0x1000` | 202 LOW | MM power domain; no dedicated clock; live vendor IRQ activity | Local binding, dedicated module/SOF data, and standalone provider; DRM consumers remain separate |

## Clock, MFG power, and reset-provider contract

The live platform exposes `10001000.scpsys`, `10001000.infracfg_ao`, and
`13000000.g3d_config`. The vendor SCPSYS node has three register tuples:
infracfg at `0x10001000`, SPM at `0x10006000`, and infra at `0x10201000`.
The Linux 7.1.3 generic SCPSYS binding intentionally maps the SPM tuple as
the controller's `reg` resource and obtains the `0x10001000` infracfg window
through its `infracfg` syscon phandle. This is equivalent resource ownership,
not a silicon address discrepancy; the third infra window is not needed by
the generic bus-protection API yet.

The vendor MFG power hierarchy is `mfg_async` → `mfg` → `mfg_core0` through
`mfg_core3`. Status bits in the SPM `PWR_STATUS`/`PWR_STATUS_2ND` registers are
13, 12, 11, 10, 9, and 8 for those six domains. Main control registers are
`0x334`, `0x338`, `0x340`, `0x344`, `0x348`, and `0x34c`. Unlike the other
MT6797 domains, the MFG and core SRAM power-down fields and acknowledgements
share a separate `MFG_SRAM_CON` register at `0x33c`: MFG uses control bits
1:0/ack bits 17:16 and cores 0–3 use control bit 8 with ack bits 20–23. The
generic Linux driver currently assumes control and acknowledgement fields
are in the same register, so a small offset-aware extension is required
before these domains can be represented safely. The vendor MFG routine does
not execute its defined bus-protection mask in the actual path; no bus-protect
bit is inferred here.

The vendor `g3d_config@13000000` provider exports one `MFG_BG3D` gate with
set/clear/status offsets `0x4`/`0x8`/`0x0` and `mfg_sel` as its parent. Base
Linux 7.1.3 already has the parent clock IDs but no MT6797 MFG provider. A normal
MediaTek set/clear gate with a disabled-only `g3d_config` node is the reusable
mainline shape; the vendor power-gate ABI is not copied. Live debugfs reports
the MFG PLL/gate tree at 500.5 MHz and the 52 MHz/infra MFG gates at 156 MHz,
but all MFG power gates were idle during capture.

The local implementation extends generic SCPSYS with separate SRAM
control/ack offsets and the recovered MFG/core hierarchy, exposes `MFG_BG3D`
through a normal `mt6797-mfgsys` gate provider, and keeps the vendor-required
`mfg_52m` preclock prepared during MFG sequencing. The G3D consumer remains
disabled, so this is an implementation/resource boundary rather than runtime
GPU power evidence. See the
[clock/power/reset recovery experiment](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-mt6797-clock-power-reset-recovery/README.md)
and [GPU/Panfrost recovery experiment](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-mt6797-gpu-panfrost-recovery/README.md).

The SPM debugfs endpoint names vendor PCM images for suspend, SODI, deep-idle,
and vcorefs. Only names and sizes are retained in the private capture; no
firmware contents or redistribution rights are assumed. See the
[clock/power/reset recovery experiment](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-mt6797-clock-power-reset-recovery/README.md)
for the method and sanitized values.

The vendor AFE aperture is 64 KiB, while Linux 7.1.3's binding example uses
4 KiB. The upstream driver limits access to `AFE_MAX_REGISTER = 0x84c`, so a
4 KiB resource covers its current register set. Preserve the discrepancy as a
review question rather than silently copying either size.

## CPU topology, PSCI, and architectural timer

The live flattened DT exposes ten CPUs: Cortex-A53 nodes at MPIDRs `0x000`–
`0x003` and `0x100`–`0x103`, and Cortex-A72 nodes at `0x200` and `0x201`. All
use `enable-method = "psci"` and the firmware release address `0x40000200`.
The descriptive DT frequencies are 1.391 GHz, 1.950 GHz, and 2.288 GHz for the
three groups; they are not an OPP/voltage contract. The PSCI node is
`arm,psci-0.2` over SMC with the standard SMCCC IDs `0x84000001` through
`0x84000004`.

The architectural timer is `arm,armv8-timer`, with GIC PPIs 13, 14, 11, and 10
and a 13 MHz counter frequency. The running downstream kernel selects
`arch_sys_counter` and `arch_sys_timer`; MT6797 `cpuxgpt` IRQs are separate
vendor timers. Linux 7.1.3's `arm_arch_timer` and generic PSCI paths match the
observed timer and Cortex-A53 contract. The Cortex-A72 `CPU_ON` path has a
separate power-sequencing boundary and is not validated by that reuse result.

The downstream DT also names vendor idle states with PSCI parameters
`0x00010000` and `0x01010000`. They depend on MT6797 SPM/PCM firmware and remain
disabled in the local mainline description until a booted kernel proves their
semantics. The global downstream CPU masks were observed to disagree
transiently with per-CPU sysfs and `/proc/stat`; this is recorded as a reporting
contradiction rather than a stable CPU-count fact.

Runtime evidence on the named unit establishes generic PSCI reuse for all
seven secondary Cortex-A53 paths. Logical CPUs 0–7 have booted together and
shown advancing accounting. CPUs 8 and 9 remain offline by design behind a
fail-closed pre-`PSCI_CPU_ON` gate; bounded dispatch checks returned `-11`
without either Cortex-A72 making a secondary transition. This establishes an
eight-A53 serviceability baseline, not Cortex-A72 support, coherency stress,
DVFS, idle, suspend, thermal behavior, or scheduler policy.

See the [CPU/PSCI/timer recovery experiment](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-13-cpu-psci-timer-recovery/README.md)
and its [source validation](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-13-cpu-psci-timer-recovery/results/mainline-cpu-psci-timer-validation.txt).
The per-cluster firmware, clock, regulator, OPP, and hotplug map is in
[MT6797 CPU clusters](mt6797-cpu-clusters.md).
The current Cortex-A72 safety boundary is in the
[DA921x, I2C6, and Cortex-A72 record](da921x-i2c6-a72.md); individual
candidate construction and negative results remain in the
[experiment index](https://github.com/ixoo/gemini-pda-experiments/blob/main/README.md).

## CPU DVFS, thermal, idle, and suspend

The live device has a ten-CPU topology (`possible=0-9`, `present=0-9`) with
CPUs 0 and 1 online during the 2026-07-12 capture. The vendor cpufreq ABI is
per-CPU (`/sys/devices/system/cpu/cpu*/cpufreq`), but CPU0 and CPU1 both report
`affected_cpus=0 1`, `related_cpus=0 1 2 3`, and driver `mt-cpufreq`. The
sampled LITTLE policy is `interactive`, with a 16-entry 221--1547 MHz table,
current limits 624--1547 MHz, and a reported 1000 ns transition latency.
Vendor `/proc/cpufreq` diagnostics expose separate LL, L, B, and CCI tables;
the frequency/voltage table contents are calibration-dependent and remain in
the private capture rather than this document. A fresh 2026-07-14 capture
found no standard `cpufreq/policy*` directories and recorded the active
vendor interface under `/proc/cpufreq`; its instantaneous states were LL
1014 MHz, L 325 MHz, B 845 MHz, and CCI 611 MHz. Existing dmesg shows live
LL/L/B/CCI transitions, and an earlier bounded probe observed CPU 4 online,
so the online mask is dynamic rather than a topology description. See the
[runtime CPU-policy result](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-cpufreq-thermal-suspend-recovery/results/runtime-cpu-policy-20260714.txt).

A later read-only policy capture confirmed three vendor clusters at CPUs 0–3,
4–7, and 8–9 and natural HPS/PPM hotplug from CPUs 4–5 through 0–1 to CPU0
alone. Gemian uses downstream HMP/HMP+, HPS, PPM, private DVFS, and EEM rather
than EAS. That policy and its source-derived capacity values must not be copied
into mainline; only the three-cluster topology is a durable design input. See
the [Gemian scheduler-policy experiment](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-21-gemian-cpu-scheduler-policy/README.md).

The Planet MT6797 source implements a complete DVFS path in `mt_cpufreq.c`,
`mt_cpufreq_hybrid.c`, EEM/PTP, and the MT6797 PLL provider. It has three CPU
clusters (LL, L, and B) plus CCI, with function-code efuse index 22 and
date-code efuse index 61 selecting four table levels; a B-cluster TT segment
can rewrite the top entries. The source directly accesses LL/L/CCI PLL
windows at `0x200`/`0x210`/`0x220`, a backup PLL window at `0x230`, and divider
selects at `0x270`/`0x274`; the B cluster uses a special BigiDVFS path.
DA9214/ext-buck and SRAM tracking enforce
`Vsram >= Vproc`, a 10--30 mV difference, and 1000--1200 mV Vsram limits while
frequency hopping and CCI coupling are in flight. The live table is therefore
calibration evidence, not a board OPP table.

The CPU clock registers are not ordinary freely-owned MMIO. The vendor
frequency-hopping source maps MCUMIXED `0x1001a000` and serializes every access
through the DVFSP/CSPM hardware semaphore at `0x11015000 + 0x440`, including
local-IRQ masking and a 2000 µs timeout. Its comments identify ATF, SPM, and
the kernel as competing owners. The B-cluster PLL, post-divider, SRAM-LDO, and
control operations instead go through secure BigiDVFS SMCCC services. This
makes a direct writable CCF mapping unsafe; a dedicated MT6797 CPU-clock
backend is justified even though the generic MediaTek PLL math and cpufreq/OPP
framework remain reusable. The source-derived field map and staged ownership
plan are in the [CPU clock backend source design](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-mt6797-clock-power-reset-recovery/results/mt6797-cpu-clock-backend.md) and [source audit](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-mt6797-clock-power-reset-recovery/results/mt6797-cpu-clock-backend-current-72-20260714.txt).

Direct named-unit runtime evidence now establishes a software ownership
conflict in the first composed clock-backend candidate. With the clock node
enabled, `/proc/iomem` attributed `0x1001a000--0x1001afff` (`mcumixed`) and
`0x11015000--0x11015fff` (`cspm`) to the clock backend. The existing handoff
provider then failed its overlapping CSPM request with `-EBUSY`, and I2C6
remained deferred on that unavailable supplier. Confidence is high for this
exact Linux 7.1.3 composition because the live resource owner, handoff error,
I2C6 dependency, absent DA921x client, three exact clock-entry markers, and two
retained checkpoints agree. This proves a current driver/resource-model
conflict, not a hardware prohibition on coordinated access. A future
composition must expose one CSPM owner or an explicit shared accessor before a
protected clock transaction. See the
[clock-entry runtime result](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-08-23-mainline-clock-backend-first-dmesg-entry/results/runtime-attempt-1-read-free-pass-resource-conflict-20260823.txt).

The single-owner successor resolves that software conflict on the named unit.
In the exact Linux 7.1.3 coexistence runtime, `/proc/iomem` attributed
`0x11015000--0x11015fff` (`cspm`) only to `11015000.dvfsp-handoff` and
`0x1001a000--0x1001afff` (`mcumixed`) only to
`1001a000.dvfsp-clock-backend`. The handoff, I2C6, clock backend, and DA921x
client were all bound and the handoff was ready; no `-EBUSY`, protected read,
mapped-MMIO transaction, clock enable, DA921x write, or CPU request occurred.
Confidence is high for read-free coexistence because the exact live ownership
map, full serviceability oracle, entry markers, changed-ID reboot, and two
retained records agree. A protected transaction remains untested and requires
its own bounded experiment. See the
[coexistence runtime result](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-08-23-mainline-clock-backend-cspm-coexistence/results/runtime-attempt-1-coexistence-pass-20260823.txt).

The bounded one-read successor now qualifies exactly one protected clock
snapshot on the same named unit. With the handoff as the sole CSPM owner and
the clock backend as the sole MCUMIXED owner, the transaction returned
`ret=0`, ABI 2, generation 1. It captured mux select `0x00000054`, divider
`0x00000000`, LL PLL words `0xf0000101/0xc1114000/0x00114000`, L PLL words
`0xf0000101/0x400c4000/0x000c4000`, CCI PLL words
`0xf0000101/0xc10c1d89/0x000c1d89`, three `0xbabebabe` CSPM software-control
words, and four `0xbabebabe` hardware-status words. One I2C clock
enable/disable pair occurred; there was no caller retry, BigiDVFS call, secure
call, DA921x data write, or CPU request. I2C6, DA921x, keyboard, USB, and
CPU0--7 serviceability remained present. Exact before/after records were then
recovered through both pstore and direct retained RAM after the native return
to changed-ID Gemian. Confidence is high for this one snapshot because the
live value/owner/serviceability oracle and the independent retained paths
agree. This is not evidence for retries, BigiDVFS, writes, resume/error
recovery, or CPU8/CPU9 admission. See the
[one-read runtime result](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-08-23-mainline-protected-clock-first-dmesg-call/results/runtime-attempt-1-pass-20260823.txt).

A later exact Stage-27 serviceability runtime now proves the complete
read-free reader composition. The platform-state source, single-owner clock
backend, and resource-free BigiDVFS backend all bound concurrently while USB,
T-PHY, I2C5, keyboard, and CPU0--7 remained serviceable and CPU8/9 stayed
closed. The BigiDVFS probe validated only its `smc` method and initialized
software state; it acquired no register window or clock. No platform snapshot,
protected-clock read, BigiDVFS SMC, clock enable, publication, or CPU request
occurred. This is a probe-composition result, not evidence of B-cluster register
state. See the [three-backend runtime result](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-08-24-mainline-a72-bigidvfs-backend-stage27-control/results/runtime-attempt-1-serviceable-20260824.txt).

The firmware/power audit separates the initial Cortex-A72-on sequence between
Linux and retained secure firmware. Linux performs the external buck enable,
temporary TOPRGU PWRAP reset, MP2 reset release, external-buck isolation
clear, SRAM-LDO request, and post-success MP2 DCM toggle. Secure firmware owns
the initial B PLL/mux/divider, MP2 cluster and CPU8/9 MTCMOS/reset, internal
bus protection, and CCI coherency admission. The captured SRAM-LDO service
always returns zero, so state requires independent readback. The vendor off
path supplies no safe inverse for isolation, reset, PLL, DCM, or shared buck
ownership. A load-assisted Gemian observation saw CPU8 transition online and
offline, but did not synchronously capture the power transaction.

Binary and runtime evidence establishes that `SEMA_I2C_DRV` is a reversible
pause-source state machine rather than a CSPM hardware semaphore. I2C6 must
hold the shared I2C_APPM clock before acquire and release the pause after every
transfer result following successful acquire. AP_DMA is shared with the
working I2C5 path and must be preserved. With those ownership constraints,
I2C6 completes the exact packed/FIFO one-byte-pointer plus one-byte-read shape
without DMA.

The named board returned a byte-stable legacy
DA9213/DA9214/DA9215-compatible tuple at fixed addresses `0x68` and `0x69`
across all 14 fixed read-only transfers in one invocation. The upstream
DA9211/A-family probe does not match that protocol. This evidence establishes
the bounded read-only board-control contract, not unique silicon identity,
writable-register safety, a regulator provider, rail ownership, rollback,
resume, or Cortex-A72 power. CPUs 8 and 9 therefore remain offline pending a
zero-probe-write legacy-family driver and independently reviewed provider,
constraints, rollback, resume, and synchronized power-state contracts.

The exact durable boundary is recorded in
[Gemini DA921x, I2C6, and Cortex-A72](da921x-i2c6-a72.md). Detailed candidate
construction, negative results, and sanitized runtime evidence remain in the
[experiment index](https://github.com/ixoo/gemini-pda-experiments/blob/main/README.md).

The vendor EEM/PTP block is active calibration logic for the same CPU domains.
BIG/L/2L/CCI detectors use banks 0/3/4/5 and INIT01/INIT02/MON phases to turn
efuse and hardware VOP results into mutable 16-entry voltage tables. Thermal
offsets, VMIN/VMAX clamps, and `recordTbl` caps are applied before the vendor
calls `mt_cpufreq_update_volt*()`. This is why a static downstream OPP table
cannot be treated as the final voltage contract.

The optional hybrid DVFSP path maps `CSPM` at `0x11015000`, a 12 KiB CSRAM
window at `0x0012a000`, and runs an embedded PCM instruction array behind the
vendor `mediatek,mt6797-dvfsp` node. This is a vendor firmware/register ABI,
not a Linux `firmware-name` contract. The current mainline handoff is
read-only and maps CSPM only: it has no CSRAM mapping, PCM loader or residency
contract, start/kick sequence, or writable provider. Do not copy the PCM array
or enable guessed OPP voltages. See the
[mainline PCM load-path audit](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-08-06-da921x-page-owner-audit/results/mainline-pcm-load-path-audit-20260806.txt).

Suspend and deep-idle add a separate vendor firmware boundary. The SPM v2
`mt_spm.c` implementation maps the vendor `mediatek,sleep` block together
with MT6797 topckgen, infracfg, mcucfg, apmixed, efuse, thermal, DDRPHY,
vcorefs, and system-CIRQ nodes; its dynamic PCM path can call
`request_firmware`. `mt_spm_vcorefs_mt6797.c` contains another embedded
vcore-DVFS PCM image. `mt_idle_mt6797.c` only enters dpidle/soidle/mcidle after
multimedia clock, power-domain, and PLL checks pass, and the MT6797 dpidle
hooks change PMIC-wrapper state plus MIPID/MIPIC/MDPLLGP/SSUSB 26 MHz clocks.
These paths are not equivalent to naming a generic PSCI idle state, so the
mainline series leaves them disabled and does not redistribute the embedded
or dynamically loaded images.

The vendor DT resource nodes are:

| Block | Register windows | IRQ | Vendor resources | Mainline status |
| --- | --- | --- | --- | --- |
| thermal controller | `0x1100b000 + 0x1000` | SPI 78 LOW | `INFRA_THERM` (`therm-main`) | Linux 7.1.3's generic `auxadc_thermal` bank architecture is reusable; the local disabled variant supplies MT6797 timing, valid-mask, buffer, IRQ/protection, and conversion data. Keep the DT resource disabled pending calibration and runtime safety evidence |
| thermal AUXADC | `0x11001000 + 0x1000` | SPI 74 | `INFRA_AUXADC` (`auxadc-main`) | Reuse the generic `mt6577_auxadc` register-shape layer as a candidate for channel 11 and the clock contract; keep the node disabled until the indirect thermal-controller path is implemented and validated |
| EEM/PTP calibration | `0x1100b000 + 0x1000` (shared with thermal controller) | SPI 129 LOW | `MFG_BG3D`, `SCP_SYS_MFG`, `INFRA_THERM` | no MT6797 EEM/SVS match; Linux SVS phase/error and OPP-adjustment patterns are reusable, but MT6797 EEM register, efuse, clock/power, and DA9214 contracts need a dedicated variant/provider; do not add an independent overlapping MMIO node |
| DVFSP/CSPM | `0x11015000 + 0x1000`; CSRAM `0x0012a000 + 0x3000` | SPI 161 LOW | `INFRA_I2C_APPM` (`i2c`) | mainline read-only stopped-state handoff maps CSPM only; an independently mapping clock backend conflicts with that claim and is rejected pending one owner/shared accessor; no PCM loader/start path or writable provider |

The TOPRGU watchdog is a separate always-on safety resource at
`0x10007000`. The vendor DT and live flattened tree agree on `GIC_SPI 137`
with falling-edge polarity; the vendor kernel reports this as global IRQ169
(`mt_wdt`) with zero events in the sample. The vendor WDK emits an external
watchdog keepalive about every 20 seconds, but it does not expose Linux's
standard watchdog core or `/dev/watchdog`. Linux 7.1.3 already implements the
same register keys, timeout conversion, restart sequence, and reset-controller
shape through `mtk_wdt`; the Gemini board DTS patch only adds the missing bark IRQ to the
board node. The private WDK, SPM request bits, modem watchdog routes, and
reset policy remain evidence, not mainline ABI. See the [watchdog recovery
experiment](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-mt6797-watchdog-recovery/README.md)
and its [mainline design result](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-mt6797-watchdog-recovery/results/mt6797-watchdog-mainline-design.md).
The Linux probe may write `WDT_LENGTH` and reload `WDT_RST` if firmware left
TOPRGU enabled, so a first mainline probe is state-changing until a quiescent
handoff is proven; see the [probe safety audit](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-mt6797-watchdog-recovery/results/watchdog-probe-safety-audit-20260713.txt)
and [boot-policy audit](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-mt6797-watchdog-recovery/results/mainline-watchdog-current-72-policy-20260714.txt).
The current config also sets `CONFIG_WATCHDOG_HANDLE_BOOT_ENABLED=y`, which
keeps a firmware-running timer pinged before userspace takes over.

In the vendor's LK source,
the MT6797 watchdog has a raw `WDT_STATUS` reader for offset `0x0c`, but that
reader has no caller and LK initialization does not write the status register.
Exact Linux 7.1.3 maps TOPRGU before `mtk_wdt_init()`, providing a read-only
capture point before Linux changes watchdog controls. Preservation makes the
raw word useful evidence; it does not make any bit pattern a completed-reset
or fresh-secure-epoch attestation. See the [A34 provenance-owner
audit](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-08-21-mainline-a72-a34-provenance-owner-audit/README.md).

The exact shipping preloader refines that boundary. Its TOPRGU initializer
captures raw status and entry-time `INTERVAL` before changing either. It maps
raw status into the retained preloader word, while a separate private
classifier assigns power-off/on class `4` only for raw zero plus the default
stage marker `INTERVAL[1:0] == 3`. The retained word is therefore a lossy
projection of raw status, not independent evidence. The positive class is not
written to ram-console; preloader and pinned LK overwrite the interval, and LK
does not export its derived Boolean. The analyzed preloader-private cell is
also not safely readable from Linux: one bounded read-only Gemian access did
not return and made the unit unreachable, so that access route is closed to
repetition. See the [platform-reset classifier
audit](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-08-21-mainline-platform-reset-classifier-audit/README.md).

The direct A34 recovery-state audit also distinguishes the historical raw
reference from a current owner-safe observation. The exact first natural CPU8
cycle returned identical pre/post DA921x, six-word SPM, twelve-word secure,
protected-clock, and MP2 DCM values. Current mainline cannot yet reproduce that
claim: its A72 power observer is a probe-time cache with only two SPM words,
DCM, and one PLL word; it exposes no PWRAP reset state or generation, and the
Gemini DTS deletes its node. The protected clock and secure readback nodes are
disabled, the DA921x fresh snapshot is private to its provider transaction,
and no MT6797 A72 CCI state source or atomic compositor exists. See the
[direct recovery-state audit](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-08-21-mainline-a34-direct-recovery-state-audit/README.md).

The follow-on source audit identifies the MT6797 A72 CCI boundary without
promoting the generic ARM CCI driver. The vendor DT's physical window is
`0x10390000`--`0x1039ffff`; the exact secure MP2 path selects port control
`0x10396000`, where bits 1:0 request DVM and snoop participation, and polls the
global change-pending bit at `0x1039000c`. An earlier effect-inventory row
incorrectly used `0x1039600c`; bounded re-analysis of the same payload and the
vendor global-status definition correct that address while retaining the
adjacent MP2 control accesses. Mainline's generic CCI-400 control model has
only five ports through `+0x5000`, has no typed read-only getter, and cannot
honestly own the source-proven MT6797 MP2 port.

The same audit pins the A72 platform read set: SPM CPU status at
`+0x188/+0x18c` (CPU8 bit 7 and CPU9 bit 6, with vendor on-state derived from
their intersection), MP2 cluster/core controls at `+0x218/+0x240/+0x244`,
`B_EXT_BUCK_ISO` at `+0x290` bit 1, TOPRGU PWRAP reset at `WDT_SWSYSRST` bit
11, and MP2 synchronous DCM at `0x10222274` bits 6:0. The general SPM
`+0x180/+0x184` pair is context for non-CPU domains, not a full-word A72
predicate. A default-off read-only source can capture these fields, but only
the later A72 transition/hotplug owner can exclude an in-flight secure PSCI
writer through publication. See the [CCI/platform-state owner
audit](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-08-21-mainline-a72-cci-platform-state-owner-audit/README.md).

The IRQ-bearing watchdog description did not register a watchdog device,
while the otherwise equivalent no-IRQ description bound `10007000.watchdog`
to `mtk-wdt`, exposed `/dev/watchdog0`, and reported a 31-second timeout with
no pretimeout interface. MediaTek SYSIRQ can translate the live falling-edge
description for the parent GIC, so the failed registration does not by itself
invalidate the polarity. It leaves the optional SPI137 request, bark, and
pretimeout path unproved.

The single-stage no-IRQ timeout path has reset the named unit after one
userspace handoff ping, including while CPUs 0–7 were online. Returned
firmware consistently classified the event as watchdog/reboot, but its PMIC
watchdog flags varied between observations. Preserve that as a reset-reason
propagation discrepancy; it does not weaken attribution to the observed
TOPRGU expiry path or establish repeatability across units.

Ordinary kernel restart is a separate proven path. MT6797 selects TOPRGU
restart priority 255 ahead of PSCI priority 129. One attended request, with no
userspace watchdog, countdown, or fallback, reached the final retained kernel
restart line 27.854 ms after its marker and returned to a changed-boot-ID
known-good system. The callback was not separately traced, and the returned
watchdog-class reason cannot distinguish TOPRGU software reset from expiry.
See the [watchdog registration audit](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-17-uart-pstore-observability/results/watchdog-registration-audit-20260718.txt),
[watchdog recovery records](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-mt6797-watchdog-recovery/README.md),
and [kernel restart record](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-20-mt6797-kernel-restart-diagnostic/README.md).

The live kernel enumerates 13 vendor thermal zones, all with
`mode=disabled` and `policy=backward_compatible`. `mtktscpu` was about 25.1 °C
and `mtktsbattery` 23.0 °C; `mtktspa=-127.0 °C`, `mtktsdram=2 m°C`, and
`mtktsimgsensor=-275.0 °C` are invalid/sentinel readings. The thermal IRQ is
global line 110, corresponding to vendor SPI 78, with zero count in the
sample. The live proc calibration fields were present and calibration was
enabled; the numeric gain/offset/temperature/ID/slope/VTS values remain in
the private capture and are intentionally not reproduced here.

The vendor source maps six logical banks to five sensor inputs: BIG/TS_MCU1,
GPU/TS_MCU4, SOC/TS_MCU2+TS_MCU3, CPU-L/TS_MCU2, CPU-LL/TS_MCU2, and
MCUCCI/TS_MCU2. It extracts gain, offset, calibration temperature, ID, slope,
and five VTS offsets from efuse words at `0x10206180`, `0x10206184`, and
`0x10206188`, then applies an ID-dependent integer raw-to-temperature formula.
The controller selects banks through `PTPCORESEL`, samples `TEMPMSR0..3`, and
uses AUXADC channel 11 plus indirect valid/voltage data. This is a distinct
thermal-controller/AUXADC contract rather than a generic IIO ADC-only path.

The exact MT6797 reset and initialization transaction is now also source
pinned. Thermal reset input 0 asserts through infracfg RST0 SET at `+0x120` and
deasserts through CLEAR at `+0x124`; `+0x128` is RST0 status, not a second reset
bank. PMIC-wrapper reset input 1 translates to internal bank 1 bit 0 and uses
the RST2 SET/CLEAR pair `+0x140/+0x144`. The repaired local provider exposes
only those two compact public inputs, rejects the historical linear input 64,
and bounds-checks the translated bank before deriving any register. The
thermal node still has no reset phandle, while PMIC wrap is the sole current
infracfg-reset consumer. Its dedicated regression now passes the corrected
reset with MT6351 VEMC/VIO18, eMMC, USB, console, and CPU0--7 serviceability
while CPUs 8--9 remain present but offline. The intervening RST1
`+0x130/+0x134` pair follows the mainline MediaTek
bank convention but remains quarantined until an MT6797 primary source closes
it. See the [reset-repair experiment](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-09-03-mt6797-infracfg-reset-repair/README.md)
and [corrected-reset runtime](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-09-04-mt6797-pwrap-reset-serviceability/README.md).

MT6797 standalone AUXADC conversion polls `CON2[0]` idle before clearing and
triggering a channel. Its optional power helper can set `AUXADC_MISC[14]`, but
the pinned Gemini vendor defconfig leaves `CONFIG_AUXADC_NEED_POWER_ON` unset
and performs no such write. The current local IIO match both inherits an
MT8173 order that checks global idle after trigger and sets bit 14
unconditionally. The first thermal observer must keep the standalone IIO node
disabled, preserve the unresolved bit, and give the thermal driver sole,
explicit ownership of clock, channel-11 mode, teardown, and resume state.

Thermal sensor-buffer enable preserves unrelated APMIXED `TS_CON1` fields and
clears only bits 5:4, followed by a 200-microsecond delay and verification.
Initialization pauses and disables sensing, prepares all six banks while
channel 11 and `TEMPMONCTL0` remain off, then commits channel 11 once, enables
every bank, and releases all pause bits. The current local driver changes
unrelated `TS_CON1` bits, releases sampling before bank setup, and enables each
bank before its final write-control programming. It also lacks a first-valid
sample gate, IRQ ownership, hardware-protection owner, and complete unwind/PM
path. These are durable source constraints, not runtime support. See the
[transaction audit](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-09-03-mt6797-thermal-auxadc-transaction-audit/README.md).

See the [MT6797 thermal recovery experiment](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-13-mt6797-thermal-recovery/README.md),
its [source validation](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-13-mt6797-thermal-recovery/results/mainline-thermal-source-validation.txt),
and the disabled-only [resource patch](https://github.com/ixoo/gemini-pda-linux/blob/main/patches/v7.1.3/0046-arm64-dts-mediatek-mt6797-add-disabled-thermal-dvfsp-resources.patch).

CPU0 exposes vendor cpuidle states `dpidle`, `SODI3`, `SODI`, `MCDI`, `slidle`,
and `rgidle`/WFI. Only WFI had non-zero usage in the sample. The vendor DT
uses PSCI suspend parameters `0x0010000` and `0x1010000`; mainline currently
has the generic PSCI node but no MT6797 idle-state description. `/sys/power/state`
reports `freeze mem`, but no suspend was attempted. Recurring vendor logs say
DP/SODI3/SODI did not enter and show dpidle/soidle block counters, which is
evidence of vendor gating rather than proof that generic `mem` is safe.

Linux 7.1.3's generic ARM64/PSCI topology is reusable. Its MediaTek cpufreq
driver has no `mt6797` match and expects standard CPU/intermediate clocks,
regulators, and OPP bindings. Its voltage-tracking and clock-reparenting
helpers are useful above a proven MT6797 backend, but the direct PLL/mux,
efuse/date calibration, CCI, and DA9214 contract justify an MT6797 variant or
new driver if they cannot be represented by the generic data path. Linux also
has an MT6797 CCF provider for main/universal and peripheral PLLs, but its
current source exposes no ARMPLL definitions, CPU muxes, or CCI PLL clock;
adding only a cpufreq compatible would therefore leave the `clk_set_rate()`
path without a vendor CPU clock owner. Linux 7.1.3 also has a generic
MediaTek SVS provider with NVMEM calibration and
`dev_pm_opp_adjust_voltage()` support, but it matches only newer SVS SoCs and
does not cover the MT6797 EEM register/resource contract. The generic AUXADC
and AUXADC-thermal drivers did not originally have an `mt6797` match. The local
disabled-only matches recover the bank topology, ADC-OE conversion, `0x2c`
valid mask, `0x492` filter, and `0x30d` poll value, but the exact transaction
audit rejects their reset, power, idle, APMIXED, enable, first-valid,
IRQ/protection, and lifecycle boundaries. An unrelated SoC's calibration or
transaction order must not be reused. The local boundary continues to record
only disabled DT resources.
A future chipset-specific cpufreq, thermal, or SPM driver must start disabled
and preserve explicit voltage,
calibration, and firmware safety boundaries. See the
[cpufreq/DTS API gap](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-cpufreq-thermal-suspend-recovery/results/mainline-cpufreq-dt-gap.md), the
[CPU/DVFS recovery experiment](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-cpufreq-thermal-suspend-recovery/README.md)
and its [source-level mainline design result](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-cpufreq-thermal-suspend-recovery/results/mt6797-pm-mainline-design.md),
the [CPU-DVFS source validation](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-cpufreq-thermal-suspend-recovery/results/mainline-cpufreq-source-validation.txt),
the [EEM/PTP calibration contract](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-cpufreq-thermal-suspend-recovery/results/eem-calibration-contract.md),
the reproducible [contract analyzer](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-cpufreq-thermal-suspend-recovery/scripts/analyze-mt6797-pm-contract.sh),
and its disabled-only [patch 46](https://github.com/ixoo/gemini-pda-linux/blob/main/patches/v7.1.3/0046-arm64-dts-mediatek-mt6797-add-disabled-thermal-dvfsp-resources.patch).

## Sensors and IIO boundary

The live Gemini exposes the sensor bus as I2C1 at `0x11008000` (controller SPI
85, `INFRA_I2C1` and `INFRA_AP_DMA`). The physical-node names and vendor binding
state are:

| Address | Live node/name | Vendor driver state | Mainline interpretation |
| --- | --- | --- | --- |
| `0x30` | `msensor_mmc3530` | unbound | MMC3530 candidate; Linux 7.1.3 has no matching driver |
| `0x48` | `alsps` | vendor `stk3x1x` | STK3X1X-named ALS/proximity path; the upstream STK3310-family register model is a reuse candidate, but product/revision and board resources remain unverified |
| `0x5f` | `humidity` | unbound | Humidity candidate; vendor source calls it HTS221, while mainline uses `st,hts221` |
| `0x68` | `gsensor_bmi160` | vendor `bmi160_acc` | BMI160-compatible software path; static probe rewrites the client address to `0x69`; confirm the physical chip before selecting the upstream node |
| `0x69` | `gyro_bmi160` | vendor `bmi160_gyro` | Second vendor client in the legacy split; its probe also forces `0x69`, so do not infer a second physical chip |
| `0x6a`, `0x6b` | alternate `gsensor`/`gyro` | unbound | Vendor fallback nodes, not evidence of additional parts |
| `0x77` | `barometer` | unbound | Barometer candidate; vendor source calls it BMP280, while mainline uses `bosch,bmp280` |

The vendor kernel has no IIO devices and reports `CONFIG_IIO` unset. Its sensor
HAL instead creates misc/input classes for physical and fused logical sensors.
The vendor DTS separately lists LSM6DS3, BMI160, STK3X1X, MMC3530, BMP280, and
HTS221 configuration candidates; those descriptions must not be treated as
chip identity for every address. Public Gemian hardware notes also report
early X25 units with BMI160 instead of LSM6DS3, so the IMU choice is a board
variant question. Mainline should model one standard IMU per physical chip
after a safe identity probe.

The recovered probe code makes the address split explicit: both vendor probe
functions store `0x69` into the Linux `i2c_client.addr` field before their
register transactions. The gyro path validates an ID in `0xd0`–`0xd3`; the
accelerator path reads register `0x00` but does not visibly reject a mismatch.
This is software-path evidence only; the normalized disassembly is in the
[vendor IMU probe record](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-sensor-iio-recovery/results/vendor-imu-probe.txt).

What mainline found on this bus, and which candidates answer, is in
[Gemini I2C1 sensors](gemini-sensors.md). The table above is the vendor's view. Its
"no matching driver" for `0x30` is also out of date: the vendor's driver family is
the upstream `mmc35240` register model, though nothing answers there on this unit. See the
[sensor/IIO recovery experiment](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-sensor-iio-recovery/README.md)
for the capture.

A fresh 2026-07-14 read-only capture reproduces the same eight I2C1 client
addresses and the same `stk3x1x`, `bmi160_acc`, and `bmi160_gyro` bindings. It
still exposes no IIO device; the legacy metadata remains direction 7 with
accelerometer/gyroscope event devices 5/6 and gyroscope status `0x69`/`V1.0`.
The private capture is mode-0600 under `artifacts/`; the sanitized comparison
is [`live-sensors-repeat-20260714.txt`](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-sensor-iio-recovery/results/live-sensors-repeat-20260714.txt).

Linux 7.1.3 already provides `BMI160_I2C`, `BMP280_I2C`, `HTS221_I2C`, and an
LSM6DS3-family IIO driver, plus the closest MEMSIC `MMC35240` magnetometer
driver and an STK3310-family light/proximity driver. Patch 52 adds IIO configuration and a disabled-only standard
`bosch,bmi160` node at `0x69` with the recovered mount matrix. It intentionally
does not guess the two supplies or GPIO65 interrupt electrical mode. Static HAL disassembly shows that the legacy userspace decoder only
scales ABS X/Y/Z values; it does not apply that transform. Recover the
kernel-side `sign[]`/`map[]` matrix before writing a mainline `mount-matrix`;
the recovered table resolves direction 7 to
`sign={-1,-1,-1}`, `map={1,0,2}` (`out=(-raw_y,-raw_x,-raw_z)`), equivalent to
`mount-matrix = "0", "-1", "0", "-1", "0", "0", "0", "0", "-1"`.
The recovered BMI160 data paths apply the sign/map before the legacy
input-event boundary, so this is not a HAL-only convention.
The vendor STK3X1X register header and read-only kernel disassembly match the
upstream STK3310-family state/control, threshold, flag, data, and product-ID
(`0x3e`) model. The vendor ID test is broader than the upstream explicit ID
list, and the live product/revision bytes are not safely captured. Prepare the
existing `STK3310` module, but do not add a generic `sensortek,stk3x1x` alias or
enable a board node until the ID, VDD/VIO rails, and GPIO88/EINT11 contract are
verified. If those differ, add a chip-specific driver; MMC35240 reuse remains
unjustified. Virtual step, rotation, gesture, and fusion nodes remain userspace
policy. See the [STK3310 reuse audit](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-sensor-iio-recovery/results/stk3310-reuse-audit.txt).

The captured HAL maps `m_alsps_misc` to input event 4, `m_acc_misc` to event 5,
and `m_gyro_misc` to event 6 through `*devnum` files. It then reads standard
Linux input events; no userspace I2C access is required for the vendor ABI. The
binary symbol table exposes STK3X1X and BMI160 register-level code but no
MMC3530 implementation, which is negative evidence against treating the
`0x30` DT node as a working magnetometer.

The normalized HAL event and scaling evidence is in the [axis contract](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-sensor-iio-recovery/results/hal-axis-contract.txt).

The complete read-only capture, vendor-source audit, and Linux 7.1.3 file list
are in the [sensor/IIO recovery experiment](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-sensor-iio-recovery/README.md).

## Storage

### Live controller description

| Property | MSDC0 / eMMC | MSDC1 / microSD |
| --- | --- | --- |
| Address | `0x11230000` | `0x11240000` |
| IRQ | SPI 79 LOW | SPI 80 LOW |
| Clock | `CLK_INFRA_MSDC0` (ID 33) | `CLK_INFRA_MSDC1` (ID 35) |
| Bus width | 8 | 4 |
| Maximum frequency | 200 MHz | 200 MHz |
| Media | non-removable | removable, card detect GPIO67 / EINT6; vendor GPIO flags 0 and `cd_level = 1` |
| Advertised modes | MMC high speed, HS200 1.8 V, HS400 1.8 V | downstream source advertises SD high speed and SDR12/25/50/104 |
| Pinctrl | vendor inline pad settings | `default` and `insert_cfg`, plus downstream speed-specific drive settings |

The public 4.9 Gemini port enables MSDC0 with the same address, IRQ, 8-bit bus,
200 MHz ceiling, and eMMC modes. This is useful corroboration for an initial
read-only root/storage milestone. Its MSDC1 clock reference incorrectly points
at the MSDC0 gate, whereas the live tree resolves MSDC1 to clock ID 35; prefer
the live value.

The MT6797 register layout is not the older MT6795 variant currently present in
Linux 7.1.3. Vendor definitions show:

- a 12-bit clock divider and clock-mode bits at 20–22;
- `MSDC_PAD_TUNE0` at `0xf0` and `MSDC_PAD_TUNE1` at `0xf4`;
- separate `MSDC_PAD_TUNE0`/`MSDC_PAD_TUNE1` fields and downstream automatic
  tuning, including an HS400-specific path;
- a nominal 33-bit DMA mask in the downstream driver, but every GPD, BD, and
  payload address is truncated to 32 bits and SUPPORT64G is never enabled.

This makes the newer `mt6779_compat` shape a useful comparison, but it is not a
drop-in match. On MT6797, offset `0x228` is eMMC block length rather than the
newer FIFO configuration register, and the vendor map has no enhanced-RX
register at `0x64`. The local compatibility record consequently enables the
12-bit divider, asynchronous FIFO, and data tuning while leaving stop-clock
fix, enhanced RX, busy-check, and 64G DMA disabled.

A source-audited live snapshot confirms MSDC0 at 200 MHz, 8-bit MMC HS400 and
1.8 V signaling. Its PATCH_BIT1 bit 7 is set, SUPPORT64G is clear, the DMA high
address register is zero, and PAD_TUNE0 is active. MSDC1 had no card, a zero
clock, and powered-off IOS state. These results prove the vendor performance
ceiling but do not justify enabling HS200/HS400 in the current conservative
mainline policy. See
the [MSDC recovery experiment](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-mt6797-msdc-recovery/README.md).

Downstream power code identifies the rail relationship:

- eMMC uses `VEMC`, nominally requested at 3.0 V with device-specific PMIC
  calibration;
- microSD card power uses `VMCH`, nominally 3.0 V;
- microSD I/O uses `VMC`, switching between 3.0 V and 1.8 V.

The retained microSD driver interprets GPIO67 high as card-present using a
separate one-byte `cd_level` property. Its power setup also adjusts VMCH/VMC
trim fields outside ordinary regulator requests. These compiled contracts
and their limits are recorded in the
[microSD follow-up](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-mt6797-msdc-recovery/MICROSD_CONTRACT.md);
physical switch polarity and mainline power transitions remain unverified.
The retained helper's off request clears software status without disabling the
regulator, so an off IOS state is not evidence of rail removal. The
[power-state review](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-mt6797-msdc-recovery/MICROSD_POWER.md)
records this distinction and the normal regulator path's trim preservation.

Therefore mainline `vmmc-supply`/`vqmmc-supply` wiring depends on real MT6351
regulator support. A fixed-regulator shortcut would lose voltage switching and
can be unsafe. The accepted local policy caps MSDC0 at a conservative mode
until the VEMC selector and calibration behavior are understood.

The local Gemini board DTS now wires eMMC `vmmc` to VEMC and `vqmmc` to the
fixed 1.8 V VIO18 rail. The latter is consistent with the live 1.8 V IOS state,
VIO18 being enabled, and established MediaTek eMMC board wiring, but remains a
hardware inference rather than a schematic-confirmed net name. It is marked
always-on initially because the vendor storage code never controls it and
other unmodeled consumers may share the rail. MSDC0 is capped at 25 MHz with
no high-speed capability flags.

The source hashes, compatibility-field decisions, and bring-up gates are
recorded in the [MT6797 MSDC mainline design](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-mt6797-msdc-recovery/results/mt6797-msdc-mainline-design.md).

The local implementation carries the MT6797 MSDC compatibility record and a
conservative Gemini eMMC node. On the named unit the block layer exposes the
live GPT and supports guarded reads plus development writes to explicitly
resolved, inactive `boot2`. This is partial eMMC serviceability, not broad
storage reliability, filesystem, high-speed-mode, or suspend evidence. See
the [MSDC recovery record](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-mt6797-msdc-recovery/README.md)
and [eMMC development-access record](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-25-emmc-development/README.md).

The storage probe itself is not passive. Linux `mtk-sd` enables clocks, resets
and programs the controller before calling `mmc_add_host()`; the MMC core then
powers up and schedules eMMC identification. `set_ios()` may change VEMC and
VIO18 through the MT6351 regulator framework, and voltage switching may select
the UHS pinctrl state. The current 25 MHz/no-HS board policy is conservative
but does not eliminate those ownership transitions. The complete classification
and source hashes are in the [MSDC probe-safety audit](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-mt6797-msdc-recovery/results/mainline-msdc-probe-safety-audit-20260714.txt).

The same live DT describes an RT9466 at I2C0 `0x53`, including a
`primary_charger` label and charge-current/voltage limits, but that device is
unbound. The running charger driver is BQ25890 at `0x6b`, named
`sw_charger` with the vendor compatible `mediatek,sw_charger`; I2C0 `0x70` is
named `buck_boost` and is bound to FAN49101. An old `bq24261@6b` node is also
present under a different DT path, but it is an alternative description at the
same address. This is a concrete warning that an enabled-looking vendor node
can be an inactive board alternative: the RT9466 settings and stale BQ24261
node are not evidence for the populated charger.

The upstream BQ25890-family power-supply driver supports BQ25896. One reviewed
Gemian read returned `0x14 = 0x06`, PN zero/revision two, matching that part's
identity fields. New kernel messages corroborated the exact read request and
cached value, but the vendor interface hides transfer status and uses a shared
cache. See the [identity result and limits](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-charger-power-recovery/CHARGER_ID.md).
Interrupt ownership, battery/system-rail wiring, conservative limits and safe
mainline operation remain unproved. The vendor's ordinary presence check only
reads register `0x03`; its driver name alone does not prove a BQ part number.
Upstream checks the `0x14` fields, but unknown revisions with PN zero fall back
to BQ25892. That fallback is not an identity pass. The historical
[BQ25890 reuse audit](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-charger-power-recovery/results/bq25890-reuse-audit-20260713.txt)
records the earlier source comparison. Linux's
FAN53555 regulator is not a safe name-based substitute for FAN49101. The
historical vendor probe logged manufacturer `0x83` and die ID `0x06`, but the
source-derived 603 mV voltage table used by patch 0055 conflicts with onsemi's
published output specifications. That draft is not a reusable regulator
foundation; its voltage/enable contract and read-only-probe claim are withdrawn.
The node remains disabled. See the
[USB VBUS ownership and FAN49101 correction](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-09-08-usb-vbus-ownership/README.md)
for exact source inputs, manufacturer counterevidence and remaining protocol
and rail-ownership requirements. The historical identity observation remains in
[live-charger-battery-recovery-20260714.txt](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-charger-power-recovery/results/live-charger-battery-recovery-20260714.txt).
The vendor battery meter
and charger interface remain private HALs; they must be replaced by standard
power_supply plus IIO/fuel-gauge interfaces rather than copied wholesale. See
the [charger/fuel-gauge recovery experiment](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-charger-power-recovery/README.md)
and its [mainline design result](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-charger-power-recovery/results/mt6797-charger-mainline-design.md).

The local Gemini description leaves the charger controller and FAN49101 child
disabled and contains no BQ25890, RT9466, battery, or fuel-gauge consumer.
Available generic charger drivers provide implementation candidates; the local
FAN49101 draft requires a corrected silicon contract before reuse. Neither
establishes runtime charger or battery support.

## PMIC wrapper, MT6351, and EINT

A source-audited wrapper read returned HWCID `0x5140` and SWCID `0x5120`,
confirming an MT6351 E2 rather than merely repeating its DT label. The full
method, regulator fields, RTC layout, and MFD plan are in the
[MT6351 recovery experiment](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-11-mt6351-pmic-recovery/README.md).

The clock chip's year counts from 1968 in Gemian. Linux's `rtc-mt6397` counts from 1900, so what it wrote for
2026 came up in Gemian as 2094. Our
[patch 1048](https://github.com/ixoo/gemini-pda-linux/blob/main/patches/v7.3.8/1048-rtc-mt6397-count-the-MT6351-s-year-from-1968.patch)
counts from 1968 too; after it had run, Gemian started with the right date
([record](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-12-14-gemini-installer/README.md#on-a-real-gemini)).

The wrapper's real clock candidates are `CLK_TOP_MUX_PMICSPI` and
`CLK_INFRA_PMIC_AP`; both report 26 MHz live. The partial 4.9 port's dummy
40 MHz wrapper clock is not hardware evidence. Linux 7.1.3 already contains
MT6797 wrapper register data and the MT6351 16-bit slave regmap. Its pwrap data
requires a reset. The local infracfg provider now maps compact public PMIC-wrap
input 1 to the source-proven RST2 SET/CLEAR pair `0x140/0x144`; it no longer
accepts the incorrect historical linear input 64. The local pwrap node carries
the recovered clocks, reset, SPI178, and an MT6351 child whose level-high
interrupt is EINT176. The dedicated corrected-reset runtime binds the wrapper,
MT6351 core and regulator child, VEMC/VIO18, and eMMC with zero targeted errors
while retaining USB, console, all eight A53s, and the present-but-offline A72
pair. This establishes serviceability for that exact reset consumer, not the
complete regulator tree, suspend/resume, or thermal behavior. See the
[serviceability result](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-09-04-mt6797-pwrap-reset-serviceability/README.md).

The PMIC external signal follows pseudo-GPIO262 to EINT176, level high with a
1000 microsecond downstream debounce request. GPIO262 is outside the physical
GPIO0–261 range and must never be programmed as a normal pin. The EINT block's
parent is GIC SPI170. The decoded map also confirms GPIO67→EINT6 for microSD,
GPIO85→EINT8 for touch, and GPIO88→EINT11 for the light/proximity candidate.
The repeated decoder check is recorded in the [2026-07-14 EINT map
recheck](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-mt6797-eint-recovery/results/eint-map-recheck-20260714.txt):
only the v5 capture contains the full decoded property, and its 172 entries
match the current Linux header; earlier inventory captures are negative
evidence rather than alternate maps.

The live EINT node also describes built-in EINT186 on alternate mux modes of
GPIO61, GPIO93, GPIO107, and GPIO181, plus four optional direct-to-GIC routing
slots targeting SPIs 206–209. No captured consumer uses the direct-routing
extension. The mainline summary-IRQ path therefore does not need to reproduce
that optional optimization for initial support.

This changes the dependency boundary: MT6351 MFD/IRQ support cannot work until
MT6797 EINT support exists. The local implementation uses the MediaTek core's
existing virtual-GPIO mechanism for EINT176 and EINT186 and leaves the physical
GPIO register ranges capped at 261. The subsequent local MFD patch adds the
confirmed four-bank, 64-source flat interrupt domain; regulator and board work
can now consume it instead of relying on fixed-regulator approximations. The
regulator series adds all nine bucks and 30 unique LDO controls. A mechanical
check ties every descriptor to the exact vendor register map, while live raw
reads prove the six reversed LDO selector tables and distinguish hardware
ON/sleep-controlled bucks from software-direct bucks.

The local implementation provides the confirmed MT6351 E2 revision gate,
four-bank interrupt domain, regulator controls, and the two eMMC rail
consumers. Static and probe-safety evidence is in the
[MT6351 recovery record](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-11-mt6351-pmic-recovery/README.md)
and [probe-safety audit](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-11-mt6351-pmic-recovery/results/mt6351-probe-safety-audit-20260714.txt).

Probe safety is a separate boundary: pwrap probe enables its clocks and writes
wrapper watchdog/timer/interrupt state even when firmware initialization is
already complete; an uninitialized wrapper also resets and reconfigures the
serial slave. MT6351 MFD probe masks all four PMIC interrupt-enable banks before
creating its IRQ domain. These are intentional ownership transitions, not
read-only identity checks. The Gemini board DT contains
`pwrap`, `pmic`, and `mt6351regulator` with no `status` property, so all three
are enabled by the implicit Device Tree default and probe in the local eMMC
profile. That narrow transition has enumerated eMMC; any change to it or
expansion of PMIC consumers still requires a non-primary boot, external
recovery, and before/after captures of wrapper state and PMIC masks.
See the [MT6351 probe-safety audit](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-11-mt6351-pmic-recovery/results/mt6351-probe-safety-audit-20260714.txt).

Gemian RTC time reads are stateful: the retained boot kernel writes BBPU
RELOAD and WRTGR, reads an additional counter at `0x4202`, and contains a
conditional alarm-programming fallback. The counter is outside the historical
RTC resource at `0x4000`–`0x403f`. These compiled-code facts prevent treating
procfs time reads as hardware-read-only or assuming that an MT6397 match alone
establishes MT6351 RTC compatibility. Exact evidence and remaining latch and
rollover questions are in the [RTC binary audit](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-11-mt6351-pmic-recovery/results/rtc-binary-audit-20260908.md).

The vendor pinctrl source itself is not a complete EINT map: it marks ordinary
pins `NO_EINT_SUPPORT` and leaves its EINT offset structure commented. The
dedicated MT6797 map and controller data are therefore a new mainline data
restoration, not a nearby-SoC driver reuse. See the [EINT/pinctrl recovery
experiment](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-mt6797-eint-recovery/README.md) and its
[mainline design result](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-mt6797-eint-recovery/results/mt6797-eint-mainline-design.md).

The buck analog readback is Gray-coded. Decoding it exactly matched the active
selector bank on all nine rails. This also exposed incorrect vendor diagnostic
voltages for five hardware-controlled bucks: that diagnostic always read the
inactive direct selector. VPA is a separate vendor defect—the hardware field is
six bits, so the confirmed 6.25 mV formula reaches 0.99375 V, not the generic
1.39375 V claimed by an unused 128-entry descriptor. These observations define
driver mechanics only; they do not establish safe OPP, coupling, ramp, or
suspend policy.

## M4U and SMI topology

The downstream M4U table describes one multimedia M4U with seven larbs. Larb 0
routes through M4U slave 1; larbs 1–6 route through slave 0. The vendor
translation-fault ID is `(larb << 7) | (port << 2)`. Mainline DT port IDs should
use the standard MediaTek `MTK_M4U_ID(larb, port)` encoding, not the fault ID.

| Larb | Ports | Functional clients |
| ---: | ---: | --- |
| 0 | 0–7 | primary OVL/RDMA/WDMA, 2-layer OVL, primary MDP RDMA/WDMA/WROT, fake |
| 1 | 0–9 | video decoder MC/PP/UFO/VLD/prediction/tile clients |
| 2 | 0–13 | camera output/statistics/raw clients |
| 3 | 0–14 | video/JPEG encoder and decoder clients |
| 4 | 0–3 | MJC motion/DMA clients |
| 5 | 0–9 | secondary OVL/RDMA/WDMA, overdrive, secondary MDP, fake |
| 6 | 0–9 | camera image input/output and DPE DMA clients |

The live driver binds `10205000.m4u` at Linux IRQ188, corresponding exactly to
SPI156. It had handled zero interrupts at capture and exposes no IOMMU groups.
All nine topology clocks are prepared once but gated, normally at 325 MHz; no
separate M4U block clock is exposed. See the
[M4U/SMI recovery experiment](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-mt6797-m4u-smi-recovery/README.md).

The M4U register contract selects upstream generation-1 invalidation offset
`0x38`, legacy IVRP encoding, reset/non-standard AXI handling, and the generic
`2 << 4` translation-fault protection selection. A dedicated MT6797 record
must omit both `HAS_BCLK` and the MT8173-specific fault-protection flag. A
read of always-on INFRACFG_AO `0xf00` returned `0x6d403a00`; bit 13 is set and
directly confirms that the 4-GiB remapping path is active. The SMI larbs use
their bitmap MMU-enable register
at `0xfc0`; SMI common initializes bus selection to `0x1554`, encoding one
two-bit field per larb. Linux 7.1.3 has no MT6797 M4U/SMI matches or
`mt6797-larb-port.h`, so copying MT6795's five-larb records is unjustified.

Live M4U control reads close the remaining initialization ambiguity. Offset
`0x38` is `3`; AXI and DCM-disable are zero; write-length bit 5 is clear;
control is `0x22`; and the older coherence, separate in-order-write, and
table-walk registers at `0x80`/`0x84`/`0x88` are `3`/`0`/`0`. The local
platform record therefore enables upstream write-throttling handling and a
dedicated legacy-misc path that reproduces those three vendor writes.

Linux 7.1 also omitted the CAM gate block at `0x1a000000` and MJC gate block at
`0x12000000`. The local clock patches add their seven and six public vendor
gates respectively. This closes the clock dependency for describing larb2 and
larb4, but does not yet establish runtime M4U support.

The local implementation adds a mechanically verified 71-port header,
dedicated M4U and SMI records, and a complete disabled SoC topology. The port
checker matches every name and larb/port tuple to the exact downstream table
and reports 63 ports on vendor slave 0 and eight larb0 ports on slave 1.
Runtime remains unknown because the fabric nodes are disabled.

The source-level check is reproducible with the [M4U/SMI contract
analyzer](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-mt6797-m4u-smi-recovery/scripts/analyze-mt6797-m4u-smi-contract.sh)
and its [mainline design result](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-mt6797-m4u-smi-recovery/results/mt6797-m4u-smi-mainline-design.md).
The analyzer preserves an important generation distinction: MT6797's M4U
larb MMU-enable register is `0xfc0`, matching Linux's MT8167 helper; the
nearby MT8173 helper uses `0xf00` and is not interchangeable.

The Mali GPU is absent from this M4U port list and exposes its own MMU IRQ.
Panfrost must not receive an MT6797 M4U `iommus` property without new evidence.

## Camera and SENINF boundary

The live vendor system identifies the active camera path as
`sp5509mipirawsls` (`/proc/AEON_CAMERA1`); `/proc/AEON_CAMERA0` reports
`non_sensor`. The runtime wrappers are `2-002d` (`camera_main`), `2-0072`
(`camera_main_af`/`MAINAF`), `3-000c` (`camera_sub_af`/`SUBAF`), `3-0036`
(`camera_sub`), and `8-0036` (`camera_main_hw`). Platform consumers are
`1a040000.kd_camera_hw1`/`image_sensor`, `1a040000.kd_camera_hw2`/
`image_sensor_bus2`, and `seninf0`–`seninf7`. These wrapper addresses and
modaliases describe vendor plumbing, not the sensor's physical address or
register identity.

The live I2C adapter topology maps the wrapper buses to `i2c2=0x11013000`,
`i2c3=0x11014000`, and `i2c8=0x11009000`. No pre-existing sysfs client object
was present at candidate sensor addresses `0x20` or `0x28` on buses 2, 3, or 8;
the collector only checked object existence and issued no I2C transaction. The
absence is therefore consistent with a dynamically created vendor client, not
evidence for or against either physical address.

The Planet vendor DTS supplies camera clocks and `vcama`/`vcamd`/`vcamaf`/
`vcamio`, with board pin groups for camera reset GPIO32/33, power-down GPIO28/29,
and rail GPIO73/254. The pinned vendor tree also contains a monolithic
`camera_isp.c` implementation: twelve private platform-compatible nodes cover
IMGSYS/DIP/CAMSYS/CAMTOP/CAM A/B and six CAMSV windows, while the legacy
initialization path explicitly maps SENINF0–3 and uses inner IMGSYS offsets for
additional receiver state. Its DTS declares CAMTOP/CAM A/B and CAMSV IRQs
247–249 and 252–257 (level-low), and its source configures camera output/raw
M4U ports on larb2 plus image/DPE ports on larb6. Six CAMSV register/IRQ nodes
but only CAMSV0–2 clocks and configured M4U ports are an unresolved source
discrepancy; do not enable by node count. The private `/dev/camera-isp`
ioctl/mmap ABI is evidence only, not a mainline interface. See the [MT6797
camera pipeline contract](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-13-camera-recovery/results/mt6797-camera-pipeline-contract.md).

The live capture has not yet established which sensor address, CSI-2 lane
count/link frequency, mode table, orientation, or AF actuator is fitted. A
bounded disassembly of the immutable vendor-kernel ELF recovers the SLS probe
transaction: 300 kHz, register `0x0f16`, raw ID `0x0556`, and candidate write-ID
bytes `0x40`/`0x50` (7-bit `0x20`/`0x28`). These are candidate design inputs,
not proof of the populated address or board sequencing; no streaming or
camera-register write was attempted.

The same ELF contains shared resource labels for `vcamd_sub`, `vcamaf`,
`vcama_sub`, `vcama_main2`, `vcamd_main2`, `vcamio_sub`, `vcamio_main2`, and
cam0/cam1/cam2 reset, power-down, and camera-LDO pin states. The vendor
`kdCISModulePowerOn` path is table-driven, so these labels do not recover the
exact SP5509 rail/reset order or module mapping.

Linux 7.1.3 contains a generic OV5675 V4L2 sensor driver and MT6797 camera
clock data, but no SP5509 driver and no matching MT6797 SENINF/CSI/CAM/CAMSV/ISP
media pipeline. The correct mainline boundary is therefore a new SP5509
sensor driver/binding plus a new MT6797 pipeline integration, reusing existing
clock, SMI/IOMMU, power, and reset providers only where the recovered contracts
match.
See the [camera recovery experiment](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-13-camera-recovery/README.md)
and its [source-validation result](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-13-camera-recovery/results/mainline-camera-source-validation.txt).
The [SP5509 ELF validation](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-13-camera-recovery/results/sp5509-vendor-elf-validation.txt)
records the bounded symbol/disassembly evidence.
The staged [mainline camera design boundary](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-13-camera-recovery/results/mt6797-camera-mainline-design.md)
maps these vendor objects to the standard V4L2/media-controller pieces still
needed.

## CMDQ/GCE contract

The Global Command Engine at `0x10212000` is live and actively executes the
Gemian display command queue. Its `mtk_cmdq` handler is registered as Linux
IRQ184, exactly SPI152 plus the GIC SPI base, and had handled 3,427 interrupts
across the reported CPU columns. The `infra_gce` clock is infracfg ID 10 at
136.5 MHz; it is unprepared and disabled at an idle sample and was observed
enabled during a source-audited status read, confirming activity-based gating.

The downstream DT also lists SPI153, but the vendor source requests it only
for an optional proprietary secure-world configuration. That interrupt is not
registered on this Gemian build. Mainline's GCE mailbox binding accepts one
interrupt and must describe only normal-world SPI152; secure display support
is a separate architecture problem, not a second upstream mailbox IRQ.

MT6797 has 16 threads with an active-low `0xffff` normal IRQ bitmap, a
0x80-byte thread stride, slot-cycle value `0x3200`, and direct unshifted
32-bit command-buffer addresses. Threads 12–14 are reserved by the vendor
stack for secure primary display, secondary display, and MDP. These mechanics
match Linux 7.1's MT8173 GCE platform record exactly: 16 threads, address
shift zero, and no software global-control fields. The local DTS therefore
uses `mediatek,mt6797-gce` with `mediatek,mt8173-gce` as its fallback rather
than adding duplicate mailbox driver data.

The vendor driver dynamically replaces logical event-enum values with SoC
values from DT. Mechanical comparison recovers 26 subsystem selectors and
112 event macros and matches 141 numeric properties across the pinned source,
running DT, and local header. MT6795's header cannot be reused: OVL0 SOF is 10
instead of 11, mutex0 stream EOF is 58 instead of 52, and DSI0 TE is 70
instead of 2. Live history confirms primary display on thread 0/priority 4,
primary memory output on thread 4, trigger loop on thread 7/priority 2, ESD
checks on thread 6, and screen capture on thread 3. See the
[CMDQ/GCE recovery experiment](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-mt6797-cmdq-gce-recovery/README.md),
its [source contract analyzer](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-mt6797-cmdq-gce-recovery/scripts/analyze-mt6797-cmdq-contract.sh),
and [mainline design result](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-mt6797-cmdq-gce-recovery/results/mt6797-cmdq-mainline-design.md).

The local provider is enabled because GCE is an independent infrastructure
mailbox and requires no multimedia power domain or consumer to probe. No
display or other client is attached yet. The local binding, object, and DT
contract validate statically; mainline runtime remains untested.

## MMSYS routing and reset contract

MT6797's MMSYS router occupies `0x14000000`–`0x14000fff`. Its display route
registers span `0x034`–`0x0a0`; two active-low 32-bit software-reset banks are
at `0x140` and `0x144`. The retained active Gemian dump reports both reset
banks as `0xffffffff`, and the local Linux record exposes them as 64 linear
reset IDs. The complete aperture is reachable by GCE through
`SUBSYS_1400XXXX`, offset zero, size `0x1000`; mailbox channels remain deferred
until a DRM consumer's thread and priority are independently established.
The panel `LCM_RST_B` output at `0x150` is separate from those two banks and is
not represented by the 64 linear reset IDs. The active vendor callback writes
0/1 to it directly; treating it as software-reset ID 64 would be incorrect.

The source-defined graph has five MOUT registers, five output selectors, and
twelve input selectors. Linux 7.1 can express 29 high-level routes. Each route
through vendor-only `OVL0_VIRTUAL` or `PATH0` is collapsed into multiple
`MMSYS_ROUTE()` writes for the adjacent Linux component pair; the generic core
already executes every matching entry. Routes involving `SPLIT0` and the
dual-DSI pseudo-component remain unsupported because the current DDP component
enum has no corresponding ID. They belong to the inactive R63419 dual-panel
alternative, not the Gemini's observed single-DSI path.

The source-audited `mtkfb` ring buffer retained this active path after the
display later entered sleep:

```text
OVL0-2L -> OVL1-2L -> OVL0 virtual -> COLOR0 -> CCORR -> AAL ->
GAMMA -> OD -> DITHER -> RDMA0 -> PATH0 -> UFOE -> DSI0
```

The decisive route values are OVL0/OVL1 output selectors `1`/`1`, virtual OVL
input `2`, OVL0/COLOR0 MOUT/SEL `1`/`1`, DITHER MOUT `1`, RDMA0/PATH0/UFOE
selectors all zero, and UFOE MOUT/DSI0 SEL `1`/`0`. The local checker matches
22 register offsets, all 29 collapsed routes, the 12 writes needed by this
active high-level chain, both reset banks, and the GCE tuple against the exact
Gemian and Linux trees.

See the [MMSYS routing recovery experiment](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-mt6797-mmsys-routing-recovery/README.md).

## Primary DRM component contract

The retained active display state distinguishes the real blocks from the
routing pseudo-components. Its primary hardware chain is OVL0, OVL0-2L,
OVL1-2L, COLOR0, CCORR, AAL, GAMMA, OD, DITHER, RDMA0, bypassed UFOE, and DSI0.
`OVL0 virtual` and `PATH0` exist only in the MMSYS routing model. At the latest
screen-sleep snapshot, all thirteen relevant gates remained prepared; every
rate-bearing gate reported 325 MHz. OVL0, both OVL-2L blocks, RDMA0, AAL, and
DSI0 also have registered live interrupt handlers at SPIs 213, 215, 216, 217,
223, and 229 respectively.

OVL uses the MT8173 register generation: layer addresses begin at `0xf40`, the
layer stride is `0x20`, and GMC fields are eight bits. MT6797 additionally
requires the data-path `LAYER_SMI_ID_EN` bit, as does upstream MT8167. OVL0 has
four layers while the two OVL-2L blocks have two usable layers each. The live
format word `0x010020ff` is upstream DRM `ABGR8888`: MT8173 ARGB8888 encoding,
byte swap, and alpha enable. RDMA0 uses the MT8173 generation too, including
its memory address at `0xf00`; the live FIFO field encodes 512 16-byte units,
establishing an 8 KiB FIFO.

COLOR begins at the MT8173 `0xc00` window. The remaining fixed functions use
the older register family, but unavailable proprietary implementation details
matter. In particular, Linux 7.1 unconditionally writes AAL output size at
`0x4d8`, while the complete retained MT6797 AAL register definition contains
no such register. A dedicated MT6797 data flag must suppress that write before
AAL is attached. The live `AAL_CFG=0x16` is vendor PQ policy, not a safe
upstream default. Patches 35–36 implement the missing-register guard and relay
default. CCORR uses 2.10 coefficients because the retained hardware fields are
12 bits; it remains in relay until a DRM CTM is installed. GAMMA exposes its
single 512-entry 10-bit LUT but also defaults to relay. OD stays in relay so
its internal dither does not compete with the exact-match separate DITHER
block. UFOE is physically present but its live `START=0x4` selects bypass.
DSI0 is a four-lane, burst-video MT8173-generation host with a retained 435 MHz
MIPI TX clock. Its command queue begins at `0x200`, VM command control begins at
`0x130`, and it lacks the newer shadow and size-control registers.

The MIPI-TX aperture shares MT8173 offsets but not its field layout. MT6797
places pre-divider at bits 3:2, post-divider at 6:4, and S2Q divider at 13:12;
the upstream MT8173 operations would instead write two TX-divider fields and a
post-divider across bits 9:1. MT6797's bandgap selector packing differs too.
The live clock/data lane words retain four-bit resistance trim at bits 11:8,
and the native sequence deliberately preserves those trim and bandgap voltage
fields. It uses divider ratios 1/2/4/8/16 over 50 MHz–1.25 GHz and pulses the
PCW-change register at `0x60` after PLL enable.

The local implementation supplies the recovered OVL/OVL-2L/RDMA and
fixed-function platform data, native MT6797 DSI host data, and
MT6797-specific PHY clock operations while retaining the shared MediaTek
frameworks. Disabled SoC nodes describe MIPI-TX0, DSI0, and the recovered
12-component primary path with the exact IRQ, clock, power-domain, M4U, and
GCE resources. Explicit `ovl-2l0` and `ovl-2l1` aliases preserve distinct DRM
component IDs. No board graph, DSI consumer, or panel consumer is enabled, so
mainline display runtime remains untested.

The shared NT36672E panel framework also contains a disabled Gemini descriptor
with 165 retained panel-register writes, provisional `outp`/`outn` supplies,
and descriptor-selected power/reset/suspend delays. Its compatible does not
assert a TPS65132 identity; panel bias, reset equivalence, and exact panel
identity remain gates.
See the [DRM component recovery experiment](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-mt6797-drm-component-recovery/README.md),
its [source contract analyzer](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-mt6797-drm-component-recovery/scripts/analyze-mt6797-drm-contract.sh),
and [mainline design result](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-mt6797-drm-component-recovery/results/mt6797-drm-mainline-design.md).

## Display mutex contract

The live display-mutex device is `1401f000.mm_mutex`, using the downstream
`mediatek,mm_mutex` compatible and a 4 KiB register aperture. Its handler is
Linux IRQ234, exactly SPI202 plus the GIC SPI base, level-low, and had handled
3,888 interrupts at the first snapshot. Neither the live debug clock tree nor
the complete MT6797 clock provider contains a mutex gate. The mainline record
must therefore use the existing no-clock path and attach the block to
`MT6797_POWER_DOMAIN_MM`.

The exact Gemian source defines ten hardware handles. The DDP manager allocates
handles 0–3, and handle 4 is reserved for a separate overlay software trigger.
Interrupt enable/status are at `0x000`/`0x004`; each handle has a 0x20-byte
stride with enable at `0x20`, acquire/status at `0x24`, reset at `0x28`, module
mask at `0x2c`, and SOF/EOF at `0x30`.

The positive module map is contiguous but MT6797-specific:

| Bit | Component | Bit | Component |
| ---: | --- | ---: | --- |
| 10 | OVL0 | 19 | CCORR |
| 11 | OVL1 | 20 | AAL |
| 12 | OVL0-2L | 21 | GAMMA |
| 13 | RDMA0 | 22 | OD |
| 14 | RDMA1 | 23 | DITHER |
| 15 | OVL1-2L | 24 | UFOE |
| 16 | WDMA0 | 25 | DSC |
| 17 | WDMA1 | 26 | PWM0 |
| 18 | COLOR0 |  |  |

Bits 2:0 of the SOF register select single/DSI0/DSI1/DPI0 as 0/1/2/3. Bits
8:6 independently encode EOF with the same values. The vendor video-mode path
selects both, making DSI0 `0x41`, DSI1 `0x82`, and DPI0 `0xc3`. The upstream
MT6795/MT8173 data cannot substitute because it lacks MT6797's two-layer
overlays, CCORR, DITHER, and DSC placement.

The GCE reaches this aperture through `SUBSYS_1401XXXX` (ID 2), offset
`0xf000`, size `0x1000`. Mutex0 and mutex1 stream-EOF events are 58 and 59.
The mechanical checker matches all 17 module tuples and the SOF/EOF, register,
IRQ, power, and GCE properties between the pinned Gemian source and local Linux
7.1 support.

The local implementation adds the dedicated compatible, platform record, and
standalone SoC node. The Gemini board keeps DSI, PHY, OVL, fixed-function, and
DPI nodes disabled and has no panel consumer. The mutex node is implicitly
enabled, but its Linux probe only maps the aperture and obtains its optional
clock; it performs no initial display register writes. Static contract
validation and the disabled display boundary are indexed by the
[display-mutex recovery experiment](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-mt6797-display-mutex-recovery/README.md)
and [input/display recovery experiment](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-input-backlight-recovery/README.md).

Direct physical reads are not a viable fallback on the running firmware:
DEVAPC rejected every root `devmem` access to this block and every returned
zero is invalid. That probe was stopped and removed from the collector. The
source-audited vendor debug callback uses the driver's mapping safely, but the
display domain was powered off at the immediate capture. A later
source-audited `mtkfb` read recovered its retained active boot-time dump:
mutex0 was enabled with module mask `0x05fcb400` and SOF/EOF `0x41`. The mask
decodes exactly to OVL0, OVL0-2L, RDMA0, OVL1-2L, COLOR0, CCORR, AAL, GAMMA,
OD, DITHER, UFOE, and PWM0, independently confirming both the component map
and DSI0 video-mode encoding.
See the [display-mutex recovery experiment](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-mt6797-display-mutex-recovery/README.md).

## Display register chain

All display component windows are 4 KiB:

| Component | Address | SPI |
| --- | ---: | ---: |
| OVL0 / OVL1 | `0x1400b000` / `0x1400c000` | 213 / 214 |
| OVL0-2L / OVL1-2L | `0x1400d000` / `0x1400e000` | 215 / 216 |
| RDMA0 / RDMA1 | `0x1400f000` / `0x14010000` | 217 / 218 |
| WDMA0 / WDMA1 | `0x14011000` / `0x14012000` | 219 / 220 |
| COLOR / CCORR / AAL | `0x14013000` / `0x14014000` / `0x14015000` | 221 / 222 / 223 |
| GAMMA / OD / DITHER | `0x14016000` / `0x14017000` / `0x14018000` | 224 / 225 / 226 |
| UFOE / DSC / SPLIT | `0x14019000` / `0x1401a000` / `0x1401b000` | 227 / 228 / none |
| DSI0 / DSI1 / DPI0 | `0x1401c000` / `0x1401d000` / `0x1401e000` | 229 / 230 / 231 |
| MM mutex | `0x1401f000` | 202 |

The running display selects the compiled-in
`aeon_nt36672_fhd_dsi_vdo_x600_xinli` LCM, not the root device tree's R63419
node. Debugfs reports 1080x2160, one DSI interface, video mode with CMDQ, and
`DISP_OPT_USE_DEVICE_TREE=0`; the kernel configuration applies physical
rotation 90 degrees. Source correlation recovers one DSI0 link, four lanes,
RGB888 burst video mode, and these downstream timings:

| Axis | Sync | Back porch | Active | Front porch |
| --- | ---: | ---: | ---: | ---: |
| Horizontal | 10 | 42 | 1080 | 42 |
| Vertical | 3 | 15 | 2160 | 10 |

The LCM requests a 440 MHz downstream DSI PLL setting, drives the dedicated
`LCM_RST_B` output through MMSYS offset `0x150` and pin 180's `LCM_RST`
function, enables positive/negative panel bias with GPIOs 60/251, and programs an
LP3101-named controller at I2C1 address `0x3e`. Its initialization and power
contract is documented in the
[panel-recovery experiment](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-11-gemini-panel-recovery/README.md).
Live pinctrl debug on the named device shows GPIO60 claimed by `aeon_gpio` in
GPIO mode, while GPIO180 and GPIO251 are unclaimed by gpiolib. This matches the
vendor's direct reset/bias callbacks but does not establish that a mainline
GPIO-reset sequence is electrically interchangeable.
The exact panel module and controller suffix are not independently identified
because the kernel-side vendor ID callback does not perform a read.

Linux 7.1's existing NT36672E driver is the correct framework candidate but
not a compatible data set. A mechanical comparison finds 167 Gemini commands,
234 upstream-variant commands, 69 overlapping page/register addresses, and
only four exact command/payload matches. Both use pages 10/20/21/24/25/26/27;
the upstream variant additionally writes 2a/2c/f0. Patch 43 extends that shared
driver with the Gemini mode, 165 panel-register writes, descriptor-selected
supplies and delays, while preserving the existing variant defaults. The
compatible and panel consumer remain disabled until the LP3101 bias provider,
reset equivalence, and panel identification are verified.

The `LP3101` bias name is itself contradicted by available primary
documentation. LowPowerSemi describes LP3101 as a fixed ±5.5–5.9 V DFN-12
charge pump, and its LP3101A datasheet exposes EN rather than I2C. The Gemini
shim instead matches Linux's TPS65132 protocol exactly: address `0x3e`, VPOS
and VNEG selectors at `0x00`/`0x01`, `0x0f` mapping to 5.5 V, and two output
enable GPIOs. This raises protocol confidence to high while leaving chip
identity unknown. No `ti,tps65132` compatible should be added without a board
marking, schematic, verified compatible part, or controlled measurement.

The vendor DSI helper also selects packet type by command ID: values below
`0xb0` use DCS packet IDs, while `0xb0` and above use generic packet IDs. The
Gemini descriptor preserves that boundary in a dedicated write helper rather
than sending the entire table through DCS. The pinned-source audit and static
implementation validation record this explicitly in the
[packet-semantics result](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-11-gemini-panel-recovery/results/nt36672-packet-semantics-20260714.txt)
and [panel validation](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-11-gemini-panel-recovery/results/mainline-panel-current-72-validation-20260714.txt).

At the inferred 54.05 Hz diagnostic rate, the 1174-by-2188 totals imply a
138.839 MHz pixel clock and Linux's host would request 833.033 Mbit/s. The
retained PHY reports about 870 Mbit/s, a 4.44% difference. This inference is a
test target, not permission to add a rate quirk: first light must log the PHY
rate and externally verify refresh before changing the common host formula.

The R63419 root node is a complete but inactive 1440x2560 dual-DSI command-mode
alternative requiring lane swaps, UFOE left/right mode, SPLIT, and both DSI
hosts. It must not drive Gemini implementation decisions unless a distinct
hardware variant is proven to select it.

The first DRM target should reproduce the retained primary path through the
two-layer overlays, COLOR/CCORR/AAL/GAMMA/OD/DITHER, RDMA0, UFOE, DSI0, and
the MM mutex, with M4U enabled only for the exact larb0 ports as their DMA
consumers are attached. A simpler RDMA0-to-DSI0 diagnostic route is
source-supported, but is not evidence that UFOE can be omitted from normal
Gemini operation. Writeback, SPLIT, DSI1, and vendor session ioctls are not
required for first light.

## External-display bridge boundary

The live DT contains I2C3 `0x39` (`sii9022_hdmi`) and I2C3 `0x50`
(`siiedid`), but both clients are unbound. Vendor platform names
`soc:sii9022`, `soc:sii9022_hdmi`, and `soc:mhl@0`, plus `/dev/hdmitx`, are
private declarations and do not establish a populated connector. The only
captured HPD line, `EINT_HDMI_HPD-eint`, had zero counts and no bridge/EDID
probe message was present.

The Planet DTS includes `sil9024a.dtsi` under the `sii9022` wrapper. Its
source-derived board states use reset GPIO57, HPD/EINT GPIO62/EINT1, a 1.2 V
enable GPIO247, DPI GPIO39–54, and an `mhl_12v` supply. The vendor's kernel
also contains the matching SiI9024 source. Its
source/ELF audit checks indexed ID `0x9022` and TPI ID byte `0xb0` at register
`0x1b`, matching Linux `sii902x`; exact board population and connector remain
unresolved. See the [bounded ELF validation](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-13-external-display-recovery/results/sil9022-vendor-elf-validation.txt).

Linux 7.1.3 already has the standard `sii902x` DRM bridge and binding for
`sil,sii9022`; its probe checks chip-ID byte `0xb0` at register `0x1b`, obtains
`iovcc`/`cvcc12` supplies and an optional reset/HPD IRQ, and requires graph
ports. The vendor reset is much longer (20/50/20 ms), enables GPIO247 as a
1.2 V rail, and uses a separate EDID client; these are board-integration
differences, not evidence for a new chip driver. Do not bind the vendor
compatible or expose `/dev/hdmitx` in mainline by string similarity. See the
[external-display recovery experiment](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-13-external-display-recovery/README.md)
and its [source validation](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-13-external-display-recovery/results/mainline-external-display-source-validation.txt).

The bridge also requires a DPI producer. Vendor DPI0 is at `0x1401e000` with
SPI231 and the same register sequence represented by Linux `mtk_dpi`; vendor
power-on enables `DISP1_DPI_MM_CLOCK` and `DISP1_DPI_INTERFACE_CLOCK` and
selects `TVDPLL_D2/D4/D8/D16`. Linux 7.1.3 already exposes the matching
MT6797 TVDPLL, MM/interface gates, and MMSYS RDMA/UFOE/DSC-to-DPI0 routes.
Patch 60 adds a conservative `mtk_dpi` platform-data match and patch 61 adds
only a disabled, unconnected `dpi0` node. Its factor table is source-derived
but inferred, while DPI pinmux, reset/rails, bridge graph, HPD, audio, and
external-monitor mode-setting remain unverified. See the [DPI source
validation](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-13-external-display-recovery/results/mainline-mt6797-dpi-source-validation.txt).

## Input and display brightness contracts

The focused live capture is the [input and backlight recovery
experiment](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-input-backlight-recovery/README.md).
Its raw output remains private at
`artifacts/device-inventory/20260714-input-live/input-backlight.txt`.

The local description keeps the touchscreen, display-PWM, display components,
DSI, MIPI-TX, panel, and standard backlight consumers disabled. The keyboard
is a separate partial-runtime boundary: I2C5, AW9523, generic matrix polling,
and the current physical/VT map provide working input on the named unit. See
the [durable keyboard record](keyboard.md).

### Touchscreen

The populated touchscreen is an I2C child at bus 4 (`0x11011000`), address
`0x62`, with runtime name `cap_touch` and vendor driver `NVT-ts`. The physical
I2C node only contains the vendor-compatible string `mediatek,cap_touch`,
`reg`, and `status`. The interrupt, reset, and power wiring is instead split
into the vendor pseudo-node `/soc/touch@`:

| Signal | Vendor evidence | Mainline consequence |
| --- | --- | --- |
| IRQ | GPIO85 muxed to EINT8; live `cap_touch` interrupt activity | Put an explicit `interrupts-extended` on the I2C child once the EINT provider is enabled |
| Reset | GPIO68, with separate output-low/output-high pinctrl states | Convert to a standard `reset-gpios` property; verify polarity and settle timing |
| Power | pseudo-node `vtouch-supply` phandle | Identify the actual rail and use named regulator supplies on the I2C child |
| Logical input | virtual `mtk-tpd`, `phys=input/ts`, multitouch ABS events | The mainline I2C driver should register the input device directly; no vendor virtual-node ABI should be copied |

The vendor source is a broad NT36xxx implementation with trim-ID probing,
DMA-I2C transfers, firmware-update work, gestures, and framebuffer display
notifications. Linux 7.1.3 already has a small `novatek-nvt-ts` driver with
`novatek,nt36672a-ts`, parameter discovery, two regulators, reset GPIO, and
standard multitouch reporting. A fresh filtered vendor probe log records trim
bytes `00 00 03 72 66 03`, PID `0x0101`, and firmware `0x05`/bar `0xFA`; the
bytes match masked trim-table entry 8 and select the NT36772 event map
`0x11e00`. This identifies the live family, but does not prove that the
upstream driver's NT36672A register protocol or the alternate `0x01` target
address is compatible. A separate NT36772 backend/data variant remains the
correct mainline boundary.

The pinned vendor `trim_id_table` is a useful discriminator: it contains
eleven masked signatures—eight entries using the NT36772 map, plus NT36525,
NT36870, and NT36676F maps—but no NT36672A entry. The immutable vendor-kernel
ELF independently preserves the same table bytes and memory-map pointers.
Since the vendor probe rejects an unmatched trim ID, the successful live
`NVT-ts` binding and the focused log both prove the NT36772 entry matched. The
sanitized identity record is
[`nvt-live-trim-identity-20260714.txt`](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-input-backlight-recovery/results/nvt-live-trim-identity-20260714.txt).
The vendor sequence resets the controller and writes xdata selectors, so it is
state-changing but non-firmware activity—not a strictly read-only probe. The
remaining identity/driver gate is transport validation, not family discovery.
Patch 0075 records a disabled-by-default separate NT36772 backend boundary;
its focused object/module and binding checks pass, while the logical `0x01`
transport, rails/reset, event path, and runtime suspend behavior remain gates.
See the [boundary check](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-input-backlight-recovery/results/nt36772-mainline-boundary-20260714.txt).

The live device-tree also carries a static `novatek-mp-criteria-nvtpid` child
under the I2C node. A property-only read reports 18 X channels, 30 Y channels,
four key channels, and configuration sizes 18/32/4. The arrays are retained in
the input experiment's `touch-mp-criteria.txt`; they describe manufacturing
test mappings and must not be mistaken for a live trim-ID result.

The vendor transport is also not a string-compatible variant of the upstream
driver. Its source targets address `0x62` for hardware reset commands and
`0x01` for bootloader/firmware/event transfers; the transfer helpers assign
that target directly to `i2c_msg.addr`, so `0x01` is not a second DT client.
Trim probing performs reset `0x69`, software idle `0xa5`, xdata selection
`0x01f6`, and a six-byte read at command `0x4e`. The NT36772 event buffer is
`0x11e00`; firmware information is read at event offset `0x78` and project ID
at `0x9a`. Runtime reports ten slots, pressure up to 1000, and swaps X/Y while
reversing the resulting Y axis. This requires a protocol backend or a new
NT36xxx driver, not merely a new OF compatible on `novatek-nvt-ts.c`.

The source-level comparison is reproducible with the experiment's
[`analyze-nvt-contract.sh`](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-input-backlight-recovery/scripts/analyze-nvt-contract.sh)
and its hashed decision record
[`linux-nvt-compare.txt`](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-input-backlight-recovery/results/linux-nvt-compare.txt).
The binary/source parity and bounded probe disassembly are recorded in
[`linux-nvt-elf-validation.txt`](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-input-backlight-recovery/results/linux-nvt-elf-validation.txt)
and reproduced by
[`analyze-nvt-vendor-elf.sh`](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-input-backlight-recovery/scripts/analyze-nvt-vendor-elf.sh).
The current 2026-07-14 normalized source and ELF rechecks are
[`nvt-source-validation-current-20260714.txt`](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-input-backlight-recovery/results/nvt-source-validation-current-20260714.txt)
and [`nvt-elf-validation-20260714.txt`](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-input-backlight-recovery/results/nvt-elf-validation-20260714.txt);
the source rerun was byte-identical on a second invocation.

The vendor configuration enables a delayed firmware-update worker and requests
the private `novatek_ts_fw.bin` image. The pinned source requires a 118,784-byte
image and validates version bytes at offsets `0x1a000`/`0x1a001`. Mainline must
keep firmware update opt-in and disabled by default; the image remains
Git-ignored and is documented only by the firmware-inventory experiment.

Do not use the vendor `/proc/NVTflash` node as that probe. Although its mode is
0444, the vendor read handler interprets the caller's buffer as an I2C command
and a clear high bit selects a write. The focused collector therefore never
opens it; future identity work needs a source-audited instrumented path.

A metadata-only endpoint inventory confirms that the bound `4-0062` client has
no attribute files and the `NVT-ts` driver directory exposes only
`bind`/`uevent`/`unbind`; `/proc/NVTflash` is the sole apparent identity
surface. The sanitized negative result is
[`nvt-identity-surface-20260714.txt`](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-input-backlight-recovery/results/nvt-identity-surface-20260714.txt).

A prior bounded live check still resolves `4-0062` to `cap_touch`/`NVT-ts`,
with `mtk-tpd` and active EINT8 activity, but `/dev/i2c-4` is absent and no
trim-ID line appears in that sampled dmesg. The private 2026-07-14 capture is
`artifacts/device-inventory/20260714-input-live/input-backlight.txt`; the
sanitized repeat and interrupt-counter comparison are in
[`live-input-repeat-20260714.txt`](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-input-backlight-recovery/results/live-input-repeat-20260714.txt).
See also the [sanitized live identity attempt](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-input-backlight-recovery/results/nvt-live-identity-attempt.txt).

The later focused filtered-dmesg capture retains the probe lines, including
trim `00 00 03 72 66 03`, and the vendor's delayed firmware-helper/checksum
messages. It is recorded separately so the negative earlier sample remains
traceable; the collector did not open `/proc/NVTflash`, access I2C, or request
firmware.

The same vendor display-notifier path couples touch power to panel state:
`LCD ON Notify` precedes `NVT-ts nvt_ts_resume`, and `LCD OFF Notify` precedes
`nvt_ts_suspend`. Mainline should express this as regulator/reset/runtime-PM
ordering where possible, not as a copied framebuffer notifier.

### AW9523 keyboard expander

The keyboard expander is on I2C5 (`0x1101c000`) at address `0x5b`. The board
uses GPIO58 for expander shutdown/reset and GPIO87, mapped to EINT10, for the
vendor interrupt path. Port 0 supplies eight row inputs and port 1 bits 0–6
supply seven column outputs. A selected column is driven low, inactive columns
are high, and a low row denotes a press.

The accepted Linux model uses upstream `pinctrl-aw9523` as the GPIO provider
for `gpio-matrix-keypad`, with the combined-controller `gpio-ranges`, the
upstream driver's active-high logical reset contract, active-low matrix scan,
and `drive-inactive-cols`. The stable path polls every 20 ms with a 2 µs
column-scan delay. EINT10 routing remains in the hardware description, but the
accepted path does not use it; interrupt delivery, wake, and suspend/resume
remain untested.

The active 3.18 binary supplies the controller discriminator. Its AW9523 read
is a one-byte write plus one-byte read; the MT6797 master selects hardware
WRRD and programs the receive length at auxiliary offset `0x6c`. The working
mainline path uses a direct `mediatek,mt6797-i2c` match with `mt8173_compat`
controller data. That change cleared the prior combined-read timeout: the
controller and client bound, `aw9523-pinctrl` and the matrix registered, and
the matrix exposed an input event device. This is strong implementation
evidence, not a captured I2C waveform.

Retained runs include H, E, L, P, Enter, A, and S press/release events, and
the owner reported working physical typing and the current VT map. The
52-position map and four omitted vendor-unknown positions remain a partial
keyboard boundary; complete legend coverage, Fn-navigation/F-key
discrimination, modifiers, rollover, ghosting, autorepeat, LEDs, and wake
remain open.

The vendor probe reads chip-ID register `0x10` and requires `0x23`, then uses
software-reset register `0x7f` value `0x00`; this confirms the source-level
AW9523 identity, but the live chip-ID byte was not retained in the sanitized
kernel-log capture.
The derived 8-by-7 row/column table is retained in the experiment's
[`keyboard-keymap.txt`](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-input-backlight-recovery/results/keyboard-keymap.txt).
The source-level silicon comparison and remaining consumer gates are recorded
in [`aw9523-mainline-design.md`](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-input-backlight-recovery/results/aw9523-mainline-design.md).
The current source recheck is
[`aw9523-source-validation-20260714.txt`](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-input-backlight-recovery/results/aw9523-source-validation-20260714.txt).
The passive capability contradiction and build-date comparison are in
[`live-keyboard-capability-compare-20260714.txt`](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-input-backlight-recovery/results/live-keyboard-capability-compare-20260714.txt).
The complete current boundary, including the active-binary Fn discrepancy,
console map, timing, observation limits, and regression gates, is in the
[durable keyboard record](keyboard.md). Historical construction, failure, and
installation chronology remains in the
[experiment index](https://github.com/ixoo/gemini-pda-experiments/blob/main/README.md).

### Display PWM/backlight

The running device exposes no `/sys/class/backlight` entry. It does expose a
vendor `lcd-backlight` LED-class node, but the actual display path logs
`disp_pwm_set_backlight_cmdq(id = 0x1, level_1024 = ...)` and gates the display
PWM at zero. The display PWM platform node is `0x1100f000+0x1000`, vendor
compatible `mediatek,pwm_disp`; its registers are enable `0x00`, commit `0x08`,
control/divider `0x10`, and period/high-width `0x14`. The panel init writes DCS
`0x51, 0xff` once, while runtime brightness changes are PWM log events. The
ordinary four-channel infrastructure PWM at `0x11006000` is a separate block.

Linux 7.1.3's `pwm-mtk-disp` already implements the matching register/commit
shape under the nearest MT8173 data record. The vendor CCF source maps
`DISP_PWM` to exactly one `INFRA_DISP_PWM` gate; its separate
`DISP_MTCMOS_CLK` handle powers the display domain and `MUX_PWM` selects the
parent source. The historical local extension makes the secondary `mm` clock
optional, but that change is not justified by the one-handle observation;
the [current architecture decision](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-09-07-mt6797-display-upstream-architecture/README.md)
preserves upstream's two-clock contract pending complete ownership evidence.
The [retained oscillator path](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-09-07-mt6797-display-upstream-architecture/PWM_OSCILLATOR.md)
also directly controls oscillator enable/reset bits outside CCF. A standard
`pwm-backlight` consumer and validated panel bias/reset resources remain required.

The vendor board entry selects `led_mode = 5` with `pwm_config = <0 0 0 0 0>`.
In the vendor mux table source selector 0 is the ULPOSC/29 MHz path and the
divider is zero; this is a source-level starting point, not a measured
panel-safe PWM period.

The local MT6797 display-PWM node remains disabled and no standard backlight
consumer is present. Do not treat the vendor LED-class name as proof of a
Linux `pwm-backlight` graph; see the
[input/display recovery experiment](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-input-backlight-recovery/README.md).

## GPU

The live node reports a Mali-T860-compatible Midgard block at `0x13040000`,
three standard interrupts in job/MMU/GPU order, and a 700 MHz vendor clock
target. The bound vendor driver identifies the hardware as `Mali-T88x MP4
r1p0`, product ID `0x0880`, with four shader-core masks. The DT's T860 string
is therefore a generic/vendor label rather than the complete silicon identity.
The clock list contains MFG, four core power-domain handles, muxes, and
infrastructure gates. It has no supply, reset, OPP table, or M4U reference.

The live vendor DVFS table is efuse/function-code selected (table type 12 in
the capture) and exposes 900, 780, 610, 520, 442.5, 365, and 238 MHz entries.
The sample sat at 238 MHz with vendor voltage control disabled. `mt_gpufreq`
directly programs MFGPLL/parking-PLL paths and couples VGPU/PMIC, thermal, and
PBM limits, so neither the 700 MHz DT target nor the procfs voltage numbers are
safe initial Linux OPPs.

The board-level vendor DTS supplies an external RT5735 regulator at I²C7
address `0x1c` and also contains a separate `vgpu_buck@0x60` candidate. The
live inventory identifies RT5735 as bound and `vgpu_buck` as unbound. The
vendor `mt_gpufreq.c` build selects `VGPU_SET_BY_EXTIC`; the RT5735 path checks
product ID `0x10`, programs VSEL registers `0x10`/`0x11`, uses bit 7 as the
enable flag, and encodes voltage in a 7-bit field. This is not the MT6351
`buck_vgpu` rail and is not interchangeable with Linux's FAN53555 driver
without an identity and register-compatibility proof. Its vendor init also
maps a GPU-LDO window at `0x10001000` and configures the external buck, so the
regulator and GPU-frequency policy must remain separate from the generic
Panfrost core driver.

The dedicated [RT5735 VGPU recovery experiment](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-rt5735-vgpu-recovery/README.md)
records the product-ID, VSEL0, enable, discharge, and linear-voltage contract
without performing an I²C write.
Patch 51 adds the corresponding standard regulator provider and keeps the
Gemini node disabled; it does not attach the GPU consumer or change the rail.

Linux 7.1.3 Panfrost already has generic `arm,mali-t860` and `arm,mali-t880`
Midgard matches and discovers the product ID from the GPU registers. This
supports reusing Panfrost's core driver rather than creating a new MT6797 Mali
register driver. The base Linux platform gap was that MT6797 SCPSYS instantiated
`mfg_async` but not the vendor MFG/four-core domain set, and had no
`mfgsys`/G3D `MFG_BG3D` clock provider in its base DTS. Local patches 47–51
provide the generic hierarchy, separate SRAM offsets, MFG gate, required 52 MHz
preclock, and RT5735 boundary. Patches 0058–0059 add explicit MT6797 Panfrost
platform data for `core0`--`core3` and a disabled node with the live register,
interrupt, clock, and VGPU references. The generic binding remains permissive
for one to five power domains so existing MediaTek Midgard platforms retain
their behavior; the MT6797 four-domain contract is in the platform data. The
minimum CCF, reset, regulator, and OPP sequence is unverified. The GPU, MFG
clock, and RT5735 consumers remain disabled, and the GPU node has no OPP,
reset, or M4U property. See the
[GPU/Panfrost recovery experiment](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-mt6797-gpu-panfrost-recovery/README.md)
and [Panfrost source contract result](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-mt6797-gpu-panfrost-recovery/results/mainline-panfrost-mt6797-source-validation.txt).
The recovered MT6797 M4U port table has no GPU client and the GPU has its own
MMU IRQ, so do not add an `iommus` property by analogy.

The pinned Gemian source snapshot contains generic Arm Mali Midgard/Kbase
`mali-r12p0` sources and the configured `mali-r12p1` tree. The exact MT6797
platform sources are present: `mtk_config_platform.c`
maps five compatible nodes and requests ten clocks, `mtk_kbase_spm.c` owns the
optional DVFS GPU PCM path, and `mali_kbase_core_linux.c` calls
`mtk_platform_init()` during probe. The bound vendor ELF correlates with those
source calls. The captured autoconf omits `CONFIG_MTK_GPU_SPM_DVFS_SUPPORT`,
and the ELF does not request optional GPU-PM/AP-DMA clocks, so the SPM files are
source evidence rather than proof of an active runtime feature. The source
`kbase_platform_early_init` defers until an external FAN53555/RT5735 controller
is ready; power-on/off wraps VGPU state around the MFG clocks; and
`mtk_debug_mfg_reset` writes the mapped G3D config offset `0x0c`, high then low,
with a source-level `udelay(1)`. The ELF `0x10c7` immediate is the ARM64
`__const_udelay` encoding of that delay. Treat this as ABI evidence rather than
source to copy; the absence of a reset property in the vendor Mali node still
does not prove that no reset or firmware handshake exists. See the [vendor ELF
analysis](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-mt6797-gpu-panfrost-recovery/results/mali-vendor-analysis.txt).

For mainline, start with one conservative clock, the verified SCPSYS hierarchy,
and the external `VGPU` regulator. Do not use 700 MHz as an initial OPP. Add
per-core domains or resets only as required by the Panfrost binding and proven
by controlled power-on tests. Keep the node disabled until that platform work
is complete; see the [GPU/Panfrost recovery experiment](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-mt6797-gpu-panfrost-recovery/README.md).

## Connectivity and WMT

The live Gemian image identifies the combo through two naming layers. Android
properties select `CONSYS_MT6797` and chip ID `0x6797`; `/proc/driver/wmt_aee`
reports internal label `MT279`, ROM `E1`, branch `W1715MP`, and patch date
`20180307`. The latter matches the date/version text in the installed WMT
ROMv3 headers. Keep these as separate observations rather than assuming that
the labels are interchangeable silicon IDs. The complete read-only capture,
source audit, and static userspace ELF audit are in the
[connectivity/WMT recovery experiment](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-connectivity-wmt-recovery/README.md).

The vendor `consys@18070000` node is `mediatek,mt6797-consys` and owns four
windows: `0x18070000 + 0x200` (connection MCU configuration),
`0x10007000 + 0x100` (AP reset), `0x10000000 + 0x2000` (top clock generator),
and `0x10006000 + 0x1000` (SPM). Its level-low SPIs 284 and 285 are BGF and WDT
interrupts. The node consumes `SCP_SYS_CONN` and four PMIC rails:
`vcn18`, `vcn28`, `vcn33_bt`, and `vcn33_wifi`. The Planet board DTS adds
four pinctrl states for GPIO69, the GPS LNA control: initialization low,
runtime high, and runtime low. `WMT_SOC.cfg` says `wmt_gps_lna_pin=0` and
`wmt_gps_lna_enable=0`, which is a configuration distinction, not a physical
population proof.

The Wi-Fi child exposes a vendor HIF/DMA interface: `wifi@180f0000` uses
one `0x1100` window, SPI 283, and the
`INFRA_AP_DMA` clock. The live Planet DTS has no second DMA window. A generic
Gemian reference tree contains an alternate second window and `hardware-values`
property; those values are rejected for Gemini until live evidence supports
them. Direct netdev ancestry identifies the platform driver `mt-wifi`.
The selected Planet build uses gen3 AHB SDIO-like glue with a private SDIO
shim; `HIF-SDIO` log text does not establish a standard SDIO parent. Audited
host files carry GPLv2 notices, independently of the retained firmware's
unresolved redistribution rights. No audited upstream driver demonstrates
the exact MT6797 register, DMA and firmware protocol match. Some `mt76`
devices are integrated MACs, so integration alone is not a compatibility
test. The [Wi-Fi contract](mt6797-wifi.md) links the selected-source audit,
actual ancestry observation and their limits. Do not bind `mt76` by
compatible-string similarity. An earlier read-only repeat observed `wlan0` up
with carrier and cumulative BTIF TX/RX DMA activity while `mtk_wmt` owned the
shared CONSYS resources; this confirms active vendor use without proving a
mainline protocol. See the
[sanitized repeat](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-connectivity-wmt-recovery/results/live-connectivity-repeat-20260714.txt).

Bluetooth uses a separate MediaTek BTIF block: `0x1100c000 + 0x1000`, TX DMA
at `0x11000a00 + 0x80`, and RX DMA at `0x11000a80 + 0x80`, with SPI 130/116/117
and `INFRA_BTIF`/`INFRA_AP_DMA` clocks. The vendor IRQ table reports active TX
and RX DMA lines. Its printed IRQ indices include the GIC offset, so they must
not be compared directly with DT SPI numbers. Linux 7.1.3's `btmtkuart.c` and
`btmtksdio.c` contain reusable MediaTek STP/H:4 framing, WMT, HCI, and SDIO
ownership patterns, but `btmtkuart` expects serdev and `btmtksdio` only matches
newer MT7663/MT7668/MT7921/MT7902 IDs with a five-byte header and 256-byte
blocks. Gemini's active BTIF path and vendor 0x6628/0x6630/0x6632 function-2
SDIO contract therefore still need a new transport/consys owner. The correct
future boundary is a standard HCI device behind a proven BTIF transport,
reusing STP/H:4 framing and firmware helpers where the wire contract matches,
not a permanent `/dev/stpwmt` ABI. The BTIF register, DMA, SDIO, and STP
comparison is recorded in the [connectivity mainline design](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-connectivity-wmt-recovery/results/mt6797-connectivity-mainline-design.md).

GNSS is represented by vendor `mediatek,gps` and `mediatek,gps_emi-v1` nodes,
`mtk_agpsd`, `/dev/stpgps`, and the combo ROMv3 patch. The second ROMv3 image's
strings include GNSS/geofence/FLP code. The static userspace audit additionally
shows an ARM32 SUPL/TLS daemon with local `agpsd2`/`agpsd3` sockets and matching
32/64-bit `gps.mt6797.so` HAL exports, so this is not a serial GNSS device
boundary. Linux 7.1.3's `gnss-mtk` driver is a serial `globaltop,pa6h`
consumer with `vcc`/`vbackup`, so it is not a direct match.

A [device test](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-11-01-gemini-gnss-link/README.md) puts the
next paragraph in doubt: the GFNS start caused a firmware exception, inferred to be because
it needs `MNL.bin`.

The later binary and firmware review resolved the message routing: `/dev/stpgps`
carries MediaTek GFNS frames on STP task 2, and those frames carry NMEA text
produced by the CONSYS/BORA engine. The Android daemon, `libmnl`, the SUPL
daemon, EPO, FLP and the sensor engine sit above that transport and are not
required to receive a fix. See the [GNSS document](gemini-gnss.md). The
remaining prerequisite is the shared CONSYS initialization owner, as for Wi-Fi.
`/dev/gps` (the `gps.c` mailbox and `gpsdrv` sysfs) is unused by this stack, and
`gps_emi`/`MNL.bin` are absent because `CONFIG_MTK_GPS_EMI` is unset.
FM is likewise separate: MT6631 configuration, coefficient, and patch files
accompany a vendor `/dev/fm` and FM-I2S path; no MT6631 FM driver is present
upstream.

The vendor reserved-memory node `consys-reserve-memory` is dynamically
allocated, `no-map`, 2 MiB in size and alignment, within the physical range
`0x40000000`–`0xc0000000`. The same live FDT also has a dynamic 16 MiB
`scp_share` reservation, a `0x16000`-byte SPM reservation, and two 4 KiB
dummy-read guards. The fixed map additionally names a `0x7ff80000/0x80000`
log-store region that is not marked `no-map`. These are evidence of
firmware/transport scratch contracts, not generic RAM. They must remain
reserved in a mainline boot image until ownership and placement are understood;
the observed `0xbfa00000` CONSYS address must not be treated as a stable
hard-coded allocation. The current board DT preserves the five pre-LK dynamic
reservation contracts but deliberately does not carry a fixed post-LK log-store
or mblock snapshot: retained LK appends those allocations after checking for
overlap. The [LK FDT audit](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-13-lk-fdt-fixup-recovery/README.md)
and [range audit](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-13-memory-carveout-recovery/results/mainline-memory-range-audit-20260713.txt)
report no static post-LK overlap. A second live capture reproduced
the fixed ranges and all five dynamic nodes, but still exposed no dynamic
addresses; this is recorded in the [repeat capture](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-13-memory-carveout-recovery/results/live-memory-repeat-20260713.txt).
It is not a second boot, so cross-boot placement stability remains unproven.
See the [memory carve-out recovery experiment](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-13-memory-carveout-recovery/README.md)
for the sanitized capture and Linux 7.1.3 comparison.

An [authenticated mainline handoff snapshot](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-09-25-mt6797-consys-handoff/results/runtime-20260926.json)
resolved that boot's 2 MiB no-map reservation at `0xbfa00000` and found CONN
power off. Two stable late-init samples found INFRACFG CONN bus-protection
status bits 17/18 clear, common remap `0x180e0000` with its enable bit clear,
and EMI selector bit 13 set. The reservation would require common remap field
`0x1bfa` if enabled. These are observed register values, not an ownership or
safe-activation claim; the image made no CONSYS, firmware, radio or DMA write.

## Cellular modem CCCI/CLDMA

The live Gemian kernel exposes two CCCI domains: MD1 (major `237`) with
`ccci_*`, `ttyC0`–`ttyC3`, and 18 `ccmni` network ports, and MD3/C2K (major
`236`) with `ccci3_*` and eight `cc3mni` ports. Platform resources include the
MT6797 CLDMA aggregate at `0x10014000`, AP/MD CLDMA windows at
`0x10219000`/`0x1021a000`, AP/MD CCIF windows at
`0x10209000`–`0x1020c000`, and the C2K/MD-to-MD CCIF windows at
`0x1020b000`/`0x10211000`/`0x10213000`. The live DT reports CLDMA capability 6,
MD1 shared memory `0x100000`, and a separate C2K shared-memory size `0x400000`.
CLDMA and CCIF interrupt counters are nonzero, but no modem node was opened
and no handshake or radio operation was attempted.

This is a vendor CCCI/CLDMA ABI over APB memory-mapped windows and firmware-
owned shared memory, not the PCIe/DPMAIF transport implemented by Linux
7.1.3's `t7xx`. The source-level backend contract is an 8+8 CLDMA queue
fabric, packed 16-byte 36-bit descriptors, an 8+8 CCIF queue/ring path, a
16-byte CCCI wire header, and staged EMI-MPU/remap ownership. A mainline
implementation therefore needs a new MT6797 transport/backend for rings,
channels, handshake, reset, shared-memory layout, and ownership. Linux's
generic `wwan_port_ops`/`wwan_create_port`/`wwan_port_rx` boundary and standard
TTY/netdev interfaces may be reused above that transport; the vendor
`/dev/ccci*` character/ioctl ABI should not be carried forward. Keep
modem/CCCI nodes disabled until dynamic reservations and firmware ownership
are resolved; see the [modem/CCCI recovery experiment](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-13-modem-ccci-recovery/README.md)
and its [MT6797 CCCI contract](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-13-modem-ccci-recovery/results/mt6797-ccci-mainline-contract.md).

The local Gemini DT retains only the two `no-map` CCCI reservations (`md1` and
shared memory) and has no active modem transport node. No mainline
CCCI/CLDMA, RPMSG, QMI/MBIM, or `t7xx` path matches this hardware boundary. A
repeated read-only capture reproduced the topology; see the
[modem/CCCI recovery experiment](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-13-modem-ccci-recovery/README.md).

## Audio

The live Gemian system has one `mt-snd-card` ALSA card with 31 PCM device
numbers. The endpoint list includes ordinary multimedia playback/capture plus
FM I2S, TDM debug, headphone impedance, modem voice, Bluetooth voice, ANC,
hostless, and routing paths. Enumeration is not evidence that the Gemini's
speaker, microphone, headset, or external amplifier was exercised; the
normalized capture and safety boundary are in the [audio AFE recovery
experiment](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-audio-afe-recovery/README.md).
The local AFE node is disabled and the board DT has no machine-card/codec
graph. Existing driver availability therefore does not establish that ALSA
can probe on Gemini.

The vendor AFE node is `mediatek,audio` at `0x11220000 + 0x10000`, SPI 151
level-low, with an `audiosys` one-cell clock provider. Its enabled
`mt_soc_dl1_pcm` child uses a 4 KiB view of the same base and the same vendor
interrupt, then requests 28 clocks covering AFE/DAC/ADC gates, APLL tuners,
SCP and infrastructure audio clocks, muxes, PLL dividers, and APMIXED APLL1/
APLL2. The live IRQ table prints `Afe_ISR_Handle` as vendor IRQ 183; retain
that naming discrepancy until the vendor virtual/GIC mapping is decoded.

Linux 7.1.3 already contains the exact chipset families: `mt6797-afe-pcm`
matches `mediatek,mt6797-audio`, `mt6351-sound` is an MFD codec child, and
`mt6797-mt6351` is the machine driver. The mainline AFE driver requests seven
named clocks, while the existing text binding lists eight and includes
`mtkaif_26m_clk`; resolve this driver/binding mismatch before converting the
binding to YAML or adding an enabled board node. The local MT6351 MFD patch
already registers the sound cell. In the current MFD core, an exact matching
child with `status = "disabled"` suppresses that cell, while an absent child
still leaves a name-matched `mt6351-sound` platform device. The Gemini board
therefore currently has no standard codec child or machine-card phandle graph.
The source hashes and reuse boundary are recorded in the [MT6797 audio design](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-audio-afe-recovery/results/mt6797-audio-mainline-design.md).
The normalized 2026-07-14 source recheck is
[`audio-source-validation-20260714.txt`](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-audio-afe-recovery/results/audio-source-validation-20260714.txt).

Do not copy the vendor pseudo-nodes (`mt_soc_codec_63xx`, modem/Bluetooth/FM
PCM, or ANC) into the mainline DT. Keep the existing disabled-only AFE resource
node as the safe resource boundary. Analog widgets, jack detect, amplifier
GPIOs, supply dependencies, and the machine-card graph remain unimplemented
constraints. Keep modem and Bluetooth voice transports separate from the local
analog card.

## USB

The device exposes two distinct controller descriptions and two FUSB301 I2C
devices, one for each Type-C port. The downstream USB3 node shares register
windows between MUSB dual-role and xHCI views. The complete live capture and
source audit are in the [USB/Type-C recovery experiment](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-usb-typec-recovery/README.md).

Bounded read-only captures show USB1's `musb11_dts`/`musbfsh` binding and idle
root hub, USB3's `musb-mtu3d` binding, and an unbound USB3 xHCI child. Both
FUSB301 I2C clients are bound, but the vendor kernel exposes no Type-C,
USB-role, or PHY class devices. Both probes returned Device ID `0x12`;
FUSB301A on I2C0 obtained GPIO64/EINT IRQ `0x183`, while FUSB301 on I2C1
attempted IRQ 0 and failed `-EINVAL`. USB1 also reported a slew-calibration
timeout and USB3 lacked its `iddig_init` pinctrl state. These are vendor
observations, not evidence that the disabled mainline nodes are safe to
enable; see the [sanitized USB capture](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-usb-typec-recovery/results/runtime-usb-typec-battery-recovery-20260714.txt).

USB1 is `mediatek,mt6797-usb11` at `0x11200000 + 0x1000`, with a second SIF
window at `0x11210000 + 0x1000`, SPI 73 level-low (Linux IRQ 105 in the live
capture), and clocks `infra_icusb`/`sssub_ref_clk`. The vendor `musbfsh` child
owns the only USB root hub observed while idle; no accessory was attached.
USB3 is `mediatek,usb3` at three `0x10000`
windows (`0x11270000`, `0x11280000`, `0x11290000`); its MUSB and xHCI views
use SPI 127 and SPI 126 respectively, both level-low. The ID-detection child
uses GPIO181/EINT186, level-low, with the vendor debounce tuple `GPIO181, 0`.

The SuperSpeed PHY is `mediatek,usb3_phy` with five named clocks
(`ssusb_bus_clk`, `ssusb_sys_clk`, `ssusb_ref_clk`,
`ssusb_top_sys_sel_clk`, and `ssusb_univpll3_d2_clk`). The vendor driver
prepares the first four and uses hardcoded MT6797 PHY banks and tuning writes;
the same tree also contains an optional A60810 operator. Its active project
path does not expose a normal DT `reg` resource: SIF2 contains SPLLC/FM and
the U2/U3 banks at `0x000`/`0x100`/`0x800`/`0x900`/`0xa00`/`0xb00`/`0xc00`,
while IPPC reset/power is in the separate SIF window at `+0x700`. The full
source comparison and reuse/new-driver boundary are in the [MT6797 T-PHY
design record](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-usb-typec-recovery/results/mt6797-tphy-mainline-design.md).

Two FUSB301-compatible controllers are bound at I2C0/`0x25` (`fusb301a`) and
I2C1/`0x25` (`fusb301`). The post-recovery vendor probe logs show both return
Device ID `0x12`; only the I2C0 FUSB301A path obtains a valid GPIO64/EINT IRQ
(`0x183`), while the I2C1 path reports GPIO/IRQ zero and `request_irq -22`.
Vendor board glue drives switch/role signals at GPIO70,
GPIO71, GPIO72, and GPIO94; the pseudo-node interrupts include a GPIO64/EINT
path and a separate `fusb300-eint`. The exact physical-port mapping is still
unknown. The public [onsemi FUSB301 datasheet](https://www.onsemi.com/download/data-sheet/pdf/fusb301-d.pdf) and [FUSB301A datasheet](https://www.onsemi.com/download/data-sheet/pdf/fusb301a-d.pdf)
defines register address `0x01` as the device-ID register with reset signature
`0x12`; the fresh vendor probe logs now provide that returned ID for both
clients.
It also documents autonomous `SS_SW` orientation output and an open-drain `ID`
sink-detection output, which may explain the vendor GPIO64/USB1 and redriver
glue without proving the physical connector mapping. The vendor FUSB301
interrupt/state implementation is incomplete and does not expose a Type-C
class or role-switch contract. The vendor kernel also has no I2C character
device (`CONFIG_I2C_CHARDEV` is unset) or FUSB301 register export; the vendor
readback is recorded in the
[USB/Type-C capture](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-usb-typec-recovery/results/runtime-usb-typec-battery-recovery-20260714.txt).

Patch 0056 adds a generic, disabled-board `onsemi,fusb301`/`onsemi,fusb301a`
Type-C controller driver and binding. It validates the public ID, programs the
documented mode/current/interrupt registers from a connector child, and
reports attach, partner type, BC current, and CC orientation through the
standard Type-C class. It deliberately does not own VBUS or the SuperSpeed
redriver GPIOs, and no Gemini FUSB301 DT node is added. A 2026-07-13 review
also makes probe reject a missing IRQ before unmasking and restores neutral
Type-C roles on detach; the exact register/API comparison is in the
[FUSB301 register contract audit](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-usb-typec-recovery/results/fusb301-register-contract-20260713.txt).

Linux 7.1.3 contains generic MediaTek MTU3, MUSB, and T-PHY drivers, but MTU3
bindings do not list MT6797 and T-PHY has no MT6797 data. The USB3 controller
register offsets do match Linux MTU3/xHCI when the vendor's shared windows are
split into a candidate MTU3 `mac = 0x11271000 + 0x3000`, `ippc =
0x11280700 + 0x100`, and xHCI child `mac = 0x11270000 + 0x1000`. This is a
source-derived resource decomposition, not a runtime-tested DT. Reuse the
MTU3/xHCI controller code and add explicit MT6797 compatible, clock, rail,
PHY, and role data; do not copy the vendor three-window nodes into mainline.

USB1 is a narrower reuse case than USB3, not a new-MUSB-core case. Source
comparison shows the vendor USB11 MAC/FIFO/DMA register protocol and level-1
bits match Linux MUSB/Inventra; its six-endpoint, 8-KiB FIFO configuration can
be represented with Linux MUSB data. The distinct USB11 SIF/PHY, two-clock
contract, host policy, polarity register, and save-current/recover sequence
still require targeted MT6797 glue/PHY work. The source-level controller
comparison and reuse/new-driver boundary are in the [MT6797 USB design
record](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-usb-typec-recovery/results/mt6797-usb-mainline-design.md),
with the refreshed contract evidence in
[`usb1-contract-validation-20260713.txt`](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-usb-typec-recovery/results/usb1-contract-validation-20260713.txt).
The generic SSUSB T-PHY v1 bank layout is not sufficient unchanged for USB11:
the USB11 `SIF + 0x800` child fields are a close V1 match, but its shared
FMREG/calibration bank, bias controls, and vendor save-current/recover sequence
differ. The captured vendor config disables ICUSB, so the active USB11 helper
writes meter controls at SIF `+0xf00` (not generic V1 `+0x100`) and then takes
the source's unconditional timeout fallback, programming slew value `4`;
`MTK_DT_USB_SUPPORT` would skip the helper entirely. Linux's existing
`mediatek,eye-src = <4>` path skips its generic calibration and programs the
same fixed slew field, so it is the preferred first implementation boundary.
Reuse the common T-PHY V1 field helpers through an explicit USB11 variant; do
not run generic calibration or copy opaque power writes. The
USB11 PHY comparison is in
[`usb1-phy-v1-comparison-20260713.txt`](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-usb-typec-recovery/results/usb1-phy-v1-comparison-20260713.txt).
The vendor USB3 MUSB child is bound in
the idle capture, but its xHCI child has no driver link or observed xHCI IRQ;
this is a runtime observation, not proof that xHCI is unusable.

The T-PHY source audit shows broad V1 register compatibility and a shared
SIF2/per-port bank topology. The local implementation adds an explicit MT6797
V1 compatible, MTU3/xHCI matches, a disabled USB3 resource split, and disabled
USB11 MUSB/T-PHY topology using the existing V1 child mapping and fixed
`eye-src = <4>` escape. USB1 reuses the MUSB core with
`infra_icusb`/`sssub_ref_clk`, six endpoints, non-multipoint mode,
`ram_bits = 11`, and the recovered 512-byte single-buffer FIFO layout. Its
disabled DT parent is at `0x11210000`, the U2 child at `0x11210800`, and the
MAC at `0x11200000` with SPI73.

The separate peripheral-only MTU3/T-PHY diagnostic path has direct-link
gadget-Ethernet evidence through interface identity, carrier, static-address
ping, a TCP marker, and a bounded shell. This proves neither physical-port
mapping nor host/xHCI mode, VBUS, Type-C, role switching, charging, rail
ownership, or an electrical waveform. A new MT6797 PHY driver remains valid
if the two-SIF contract cannot be represented cleanly; a generic compatible or
vendor tuning table must not be enabled by guess. See the
[USB gadget-Ethernet experiment](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-21-usb-gadget-ethernet/README.md)
and [USB1 static validation](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-usb-typec-recovery/results/usb1-musb-mainline-validation-20260713.txt).

A separate Linux 7.1.3 probe-safety audit confirms why those nodes remain
disabled. The MUSB glue probe enables parent clocks, runtime PM, and a child
device; child initialization powers and initializes the PHY, writes controller
interrupt/power state, requests the IRQ, and registers an HCD. T-PHY probe is
mostly resource setup, but its init/power callbacks are stateful clock,
calibration, and register operations. The current USB11 glue has no VBUS
callback and the DT node declares neither a VBUS supply nor a role switch, even
though `dr_mode = "host"`. Treat host mode as an unproven policy rather than an
enablement contract. The proven USB3 peripheral-only gadget path does not
close USB11, host, Type-C, or VBUS ownership; those paths require an explicitly
reviewed VBUS owner before enablement. The source anchors
are in the [USB11 probe-safety audit](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-usb-typec-recovery/results/mainline-usb11-probe-safety-audit-20260713.txt),
generated by its [audit script](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-usb-typec-recovery/scripts/audit-mainline-usb11-probe-safety.sh).

The source-level FUSB301 comparison and remaining driver gates are recorded in
the [FUSB301 mainline design record](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-usb-typec-recovery/results/fusb301-mainline-design.md)
and the [2026-07-13 register/API audit](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-usb-typec-recovery/results/fusb301-register-contract-20260713.txt).
Focused implementation checks are in the
[USB validation result](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-usb-typec-recovery/results/mainline-usb-current-validation.txt)
and [USB3 topology result](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-usb-typec-recovery/results/mt6797-usb3-topology-validation-20260713.txt).
The PHY bank comparison and reuse/new-driver boundary are in the
[MT6797 T-PHY design record](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-07-12-usb-typec-recovery/results/mt6797-tphy-mainline-design.md);
historical construction and runtime detail remains in the
[experiment index](https://github.com/ixoo/gemini-pda-experiments/blob/main/README.md).

Unresolved board-integration constraints are:

- the mapping from each FUSB301 instance, ID/VBUS interrupt, and drive-VBUS
  GPIO to the physical left/right connector;
- the connector mapping for USB1 versus USB3;
- PHY register generation and the two-SIF resource contract against generic
  T-PHY helpers, without speculative tuning writes;
- the physical connector and real `vusb33` owner for the proven
  peripheral-only gadget-Ethernet path; and
- VBUS polarity/current ownership required before host or role switching.

The [roadmap](../ROADMAP.md#parallel-work-that-does-not-block-the-a72-sequence)
owns integration order.

## Current implementation boundaries

The evidence supports separate upstream series rather than one board patch.
Canonical series composition and the known historical-profile invariant are
owned by the [architecture](../ARCHITECTURE.md) and
[kernel workflow](../KERNEL_WORKFLOW.md), not this hardware map.

The current hardware boundary keeps CPUs 0–7 serviceable and CPUs 8–9
offline, preserves the shared AP_DMA owner while making the exact native I2C6
short-read path serviceable, and establishes only a read-only legacy-family
board-control tuple. It does not authorize regulator writes or an A72 request.

See the [roadmap](../ROADMAP.md) for the authoritative implementation order,
the [durable DA921x/I2C6/A72 boundary](da921x-i2c6-a72.md) for its safety
constraints, and the [experiment index](https://github.com/ixoo/gemini-pda-experiments/blob/main/README.md) for exact
profiles, historical construction, failures, and runtime evidence. Keep
display/IOMMU, GPU, audio, USB host/role, cpufreq/thermal/suspend,
connectivity, modem, and camera as independently gated ownership layers rather
than a single board-enablement change.
