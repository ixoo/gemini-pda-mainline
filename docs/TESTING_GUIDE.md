# Testing guide

How to try the system on your own Gemini PDA and report what happened. The [safety policy](SAFETY.md)
outranks anything here. **With a Cosmo Communicator,** see [On a Cosmo](#on-a-cosmo) first.

> [!CAUTION]
> **This is unfinished software, and you use it entirely at your own risk.** It can corrupt your data,
> cost you your recovery path or damage your device. It has been tested on one unit, a Wi-Fi model.
> There is no warranty ([MIT licence](../LICENSE)) and no promise of support.

## Who it's for

Owners who can use a terminal, can recover a Gemini by themselves, and can accept losing the unit's
data. Don't use a Gemini you depend on.

## Back up first

Do this from a computer with this repository, while Gemian runs on the Gemini with SSH on:

```sh
./scripts/backup-device-mmc --target USER@HOST --dry-run
./scripts/backup-device-mmc --target USER@HOST --all --confirm-read --sudo-password-stdin
```

- The dry run lists the partitions. Stop unless `boot`, `boot2`, `boot3`, `linux` and `nvdata` each
  appear once by name.
- The backup goes to the ignored `artifacts/device-partitions/`. Check that each image in `MANIFEST.tsv`
  is complete and non-empty, then store it offline and encrypted.
- It reads only, and it holds your IMEI, MAC addresses, calibration and all your data. Never attach it to
  an issue. The tool has only run on the author's unit.

Then confirm that Gemian still starts.

## Install

Follow [Install it](https://github.com/ixoo/gemini-pda-arch#install-it) in gemini-pda-arch. The installer
erases the microSD card and writes one boot partition of the Gemini, `boot2` or `boot3` as you choose,
after saving it. Each one has its own keys, which the installer names.

## What to look at

The [support matrix](HARDWARE_SUPPORT.md) lists what works on the author's unit. The most useful tests are
on another Gemini, above all a 4G model or another keyboard layout:

1. Does the installer finish, and does it describe your card, your device and what your three boot
   partitions hold correctly?
2. Does the first start finish, and how long did it take?
3. Display, touch, keyboard, sound, microphone, Wi-Fi, Bluetooth, front camera, GPS under open sky.
4. Close the lid for ten minutes on battery. Does it wake?
5. Does Gemian still start with the keys that the installer named, and work as before?
6. `sudo ./gemini-install restore` from Gemian. Does it put the boot partition back?

## On a Cosmo

The installer and its steps are the same, and so is how to report. These parts differ:

- **Backup:** `backup-device-mmc` is written for the Gemini's partitions and hasn't been tried on a Cosmo. Make a backup in
  another way first, one that includes the partition table.
- **The start slot** is `MAINLINE`, chosen in the Cosmo's own start menu. Gemian and Android are in the same menu.
- **What to look at:** [what works on the Cosmo](https://github.com/ixoo/gemini-pda-arch#on-the-cosmo) comes from one unit, with the
  NT36672 screen. The installer stops on one with the SSD2092 screen. Headphones, a wall charger, Bluetooth audio and NFC
  haven't been tried at all.
- **Sleep** is switched off, so skip question 4.
- **For the versions,** use `pacman -Q cosmo-base cosmo-boot`.

## Getting back to Gemian

- `sudo poweroff`, or the session menu, then a start with Gemian's keys, which on most Geminis means without
  the side key.
- **A hung kernel has no certain way out.** A panic restarts after 10 s and normally lands in Gemian. An
  Oops or a lockup doesn't restart. Holding Esc for about 11 s reset a running system in one test; on a hung
  kernel it hasn't been tried. Report what you had to do.

## Stop conditions

Stop, power off and return to Gemian on any of these:

- unexpected heat, battery swelling, or a charging anomaly;
- a message that charging is unguarded;
- repeated filesystem errors, memory corruption or a watchdog loop;
- any change in how the device recovers, or Gemian not starting normally;
- a failure while the boot partition is written.

While running, the guard stops charging at 80 %, at 50 °C and at 0 °C, shown only by moved limits and
emulated temperatures. Charging isn't limited while powered off, and can pass 80 %. Don't leave the device
unattended on a charger. A start that shows nothing isn't a reason to retry over and over: go back to
Gemian and report it.

## Reporting results

Open an issue on [gemini-pda-arch](https://github.com/ixoo/gemini-pda-arch/issues) for the installer, the
packages and the desktop, and here for the hardware. For a vulnerability, use
[the security policy](../SECURITY.md) instead.

Include the release, the output of `uname -r` and `pacman -Q gemini-base gemini-boot`, your Gemini variant,
what you did and saw, and what you didn't test. A failure with no screen is a useful report: say how long
you waited and how you recovered.

There's no scrubbing tool yet, so do it by hand, and read the result before posting.

- **Remove** IMEI and serial numbers, MAC and IP addresses, network names, passwords, Bluetooth device
  addresses and names, usernames, and host paths.
- **Delete whole lines** that mention your network name. A search-and-replace can miss an encoded form.
- **Never attach** a partition image, firmware, `nvdata` or the calibration record.
- **Say what you removed**, so that a gap isn't read as device behaviour.

The guide for v1, which ran from memory and had no installer, is
[in the history](https://github.com/ixoo/gemini-pda-mainline/blob/1f0b0e6e2/docs/TESTING_GUIDE.md).
