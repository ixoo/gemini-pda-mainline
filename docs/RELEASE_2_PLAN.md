# Second release

The first release that other Gemini owners can install, as a beta. This page says what it is, what was
decided and what is left. The [draft plan](https://github.com/ixoo/gemini-pda-mainline/blob/9b4bfa720/docs/RELEASE_2_PLAN.md)
it replaces is in the history.

**Goal.** A Gemini owner puts our system on a microSD card and one boot image in `boot2`, starts it with the
side key, answers a few questions and has a desktop. The system they already use stays as it was: without the
side key, the Gemini starts it as before.

## What is published

In [gemini-pda-arch's releases](https://github.com/ixoo/gemini-pda-arch/releases):

- **the installer**, which runs in Gemian on the Gemini itself;
- **the packages**, a pacman repository that the installer and later updates use. The boot image is one of
  them, `gemini-boot`;
- **the sources** of all of them, the kernel's included.

There is no ready-made card image. Each card is made on its owner's Gemini, from Arch Linux ARM's own files,
our packages, and the firmware of that Gemini's own Gemian. No firmware, key or calibration is published.
The [instructions](https://github.com/ixoo/gemini-pda-arch#install-it) are there too.

## What was tested, and where

The release notes have the exact list. In short: the installer and its way back ran on a copy of a real
Gemian in a virtual machine, and the card it made went through its first start to the desktop in the
[emulated Gemini](https://github.com/ixoo/gemini-pda-qemu). **The published installer has not run on a real
Gemini.** The kernel and the desktop are those of the author's own Gemini, whose boot image has more debugging
options and a private base.

## Decisions

| Decision | Owner's choice |
| --- | --- |
| First install | From Gemian. Android-only owners need another way to write `boot2`, not made yet |
| Card | Made by each user, since [we are not a mirror](#sources) |
| SSH | Off, and no known password |
| Support | None promised. The notice is in the READMEs, in the installer, which wants a typed yes, and on the first start |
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

1. Run the installer, the first start and the way back on the author's Gemini, on a spare card.
2. Have someone else follow the instructions on another Gemini, best of all a 4G model.
3. The website, which stays private until the owner puts it online.
4. The announcement.
5. Signed packages. Today they are trusted because they come over HTTPS from the project's releases.
