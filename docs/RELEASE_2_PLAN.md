# Second release

The first release that other Gemini owners can install. v2.0.0 came out on 2026-12-14 and its installer failed on
real Geminis; v2.1.0, the same day, is the one to use. This page says what it is, what was
decided and what is left. The [draft plan](https://github.com/ixoo/gemini-pda-mainline/blob/9b4bfa720/docs/RELEASE_2_PLAN.md)
it replaces is in the history.

**Goal.** A Gemini owner puts our system on a microSD card and one boot image in `boot2` or `boot3`, starts it with that
partition's keys, answers a few questions and has a desktop. The system they already use stays as it was.

## What is published

In [gemini-pda-arch's releases](https://github.com/ixoo/gemini-pda-arch/releases):

- **the installer**, which runs in Gemian on the Gemini itself;
- **the packages**, a pacman repository that the installer and later updates use. The boot image is one of
  them, `gemini-boot`;
- **the sources** of all of them, the kernel's included.

The installer and the package list are signed with two keys, Ed25519 and ML-DSA-87, which is post-quantum. The
installer and the installed system check both. The [fingerprints](https://github.com/ixoo/gemini-pda-arch#signatures)
are in gemini-pda-arch, and here too, as a second place to compare them with:

- Ed25519: `6E15 F2F8 8A6F 92C3 DA4F  FFD4 044B 6640 31D7 E6C8`
- ML-DSA-87, SHA-256 of the key in DER form: `c21e23a9 5d2ea8ba de1d6607 e33f5707 bf23f6d9 ab38c120 9902fd5b 1e71f43a`

GitHub builds and signs them from a version tag. A trial there on 2026-12-14 gave the same boot image as v2.0.0, byte
for byte, and the same files in every package, apart from mpv's build date and a key that libcamera makes anew each time.

There is no ready-made card image. Each card is made on its owner's Gemini, from Arch Linux ARM's own files,
our packages, and the firmware of that Gemini's own Gemian. No firmware, key or calibration is published.
The [instructions](https://github.com/ixoo/gemini-pda-arch#install-it) are there too.

## What was tested, and where

The release notes have the exact list. In short: the installer and its way back ran on a copy of a real
Gemian in a virtual machine, and the card it made went through its first start to the desktop in the
[emulated Gemini](https://github.com/ixoo/gemini-pda-qemu). **v2.0.0's installer does not
work on a real Gemini:** it erases the card and then stops at the signature check. The corrected one, in v2.1.0,
ran in a trial build on the author's Gemini on 2026-12-14, from Gemian to the desktop, and the published v2.1.0 the same evening, `restore` included
([record](https://github.com/ixoo/gemini-pda-experiments/blob/main/2026-12-14-gemini-installer/README.md#on-a-real-gemini)). The kernel and the desktop are those of the author's own Gemini, whose boot image has more debugging
options and a private base.

## Decisions

| Decision | Owner's choice |
| --- | --- |
| First install | From Gemian. Android-only owners need another way to write `boot2`, not made yet |
| Boot partition | Its user chooses `boot2` or `boot3`. The main one, `boot`, can come later (owner, 2026-12-14) |
| Card | Made by each user, since [we are not a mirror](#sources) |
| SSH | Off, and no known password |
| Support | None promised. The notice is in the READMEs, in the installer, which wants a typed yes, and on the first start |
| Versions | Semantic: v2.0.0, then 2.0.1, 2.1.0 and so on |
| Builds | On GitHub, the kernel included, since 2026-12-14. The signing keys wait there for the owner's approval of each release |
| Signatures | Post-quantum too, since 2026-12-14. GnuPG, and so `pacman`, can't check those yet: a pacman hook does |
| Names | `gemini-pda-*`, since `gemini-*` alone reads as Google's Gemini |

### Sources

**Owner, 2026-12-13: we are not a mirror.** For everything we build, the repository names the origin, pins its
version and checksum, and holds our patches, configuration and build script. The boot image and our own
packages are the exception: we distribute them, so their sources are attached to the same release.

## The split into repositories

Done on 2026-12-13 and 14, each with its history. The [README](../README.md#what-this-repository-is) says what
each one holds.

| Moved | Last commit here that has it | Checked |
| --- | --- | --- |
| `gemini-pda-arch` | `4dc5cf370` | The same boot image, byte for byte, from both places |
| `gemini-pda-qemu` | `703f75ce2` | It builds, and takes an Arch root to the desktop |
| `gemini-pda-linux` | `1f0b0e6e2` | The same release kernel, apart from the record of which commit it came from |
| `gemini-pda-experiments` | `1f0b0e6e2` | Links between the repositories rewritten and checked |

## Left to do

1. Have someone else follow the instructions on another Gemini, best of all a 4G model.
2. The website: online at [pdalinux.com](https://pdalinux.com) since 2026-12-14, on Cloudflare.
3. The announcement: posted on X on 2026-12-14. The longer text for forums is not posted yet.
