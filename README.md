# Gemini PDA Mainline

Upstream-first Linux enablement for the Planet Computers Gemini PDA.

> [!CAUTION]
> **v1 ships as it is, and you use it entirely at your own risk.** It can corrupt your data,
> cost you your recovery path or damage your device. It has had limited testing, on one unit.
> There is no warranty ([MIT licence](LICENSE)) and no promise of support.

> [!WARNING]
> This is an early hardware-enablement project, not a custom ROM or a
> daily-driver image. An incorrect image, partition write, clock, regulator, or
> memory-map change can corrupt data or damage hardware. Preserve a known-good
> recovery path, back up device-specific data, and never experiment on the
> preloader, NVRAM, or partition table.

## Mission

Make the Gemini PDA a first-class mainline Linux device: bootable with an
ordinary upstream-derived arm64 kernel, described by upstream Device Tree,
usable through standard Linux subsystems, and maintainable without a permanent
vendor-kernel fork.

The intended end state is distribution-owned kernel updates, not a
repository-owned ROM:

```text
MediaTek BootROM
  -> retained low-level firmware while bring-up is in progress
  -> maintained bootloader or chainloader
  -> standard Linux Image + upstream DTB + initramfs
  -> ordinary distribution userspace
```

<a id="current-status"></a>
## Current status (2026-12-13)

The named Gemini boots a Linux 7.3.8 image from the non-primary `boot2` (since
2026-12-10, [rebase record](experiments/2026-12-10-linux-7.3.8-rebase/README.md)), through the
retained LK, with the owner holding the side key to select it. Since late November
that image hands over to a persistent [Arch Linux ARM root](experiments/2026-11-06-gemini-arch-root/README.md)
on a microSD card, with systemd, iwd, the Umbriel compositor and the Noctalia shell, and
it had its first full `pacman` upgrade on 2026-12-09. Everything below is
one unit on a local patch series. Nothing has been submitted upstream, and a build
isn't support.

- **Loaded at boot on the card:** the native display at a measured 54 Hz with the Mali-T880
  through Panfrost, the keyboard and lid, touch, USB SSH, speakers, headphones and the
  microphone through PipeWire, Wi-Fi as WPA2-PSK on the owner's network, Bluetooth, the
  IMU, light and proximity sensors, the front camera (in the browser), hardware video decode, the indicator LEDs, the
  vibration motor, microSD at UHS SDR104, and A53 cpufreq with voltage scaling and the CCI.
- **Power:** a lid close or 10 idle minutes on battery suspends through the vendor's SPM
  program, at about 47 mA at best. The current image draws 49.5 mA asleep, with the two
  parked A72 cores' supply switched off
  ([all-cores record](experiments/2026-11-01-mt6797-all-cores/README.md)). CPU0's deeper idle
  state (SODI) is on again since 2026-12-12: 14 of 14 suspends after it returned once CPU0 was
  powered down for them
  ([deep-suspend record](experiments/2026-11-30-mt6797-deep-suspend-daily/README.md)).
- **All ten cores** run only in the performance profile on the charger. Otherwise the eight
  A53s do the work and the A72s stay parked, after power losses on battery boots.
- **Protection in the kernel:** a charge guard, which stops at capacity 80 %, 50 °C
  and 0 °C, and thermal trips. None of the trips has fired, and charging isn't limited
  while powered off.
- **Partly there:** GPS finds its position under open sky in about three minutes, and Google Maps
  shows it; the receiver sometimes goes silent. USB host works on the right port only.
- **Not started:** upstream submission, and everything GSM: no calls, SMS or mobile data are
  implemented. The only real hardware tested is one Wi-Fi-only Gemini; the 4G model is untested.

**[v1](docs/RELEASE_READINESS.md), tagged on 2026-11-05, is far behind the daily system.** It
is a RAM root with most parts loaded by hand and no suspend or cpufreq. It booted once,
and every group but the radios [loaded](experiments/2026-10-30-mainline-dev-station/README.md#v1-candidate-boot-2026-11-05)
with taint 0. There's no first-install tool, as the [testing guide](docs/TESTING_GUIDE.md) says,
and no newer release. A second one, on the Arch root, is [planned](docs/RELEASE_2_PLAN.md).

The [hardware support matrix](docs/HARDWARE_SUPPORT.md) owns current capability
claims and their limits. Exact candidates and negative results live in
[experiments](experiments/README.md), and the [roadmap](docs/ROADMAP.md) owns the
current work order.

### Words used here

| Word | Meaning |
| --- | --- |
| Gemian | A Debian-based system for the Gemini, on the vendor's kernel. It is the recovery path here |
| LK | The bootloader already on the device, kept as it is |
| `boot2` | A spare boot partition, the only one this project writes. It starts only when the side key is held |
| Station | This project's boot image and its small system in RAM, on `boot2` |
| Card, card-32 | The Arch Linux ARM root on microSD that the station starts. `gemini-base` is its setup package |
| Image 158 and so on | Boot images, numbered in the order they were built |
| Buildbox | The build server that compiles the kernels |
| A53, A72 | The chip's eight small and two large CPU cores |
| SPM, SODI | The chip's power controller, and the idle state it runs while Linux stays up |

## What this repository is

This repository is the coordination and reproducibility layer for:

- hardware archaeology backed by evidence;
- a safe, repeatable mainline boot loop;
- temporary, reviewable patches against a pinned upstream kernel;
- named experiment profiles, test logs, and hardware-support tracking;
- upstream submission state across Linux, Device Tree bindings, bootloaders,
  and userspace.

It intentionally does not vendor a Linux source tree or act as a long-lived
kernel fork. Generic support belongs in the relevant upstream subsystem;
Gemini-specific description belongs in an upstream board Device Tree.

## Project principles

1. **Upstream first.** Every local patch needs a plausible upstream home and a
   deletion condition.
2. **Evidence before implementation.** Record the exact variant, source,
   method, uncertainty, and contradiction before promoting a hardware claim.
3. **Safe iteration.** Keep recovery independent, target only explicitly
   authorized non-primary partitions, and reject ambiguous device writes.
4. **Reproducibility.** Pin the upstream source, patch selection,
   configuration, toolchain, packaging inputs, and artifact checksums.
5. **Standard interfaces.** Prefer Linux subsystem contracts over
   device-specific userspace ABIs.
6. **Experiments stay experiments.** Detailed candidate chronology, raw
   observations, and rejected branches belong under `experiments/`; durable
   docs contain only current conclusions and links to their evidence.

## Start here

| Goal | Document |
| --- | --- |
| Understand risk and device-write rules | [Safety policy](docs/SAFETY.md) |
| See the current work order | [Roadmap](docs/ROADMAP.md) |
| See what the second release would be | [Second release plan](docs/RELEASE_2_PLAN.md), a draft |
| Check present subsystem support | [Hardware support matrix](docs/HARDWARE_SUPPORT.md) |
| See what v1 is and leaves out | [Release readiness](docs/RELEASE_READINESS.md) and [testing guide](docs/TESTING_GUIDE.md) |
| Understand ownership and patch layering | [Architecture](docs/ARCHITECTURE.md) |
| Reproduce a kernel build | [Kernel workflow](docs/KERNEL_WORKFLOW.md) |
| Inspect durable hardware facts | [Hardware knowledge base](docs/hardware/README.md) |
| Inspect experiment history and evidence | [Experiment index](experiments/README.md) |
| Contribute a change | [Contributing guide](CONTRIBUTING.md) |

## Repository layout

The Arch Linux ARM system, its boot image and its microSD card are built in
[gemini-pda-arch](https://github.com/ixoo/gemini-pda-arch), split out on 2026-12-13.
An emulated Gemini to try them in is in [gemini-pda-qemu](https://github.com/ixoo/gemini-pda-qemu). The kernel, the
hardware facts and the experiments are here. Records older than 2026-12-13 quote commit ids that have
since changed; [this table](docs/old-commit-ids.txt) gives the new ones.

```text
configs/       reusable and named-experiment kernel configuration fragments
docs/          architecture, safety, workflow, support, and hardware facts
experiments/   one directory per investigation, including scripts and results
kernel/        pinned upstream manifest
patches/       ordered reviewable patch series
scripts/       safe build, validation, backup, and device helpers
vm/            development VM definition
```

Generated kernel sources, build trees, device captures, credentials, and raw
partition images are local artifacts and must not be committed.

## Related work

- [bsg100/gemini-linux](https://github.com/bsg100/gemini-linux) provides active
  Gemini/MT6797 research and hardware-tested reference points.
- [Jasu/gemini-pda-buildroot](https://github.com/Jasu/gemini-pda-buildroot)
  provides historical early-mainline and BusyBox bring-up evidence.

These projects are evidence and collaboration inputs. Reuse still requires
protocol, licensing, and current-upstream review.

## Contributing

Read [CONTRIBUTING.md](CONTRIBUTING.md), [docs/SAFETY.md](docs/SAFETY.md), and
[docs/ARCHITECTURE.md](docs/ARCHITECTURE.md) before changing code or touching
hardware.

## License

[MIT](LICENSE), with two exceptions:

- a file that states another license has that one;
- a patch has the license of the code it changes, which is GPL-2.0 for Linux.

No firmware is included. This project is not affiliated with Planet Computers, MediaTek or Google.
