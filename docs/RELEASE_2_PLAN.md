# Second release: plan

> [!NOTE]
> **Draft, 2026-12-13.** The scope is the owner's request of that day. The choices marked
> *proposed* await the owner, and nothing here is built. It adds to the
> [kernel profile draft](RELEASE_READINESS.md#second-release-profile-draft-prepared-2026-12-11).

**Goal.** A Gemini owner puts our system on a microSD card and one boot image in `boot2`, starts it
with the side key, answers a few questions and has a desktop. The system they already use stays as it
was: without the side key, the Gemini starts it as before.

## What has to be fixed first

| # | Finding | Why it blocks | Fix |
| --- | --- | --- | --- |
| 1 | The boot image mounts the `linux` partition read-write at each start and writes marker files there ([init](https://github.com/ixoo/gemini-pda-arch/blob/main/image/initramfs/init)). On a tester's Gemini that can be their Gemian root | It breaks the promise above | Never mount it read-write. Markers and switches go on the card |
| 2 | CPU scaling, and with it the A72s, starts only if `cpufreq-at-boot` exists on that partition | A new device would run slower, with no scaling | On by default, with the switch on the card |
| 3 | No tool writes the first `boot2` for anyone but the author ([gap 6](RELEASE_READINESS.md#known-gaps-in-v1)) | Nobody else can start | An installer, below |
| 4 | `boot2` may hold another system on someone else's Gemini. Not checked on any other unit | The write would remove it | Back it up first, say what is there, and offer the way back |
| 5 | Wi-Fi, Bluetooth, FM, GNSS and sleep need firmware that the project may not redistribute, and a published card cannot hold it | A published card would have no Wi-Fi and no deep sleep | **Owner, 2026-12-13:** a script fetches it from Planet's own site. [`planet-firmware`](https://github.com/ixoo/gemini-pda-arch/blob/main/card/planet-firmware) does, in about 5 MB ([record](hardware/firmware.md#the-same-files-from-planets-own-package)). It runs on the owner's computer while preparing the card, since Wi-Fi itself needs the files. Still open: a place on the card that any computer can write to. The Wi-Fi record stays per device and is copied at first setup |
| 6 | The station image holds the author's SSH key | It must not ship | The release RAM root already refuses keys; carry that over |
| 7 | The card's root does not grow to fill the card | 4 GB would fill up quickly | Grow it at first start |
| 8 | Everything has run on one unit | Other variants, keyboards and firmware versions are unknown | One other unit before the announcement, or an announcement that says so |
| 9 | Image 158 slept at 62 to 67 mA against 47 mA before ([record](../experiments/2026-11-01-mt6797-all-cores/README.md)) | Battery life | Fixed in image 159: 49.5 mA asleep, with the A72s' supply off while they are down (patch 1045) |

## Repositories (two split, the others to come)

`gemini-pda-*`, since `gemini-*` alone reads as Google's Gemini.

| Repository | Holds | From here |
| --- | --- | --- |
| `gemini-pda-mainline` | The front door: what it is, support matrix, hardware facts, roadmap | Stays, with its history |
| `gemini-pda-experiments` | Every experiment record with its scripts and evidence, negative results included (owner's idea, 2026-12-13) | `experiments/` |
| `gemini-pda-linux` | Patches, configs, device trees, manifest, kernel build and packages | `patches/`, `configs/`, `kernel/`, part of `scripts/` |
| [`gemini-pda-arch`](https://github.com/ixoo/gemini-pda-arch) | `gemini-base`, the desktop packages, the boot image's RAM root, card builder, installer, first setup, releases | Split out on 2026-12-13, [below](#the-split-of-gemini-pda-arch) |
| [`gemini-pda-qemu`](https://github.com/ixoo/gemini-pda-qemu) | The emulator, GPL-2.0-or-later | Split out on 2026-12-13, [below](#the-split-of-gemini-pda-qemu) |
| `gemini-pda-site` | The website and its clickable tour | New, private until the owner puts the page online |

- **Order:** `arch` first, since the release is built from it, then `qemu`, both done; then `linux`. The kernel build servers, `check-repository` and 116 paths in our scripts and
  configs point into this repository, so moving the kernel before the release would risk the release.
- **Method:** moved with history, then replaced here by a link, so each file has one home. Experiment
  records keep their old links through Git.
- **`experiments` goes last, after `linux`.** It holds 11,004 of the 13,659 tracked files, so this
  repository becomes small and readable. But about 1,250 links lead from the records to `patches/`,
  `docs/` and the rest, the hardware facts cite the records throughout, and `scripts/buildbox` names
  experiment paths about 100 times. Moving it once the kernel has its own home means rewriting those
  links once, not twice.

### The split of `gemini-pda-arch`

Done on 2026-12-13, with the owner's approval. 128 files moved to
[gemini-pda-arch](https://github.com/ixoo/gemini-pda-arch) with their history, 200 commits, and left this
repository in the commit that rewrote this section; `4dc5cf370` is the last one that has them.

| There | From here |
| --- | --- |
| `packages/` | `gemini-base` with the audio profile it installs, the GNSS daemon, the VA-API driver, and the Umbriel, Noctalia, libplacebo and mpv recipes |
| `card/` | `build-card.sh`, `gemian-firmware`, `planet-firmware` |
| `image/` | The station's and the release's RAM root files, and what composes the boot image |
| `image/tools/` | Five helpers, copied, since older experiments here use them too |

**Stays, though it looks related:** the records' READMEs and results; the station's `charge-guard.c`,
which the kernel's guard replaced; `wifi-up.sh` and `wifi-cycles.sh`, which are test tools; and the
kernel profiles, device trees and `gemini-a53-station*` fragments, which go with `gemini-pda-linux`
later.

**Checked before the files left**, with the same inputs in both places:

- Image 158's boot image comes out byte for byte the same from both, and the same as the original
  (boot2 `7ecb811f…`).
- The release's RAM root is the same from both. Its base was built with the two replaced pins below
  updated in both copies. No release boot image was composed, since no release kernel package is kept.
- All seven packages hold the same files, modes and links. Only mpv's two binaries differ, by their
  build time and the build ID made from it. `gemini-base` and the GNSS daemon now give the new
  repository's address. Built by each copy's own `build-card.sh` section, in an existing Arch root; a
  whole card image was not built.

**Left to do there:**

1. `image/release/build-parent.sh` stops: Alpine has replaced two pinned packages, `busybox-static` and
   `zstd-libs`.
2. A release must name its kernel package's commit and hashes. `compose-station.py` takes a package by
   path, with a release name ending in `-gemini-a53-station` or `-gemini-a53-release`.
3. The station's own parent RAM root is private and holds keys. A public image can only use the
   `release/` path, with the author's key left out (blocker 6).

### The split of `gemini-pda-qemu`

Done on 2026-12-13. The emulator's 32 files moved to [gemini-pda-qemu](https://github.com/ixoo/gemini-pda-qemu) with their history; the
[experiment record](../experiments/2026-12-12-gemini-qemu/README.md) stays here, and 703f75ce2 is the last commit here
that has them. Checked there before the files left: it builds, and `try-root.py` passes with image 160 and an Arch root,
up to the desktop. The browser build in `experiments/2026-12-13-gemini-wasm/` now fetches the machine from there at a
fixed commit; it was not rebuilt.

### What the split of `gemini-pda-linux` needs

Not started. `patches/`, `configs/`, `kernel/` and 29 of the 30 files in `scripts/` would move, about 2,590 files.

- **The kernel tools read experiment files.** `scripts/buildbox` names experiment paths on 106 lines, nearly all for
  finished A72 and thermal experiments. They have to be retired first, or the new repository cannot build alone.
- **`check-repository` does two jobs:** it checks the patches and the manifest, and it checks every document and record.
  It has to be divided, with its fixtures and the GitHub workflow.
- **Links:** 275 documents link to `patches/`, 198 to `scripts/` and 21 to `configs/`.
- **The build server** takes its inputs from this repository's address and names each package by its commit.
  A station image built from the new repository has to match one built here before the files leave.

## Getting started, as a user would see it

1. Check that your current system starts, and back up.
2. Write the card image to a microSD card from any computer.
3. Run the installer once from Gemian. It checks the device, saves the old `boot2` to the card, writes
   the new one and reads it back.
4. Power off, hold the side key, and start.
5. Answer the first-setup questions.

To go back, start without the side key. To remove it, run the installer's restore and take the card out.

*Proposed:* Gemian first, since every check was developed and run there. Android-only owners need
another way to write `boot2`, such as the flashing tool on a computer, and that is untested here.

## First setup

`gemini-firstboot` already starts by itself on a card's first start, on the text console. It asks for
the keyboard layout, time zone, hostname, user, password and Wi-Fi country, then opens the desktop.
To add, in this order:

1. the notice below, with a key to accept it;
2. growing the root to the card's size;
3. installing the firmware the owner put on the card and the device's own Wi-Fi record, with a
   plain line for each part that will not work without it;
4. joining a Wi-Fi network;
5. a short closing page: the side key, the shortcuts, how to go back.

It stays text for this release. It can be tested in the emulator before any device.

## Notice (draft)

> **This is unfinished software. You use it at your own risk.** It has been tested on one Gemini.
> It can lose your data, stop working or damage your device, and it comes with no warranty and no
> promise of support. Back up your Gemini first. Don't rely on it for calls, alarms or anything
> important.

It goes at the top of each README, on the website, in the installer, which asks for a typed yes, and on
the first-setup screen.

## Features and gaps (draft)

From the [support matrix](HARDWARE_SUPPORT.md), which keeps the limits. One unit.

| Works | Works with limits | Not yet |
| --- | --- | --- |
| Keyboard with its Fn layer and Gemian's layouts | Wi-Fi: WPA2 password networks, no WPA3 or company networks | Calls, SMS and mobile data: nothing is implemented. Only a Wi-Fi-only Gemini has been tested, never the 4G model |
| Display, touch and free GPU drivers | Bluetooth: music and headset calls, tested with one headset | |
| Speakers, headphones, microphone | USB devices: right port only, set up by hand | External display |
| Video decoding in hardware (H.264, HEVC, VP9) | All ten cores: on the charger, in Performance | |
| Sleep and wake, lid, charge limit while running | FM radio: started by hand, with a wired headset as the antenna | |
| microSD at full UHS speed | Light, proximity and motion sensors: no automatic use | |
| | Front camera: video calls in the browser, colours tuned for one light | |
| Updates with `pacman` | Battery life: about 47 mA asleep at best | |

**What you can do that the stock systems did not offer** (to check, line by line, before publishing):

- run a 2026 Linux kernel on a 2018 pocket computer;
- keep a full Arch Linux on a card and leave your own system alone;
- update it like any Arch machine;
- use a modern Wayland desktop on free graphics drivers, with no vendor blobs for the GPU;
- watch video decoded by the chip, through a standard Linux interface;
- stop the charge at 80 % to spare an ageing battery;
- test a system in an emulated Gemini before it touches the real one.

## Website and a clickable Gemini

**The owner decided on 2026-12-13: no emulator on the site.** The page shows a drawing of the Gemini
with real screenshots on its panel. Clicking the screen, or the keys drawn below it, moves between
them. An emulated text Gemini does run in a browser, but it is far too slow for the desktop
([record](../experiments/2026-12-13-gemini-wasm/README.md)).

The page says that it is a tour made of screenshots, not a running system. It shows only what the
[support matrix](HARDWARE_SUPPORT.md) lists as working, with the limit beside each scene.

| Scene | Opened by | What it shows |
| --- | --- | --- |
| Desktop | Start, or Esc | The bar: clock, workspaces, network, Bluetooth, volume, battery |
| Launcher | Side key, or Ctrl+Alt+Space | The installed applications |
| Terminal | Ctrl+Alt+T | The kernel, the ten cores and the Arch system |
| Two windows and the overview | Ctrl+Alt+O | Tiling on a 960x480 desktop |
| Control center | Ctrl+Alt+A, or a bar icon | Wi-Fi, Bluetooth, sound, brightness and the power profiles |
| Video | From the launcher | A freely licensed film, decoded by the chip |
| Web browser | From the launcher | This project's own page |
| Shortcuts | Ctrl+Alt+I | The built-in list of keys |
| Session menu | Ctrl+Alt+Backspace | Sleep, restart, power off |

**Screenshots:** taken on the Gemini with `grim` at 2160x1080, with no network or device name, account
name, address, notification, file or position in them. The network and Bluetooth lists are left out or
shown empty. Each one is looked at before it is committed. Third-party wallpapers, icons and films need
a license that allows it.

**The page:** one HTML file, its images and no framework or tracker. It works with a keyboard, on a
phone, and without scripts as a plain list of the scenes. Around the tour: what this is, the notice,
features and gaps, and how to install.

## Sources

**Owner, 2026-12-13: we are not a mirror.** For everything we build, the repository names the origin,
pins its version and checksum, and holds our patches, configuration and build script, so that anyone can
rebuild it. We don't host copies of other projects' sources.

This fits a card that each user builds, with the packages coming straight from Arch Linux ARM. A ready-made
card image would make us the distributor of every GPL program on it, and a link to someone else's
server may not be enough for those under GPL-2.0. The boot image and our own packages are the exception:
we do distribute them, so each release names the exact commit, and whether the kernel's source archive
has to be attached to it is to be checked before publishing.

## Order of work

1. The `arch` repository, with blockers 1, 2, 5, 6 and 7 fixed, tested in the emulator.
2. The release kernel and boot image, then a full first start on the author's unit, on a new card.
3. The installer and its way back, on the author's unit.
4. Setup instructions followed by someone else, on another unit.
5. The website, beside 1 to 4.
6. Announcement. Then `linux` and `experiments` move out, in that order.

## Owner decisions

| Decision | Proposed |
| --- | --- |
| Repository names and split | As above |
| A ready-made card image, or a builder each user runs | A builder, which follows from [the rule on sources](#sources). It has to be made simple: one command on any computer |
| First install | From Gemian |
| A second unit | Find a tester before the announcement |
| SSH | Off, as decided earlier |
