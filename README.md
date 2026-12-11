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

## Current status (2026-12-10)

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
  IMU, light and proximity sensors, the front camera, hardware video decode, the indicator LEDs, the
  vibration motor, microSD at UHS SDR104, and A53 cpufreq with voltage scaling and the CCI.
- **Power:** a lid close or 10 idle minutes on battery suspends through the vendor's SPM
  program, at about 54-60 mA against about 96 mA awake and idle. CPU0 has an idle
  state below WFI (SODI), but it stays masked, because a suspend after SODI residency hung
  in four of five tries ([deep-suspend record](experiments/2026-11-30-mt6797-deep-suspend-daily/README.md)).
  The two A72s are off at boot after power losses on battery boots.
- **Protection in the kernel:** a charge guard, which stops at capacity 80 %, 50 °C
  and 0 °C, and thermal trips. None of the trips has fired, and charging isn't limited
  while powered off.
- **Partly there:** GNSS tracks live satellites from a userspace host, with no position on
  mainline yet. USB host works on the right port only.
- **Not started:** the modem, and upstream submission.

**[v1](docs/RELEASE_READINESS.md), tagged on 2026-11-05, is far behind the daily system.** It
is a RAM root with most parts loaded by hand and no suspend or cpufreq. It booted once,
and every group but the radios [loaded](experiments/2026-10-30-mainline-dev-station/README.md#v1-candidate-boot-2026-11-05)
with taint 0. There's no first-install tool, as the [testing guide](docs/TESTING_GUIDE.md) says,
and no newer release.

The [hardware support matrix](docs/HARDWARE_SUPPORT.md) owns current capability
claims and their limits. Exact candidates and negative results live in
[experiments](experiments/README.md), and the [roadmap](docs/ROADMAP.md) owns the
current work order.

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
| Check present subsystem support | [Hardware support matrix](docs/HARDWARE_SUPPORT.md) |
| See what v1 is and leaves out | [Release readiness](docs/RELEASE_READINESS.md) and [testing guide](docs/TESTING_GUIDE.md) |
| Understand ownership and patch layering | [Architecture](docs/ARCHITECTURE.md) |
| Reproduce a kernel build | [Kernel workflow](docs/KERNEL_WORKFLOW.md) |
| Inspect durable hardware facts | [Hardware knowledge base](docs/hardware/README.md) |
| Inspect experiment history and evidence | [Experiment index](experiments/README.md) |
| Contribute a change | [Contributing guide](CONTRIBUTING.md) |

## Repository layout

```text
configs/       reusable and named-experiment kernel configuration fragments
docs/          architecture, safety, workflow, support, and hardware facts
experiments/   one directory per investigation, including scripts and results
kernel/        pinned upstream manifest
patches/       ordered reviewable patch series
scripts/       safe build, validation, backup, and device helpers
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

Documentation and repository tooling are licensed under the terms in
[LICENSE](LICENSE). Imported or referenced patches retain their own authorship
and licensing metadata.
