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
| 1 | The boot image mounts the `linux` partition read-write at each start and writes marker files there ([init](../experiments/2026-10-30-mainline-dev-station/initramfs/init)). On a tester's Gemini that can be their Gemian root | It breaks the promise above | Never mount it read-write. Markers and switches go on the card |
| 2 | CPU scaling, and with it the A72s, starts only if `cpufreq-at-boot` exists on that partition | A new device would run slower, with no scaling | On by default, with the switch on the card |
| 3 | No tool writes the first `boot2` for anyone but the author ([gap 6](RELEASE_READINESS.md#known-gaps-in-v1)) | Nobody else can start | An installer, below |
| 4 | `boot2` may hold another system on someone else's Gemini. Not checked on any other unit | The write would remove it | Back it up first, say what is there, and offer the way back |
| 5 | Wi-Fi, Bluetooth, FM, GNSS and sleep need firmware that the project may not redistribute, and a published card cannot hold it | A published card would have no Wi-Fi and no deep sleep | **Owner, 2026-12-13:** a script fetches it from Planet's own site. [`planet-firmware`](../experiments/2026-11-06-gemini-arch-root/planet-firmware) does, in about 5 MB ([record](hardware/firmware.md#the-same-files-from-planets-own-package)). It runs on the owner's computer while preparing the card, since Wi-Fi itself needs the files. Still open: a place on the card that any computer can write to. The Wi-Fi record stays per device and is copied at first setup |
| 6 | The station image holds the author's SSH key | It must not ship | The release RAM root already refuses keys; carry that over |
| 7 | The card's root does not grow to fill the card | 4 GB would fill up quickly | Grow it at first start |
| 8 | Everything has run on one unit | Other variants, keyboards and firmware versions are unknown | One other unit before the announcement, or an announcement that says so |
| 9 | The current image sleeps at 62 to 67 mA against 47 mA before ([record](../experiments/2026-11-01-mt6797-all-cores/README.md)) | Battery life | The parked A72s cost it: 48 mA without them. Next: their supply off while they are down |

## Repositories (proposed)

`gemini-pda-*`, since `gemini-*` alone reads as Google's Gemini.

| Repository | Holds | From here |
| --- | --- | --- |
| `gemini-pda-mainline` | The front door: what it is, support matrix, hardware facts, roadmap | Stays, with its history |
| `gemini-pda-experiments` | Every experiment record with its scripts and evidence, negative results included (owner's idea, 2026-12-13) | `experiments/`, except what `arch` and `qemu` take |
| `gemini-pda-linux` | Patches, configs, device trees, manifest, kernel build and packages | `patches/`, `configs/`, `kernel/`, part of `scripts/` |
| `gemini-pda-arch` | `gemini-base`, the desktop packages, the boot image's RAM root, card builder, installer, first setup, releases | `experiments/2026-11-06-gemini-arch-root/`, `…-mainline-dev-station/initramfs` |
| `gemini-pda-qemu` | The emulator, GPL-2.0-or-later | `experiments/2026-12-12-gemini-qemu/` |
| `gemini-pda-site` | The website and its clickable tour | New |

- **Order:** `arch` first, since the release is built from it; then `qemu`, when its current work
  pauses; then `linux`. The kernel build servers, `check-repository` and 116 paths in our scripts and
  configs point into this repository, so moving the kernel before the release would risk the release.
- **Method:** moved with history, then replaced here by a link, so each file has one home. Experiment
  records keep their old links through Git.
- **`experiments` goes last, after `linux`.** It holds 11,004 of the 13,659 tracked files, so this
  repository becomes small and readable. But about 1,250 links lead from the records to `patches/`,
  `docs/` and the rest, the hardware facts cite the records throughout, and `scripts/buildbox` names
  experiment paths about 100 times. Moving it once the kernel has its own home means rewriting those
  links once, not twice.

### The split list for `gemini-pda-arch`

Prepared 2026-12-13 from the tracked files at `70bc1a3ce`. **Nothing has moved, and the split and its
names await the owner.** The records' READMEs and results stay here; only what builds or runs the
system moves.

**Moves, 128 files.** Shortened: `arch-root` is `experiments/2026-11-06-gemini-arch-root`, and
`station` is `experiments/2026-10-30-mainline-dev-station`.

| From here | Files | What it is | Proposed place |
| --- | --- | --- | --- |
| `arch-root/gemini-base/` | 65 | The setup package | `packages/gemini-base/` |
| `arch-root/{umbriel,noctalia,libplacebo,mpv}/` | 18 | Recipes and patches for the desktop and player | `packages/` |
| `experiments/2026-11-09-mt6797-video-codec/libva-v4l2-request/` | 10 | The VA-API driver's recipe, its README included | `packages/` |
| `experiments/2026-11-10-gemini-gnss-daemon/`, without its README | 9 | The GNSS daemon's package | `packages/gnss-mt6797d/` |
| `experiments/2026-11-08-gemini-audio-ucm/ucm2/` | 2 | The audio profile `gemini-base` installs | `packages/gemini-base/` |
| `arch-root/build-card.sh`, `gemian-firmware`, `planet-firmware` | 3 | Card builder and firmware scripts | `card/` |
| `station/initramfs/`, `station/release/` | 16 | The RAM root's files, the station's and the release's | `image/` |
| `station/compose-station.py`, `build-station-initramfs.py`, `station-dt.sh`, `backlight-policy.c`, `power-status.c` | 5 | What composes the boot image | `image/` |

**Stays, though it looks related:** `station/charge-guard.c`, which the kernel's guard replaced, and
`station/wifi-up.sh` and `wifi-cycles.sh`, which are test tools. The kernel profiles, device trees and
`gemini-a53-station*` fragments go with `gemini-pda-linux` later.

**Copied, since older experiments here use them too:** `build-android-boot-v0.py` and
`analyze-lk-boot-image.py` (from `2026-07-12-boot-contract-recovery/scripts/`),
`validate-emmc-initramfs.py` (`2026-07-25-emmc-development/scripts/`, for its `parse_newc`),
`generate-console-keymap.py` and `console-unicode-mode.c`
(`2026-07-20-keyboard-console-map-diagnostic/`). Without them `compose-station.py`,
`build-station-initramfs.py` and `release/build-parent.sh` stop at once.

**To change in `gemini-pda-arch`:**

1. Paths that reach outside the moved directories: `build-card.sh` (four: the VA-API driver, the
   station's `initramfs`, `ucm2` and the GNSS daemon), `compose-station.py` (`BOOT`),
   `build-station-initramfs.py` (`parse_newc`) and `release/build-parent.sh` (`keymap_dir`,
   `backlight-policy.c`).
2. `url=` in the `gemini-base` and `gnss-mt6797d` recipes, and the comments that name `docs/`,
   `configs/` or `experiments/` paths here, in about fifteen files.
3. A README with the notice, a `LICENSE`, and a line on the mixed licences: the project's own files are
   MIT, the mpv and libplacebo recipes 0BSD, and the VA-API driver GPL-3.0-or-later.
4. A small check of its own. `check-repository` refuses personal paths, tokens, MAC addresses, images
   and firmware, and runs ShellCheck; the new repository needs at least that before its first push.
5. The kernel package as a stated input: `compose-station.py` takes a Buildbox package by path and
   expects a release name ending in `-gemini-a53-station` or `-gemini-a53-release`. The package's
   commit and hashes belong in each release's notes.
6. The station's own parent RAM root is private and holds keys. A public image can only use the
   `release/` path, with the author's key left out (blocker 6).

**To change here:**

1. Eleven links in five documents go to the new repository: [the support matrix](HARDWARE_SUPPORT.md)
   (3), [firmware](hardware/firmware.md) (3), [release readiness](RELEASE_READINESS.md) (2),
   [safety](SAFETY.md) (1) and this plan (2).
2. Fifty-seven links in thirteen experiment READMEs become permalinks to the last commit that had the
   files. This can't wait: `check-repository` checks the links of every changed file, so the next edit
   of such a record would fail. Most are in the station's (21), the Arch root's (10) and the GNSS
   daemon's (9) own READMEs.
3. [AGENTS.md](../AGENTS.md) names `flash-boot2`, whose source moves. The
   [kernel workflow](KERNEL_WORKFLOW.md) and [testing guide](TESTING_GUIDE.md) name the station's
   tools. The README needs one line on where the system is built.
4. Nothing in `scripts/`, `kernel/`, `vm/` or `.github/` uses the moved files. Three configuration
   fragments name the records in comments only, and those records stay.

**How:** clone this repository afresh, keep only the paths above with `git filter-repo` and its path
renames, and push the result. History is copied, not rewritten here. The moved files then leave this
repository in one ordinary commit that also fixes the links. Until that commit, changes to
`gemini-base` or `initramfs/` have to stop, so pick a quiet day.

**Check before removing anything here:** a card and a boot image built from the new repository, with
the same inputs, match the ones built from this one: `boot.img` byte for byte, and the packages by
content.

**For the other repositories,** only a first look:

- `qemu`: the files of `experiments/2026-12-12-gemini-qemu/`, 33 today. Its `build.sh` and `run.sh`
  work in this checkout's ignored `artifacts/`. The browser build in `experiments/2026-12-13-gemini-wasm/` depends on it and can stay as a record.
- `linux`: needs its own list. `check-repository`, its fixtures, the manifest and the build-server
  entry points all assume that `patches/`, `configs/` and `kernel/` sit beside `scripts/`.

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
| Keyboard with its Fn layer and Gemian's layouts | Wi-Fi: WPA2 password networks, no WPA3 or company networks | Calls, SMS and mobile data |
| Display, touch and free GPU drivers | Bluetooth: music; no headset microphone | GNSS position |
| Speakers, headphones, microphone | USB devices: right port only, set up by hand | A camera application |
| Video decoding in hardware (H.264, HEVC, VP9) | All ten cores: on the charger, in Performance | External display |
| Sleep and wake, lid, charge limit while running | FM radio: by hand, mono | |
| microSD at full UHS speed | Light, proximity and motion sensors: no automatic use | |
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
6. Announcement. Then `qemu`, `linux` and `experiments` move out, in that order.

## Owner decisions

| Decision | Proposed |
| --- | --- |
| Repository names and split | As above |
| A ready-made card image, or a builder each user runs | A builder, which follows from [the rule on sources](#sources). It has to be made simple: one command on any computer |
| First install | From Gemian |
| A second unit | Find a tester before the announcement |
| SSH | Off, as decided earlier |
