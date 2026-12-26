+++
title = "Mainline Linux on the Gemini PDA, with coding agents doing most of the typing"
date = "2027-01-XXT12:00:00Z"
draft = false
description = "How a 2018 Gemini PDA went from a frozen Linux 3.18 vendor kernel to Linux 7.3 and Arch Linux ARM in five months, mostly written by AI coding agents: the setup and rules, the lessons, the state of upstreaming, and why Arch Linux ARM."
[taxonomies]
tags = ["Gemini PDA", "Planet Computers", "MediaTek mainline", "mainline", "Arch Linux ARM",]
categories = ["hardware", "software", "projects"]
authors = ["Julien"]
+++

<!--
DRAFT for a guest post on linmob.net, to be sent as a merge request to
https://framagit.org/linmob/linmob.frama.io/. Nothing has been submitted.

- Format checked against linmob.frama.io on 2026-12-26: Zola, one file at
  content/YYYY-MM-DD-slug.md (e.g. content/2027-01-XX-mainline-linux-on-the-gemini-pda.md),
  TOML front matter as above, modelled on Benjamin's guest post
  (content/2025-10-20-gnu-linux-on-tolino-tab8.md). Tags reuse existing ones
  ("Arch Linux ARM", "MediaTek mainline", "mainline"); "Gemini PDA" and
  "Planet Computers" would be new. The summary break (a "more" HTML comment) sits after
  the intro. That post opens with an editor's note by Peter, so the italic intro
  below may be replaced by his. Guest authors appear by name in `authors`
  without an author page (Benjamin has none). The README asks contributors to
  request project membership on framagit first, then open the merge request.
- [[JULIEN: ...]] marks a place only Julien can fill. Questions are at the end.
- Every number here comes from the gemini-pda-mainline repository or from
  "Five months to mainline" on pdalinux.com (2026-12-16). Sources are listed at
  the end and should be removed before submission.
-->

*This is a guest post by Julien Etienne, who has spent the second half of 2026 getting
the Planet Computers Gemini PDA to run a current mainline kernel. Peter asked about three
things: the setup that let coding agents do most of the work, whether any of it goes
upstream, and why Arch Linux ARM. Here are the answers, including the parts that went
badly.*
<!-- more -->

## Where it stands

The Gemini PDA shipped in 2018 with a MediaTek Linux 3.18 kernel that never moved. Today my
Gemini boots Linux 7.3.8 from a spare boot partition and hands over to Arch Linux ARM on a
microSD card, with Gemian left untouched on the internal storage. Every day I use the
native display through the Mali-T880 on Panfrost, the keyboard and lid, touch, audio
through PipeWire, Wi-Fi (WPA2-PSK, with iwd), Bluetooth, the sensors, the front camera,
hardware video decode, microSD at UHS SDR104, A53 cpufreq and deep suspend. A night's
sleep in mid-December came to about 32 to 35 mA, which is below the 38 mA measured on Gemian on
the same Gemini. Both figures carry some doubt, because the fuel gauge's counter pauses
during that kind of sleep. [[JULIEN: you say it's much better now. Replace this with your
latest figure, and say how it was measured.]]

The honest limits: it has been tested on one unit, a Wi-Fi-only Gemini. Calls, SMS and
mobile data are not implemented at all, and the 4G model is untested. GPS gets a fix under
open sky in about three minutes but sometimes goes silent. USB host works on the right port
only. The two big A72 cores only run on the charger. Nothing has been sent upstream. If you
want to try it, [pdalinux.com](https://pdalinux.com) has the overview and the installer,
which runs from Gemian. It is unfinished software and you use
it at your own risk.

## The setup: agents, rules, and a human with a thumb on the side key

I have always wanted a truly mobile cyberdeck: something I can carry while travelling, with
decent battery life, running a full Linux. The Gemini held that promise when I got it, but
it never got updates past what the vendor shipped, and that made it obsolete. The device
itself is still perfect. It isn't powerful, but it is mobile, and most of the compute I use
is in the cloud or on remote machines anyway.

I know some systems programming from hobby OS experiments years ago, but I certainly don't
have the skill or the time for a full-time port of Linux to a new device. That is the gap
the agents filled.

Most of the engineering was done by AI coding agents: Codex, Claude Code and OpenCode,
used about equally, with the models changing as newer ones came out. Near the end I used
DeepSeek V4 for the hardest reverse-engineering questions. My job was to set the goal,
own the safety rules, review, and do the things only a person can do: physically pick the
boot partition, and decide.

### No spec.md, one AGENTS.md

There is no `spec.md`. The project's standing instructions live in one file,
[`AGENTS.md`](https://github.com/ixoo/gemini-pda-mainline/blob/main/AGENTS.md), which
every agent reads first, plus a [safety policy](https://github.com/ixoo/gemini-pda-mainline/blob/main/docs/SAFETY.md),
a [roadmap](https://github.com/ixoo/gemini-pda-mainline/blob/main/docs/ROADMAP.md) that says
what comes next and a [hardware support matrix](https://github.com/ixoo/gemini-pda-mainline/blob/main/docs/HARDWARE_SUPPORT.md)
that says what works. The "spec", in practice, was the mission at the top of the README:
an ordinary upstream-derived arm64 kernel, an upstream Device Tree, standard Linux
interfaces, and no permanent vendor-kernel fork.

My prompts were short. I was always looking for the next step on the roadmap, trying to
steer the work in the most logical order, and pushing for work the agents could do on their
own while I was busy at my day job. A few real ones, from the Claude project where the
reverse engineering ran in October:

- "First I'd like you to do a full audit of the wifi implementation and outline clear next
  steps and update our plan accordingly."
- "Use fable to investigate device charging with RE, produce facts and hypothesis", and,
  once that record was in, "Do the same for every remaining device". That one message
  started nine parallel threads, one per hardware block.
- "Check origin, work progressed. Please review and share comments by updating our plan."

The agents did the rest from the repository: the roadmap told them what came next, and
`AGENTS.md` and the safety policy told them how far they could go.

The rules that mattered most:

- **A build is not hardware support.** Nothing counts until it has run on the Gemini,
  and every claim points to a record of the exact build and boot.
- **Evidence before implementation.** Each experiment record keeps observations,
  inferences, negative results and limits apart. Agents sometimes stated a guess about
  Gemian's behaviour as fact, and this separation is how those guesses got caught.
- **Before a boot, state its hypothesis, the one thing it will show, and what each outcome
  decides.** Don't repeat an identical boot.
- **The device is fenced.** Agents may write only the spare `boot2` partition, and only
  through one tool that checks the partition's identity, writes, and reads the whole thing
  back. The primary boot partition, preloader, NVRAM, calibration, radio and whole-disk
  writes are off-limits.

### On the device and off it

The work is split between places:

- **A Mac** with an ARM64 Ubuntu VM (Lima) for reverse engineering and analysis. The
  repository is mounted read-only inside it.
- **A build server** ("Buildbox") that compiles every kernel from pinned, committed inputs.
  Agents never copy source trees to it.
- **An emulated Gemini** in QEMU ([gemini-pda-qemu](https://github.com/ixoo/gemini-pda-qemu)),
  used to test the installer and first boot. It is a model of the chip and never replaces a
  test on the device.
- **The Gemini itself**, running a small development system called the station, reached
  over USB Ethernet with SSH. New drivers start as loadable modules, so an agent can
  `rmmod` and `insmod` on the running station without a reboot. Only built-in code, Device
  Tree or config changes need a new image, so those get batched.
- **Gemian**, kept intact, is both the recovery path and the reference: agents may inspect
  it read-only to see what the vendor kernel actually does.
- **Me.** Every test boot of a new image ends with a clean power-off and me holding the side
  key to select `boot2`.
- **GitHub Actions** builds and signs the releases from a version tag, the kernel included;
  the signing waits for my approval.

### Lessons learned

**Agents will happily build a bureaucracy.** In September the project had a Codex setup
with four agent roles (executor, implementer, reasoner, specialist), a work-contract file,
and five "routing pilots" that measured each accepted work item: first-review acceptance,
rework cycles, escalations, credits. `AGENTS.md` had grown from 46 lines on day one to 307.
On 8 September one commit deleted about 1,600 lines of that machinery and cut `AGENTS.md`
to 103 lines. The rule that replaced it is the most useful line in the file:
"Overengineering is prohibited unless needed to solve a concrete observed problem." Today
it is 136 lines.

**Records grow until nobody can read them.** By early October the roadmap was 1,679 lines,
the Wi-Fi item alone about 500 of them. The fix was structural: the roadmap now only states
the order of work and must stay under 200 lines, experiments own their chronology, and the
experiment index is generated and checked by a script.

**Audit the project from the outside, regularly.** A review on 3 October, three months in,
counted 519 experiments, about six a day. 213 of them had gone into the two big A72 cores
and their external regulator, which gave the least usable result: none of it was in the
default configuration, while the eight A53 cores already ran the system fine. About half of
every booted kernel was instrumentation. The product configuration had never been booted.
That review reset the order of work toward what makes the device usable.

**The cost of a boot sets the pace.** For a while the method was one question per boot:
a new patch, a new profile, a build, a guarded write, me selecting `boot2`, recovery. Wi-Fi
is the clearest example. 104 experiments got the firmware running, scans completing and
zero frames received. An audit then argued that mainline had never run the vendor's common
power-on sequence (ROM patch download, RF calibration, coexistence settings) before starting
Wi-Fi. The common-init work was written as one re-triggerable executor that a script can
drive stage by stage within one boot. It was running on the device by 5 October, and on 12
October a bounded WPA2 join with DHCP, ping and SSH passed. Since then, a candidate carries a runner-driven executor; a new
kernel is for new code.

**Start with the bootloader and a console.** Every test boot needed me. Letting agents select
the boot partition and restart the device themselves would have made the loop much faster,
and a working serial port would have helped early on, when failed boots showed nothing.

**Many small reverse-engineering records beat one big audit.** On 4 October, eleven
source-only records (charging, display, PMIC, Bluetooth, GPS, lid/microSD/USB, audio,
sensors, GPU, cellular, camera) each gave cited facts and ranked hypotheses with the device
test that would decide each one. Work on a block starts from its record. One of them caught
a safety issue before it mattered: the charger's voltage register sat above the live value,
so the plan set the first mainline charging boot at 4.2 V and 500 mA.

[[JULIEN: anything you would tell someone who wants to do this for another abandoned
device? Your own lessons, beyond what the records say. Roughly what it cost, in money or
time per day, if you're willing to share.]]

## Upstream?

Honestly, it is more of a dream than a plan right now. Demand for a 2018 device may be
too low for reviewers to spend time on about a thousand patches. Nothing has been
submitted yet.

[[JULIEN: confirm or update this. Do you intend to send anything in 2027? Would you hand
the series to someone else who wants to carry it upstream?]]

The work still follows upstream practice, so that upstreaming stays possible: standard
drivers and interfaces, one logical change per patch, upstream Device Tree bindings, and a
rule that every local patch needs a plausible upstream home and a condition for deleting it.
What stands in the way is also written down:

- **Authorship.** In the October review, 412 of 547 patches carried a synthetic author
  and 37 a synthetic sign-off written by agents. The kernel's rules are clear that an AI
  agent must not add `Signed-off-by`; only a human can certify the Developer's Certificate
  of Origin, after reviewing the code and taking responsibility for it, and tool-generated
  content has to be disclosed. The repository's checks now reject new synthetic sign-offs,
  and every new patch needs a human author who can certify it or is marked experiment-only.
- **Size.** The series as it stands can't be reviewed. The proposed cut: a release profile
  first, then delete what's off, then about 60 to 80 patches by area, the SoC foundation
  first and the A72 cores last.
- **Speed.** Sitting on patches loses them: the one fix that was ready early on was
  pre-empted by someone else's public MT6797 patch.

Four small topics are prepared: an MT6797 infracfg reset, a BQ25890 charger IRQ fix, an
MT6397 RTC wake-error fix and an MT6797 TOPRGU restart. Against mainline of 11 December,
the first three still apply cleanly and none has been merged. Each has the owner's steps
written out, which come down to me reviewing the patches until I can defend them, becoming
their author with my own sign-off, adding the tool disclosure, and sending them myself.

## Why Arch Linux ARM

[[JULIEN: the repository records the decision ("Arch is the distribution", 2026-11-06)
but not the reason. Please give yours. Did you consider postmarketOS, Debian/Gemian, or
others? Personal preference, rolling release with current Mesa and kernel userspace,
pacman packaging being easy for agents to work with, an existing aarch64 base?]]

What it gives a Gemini owner today: the whole of Arch Linux ARM, updated with
`pacman -Syu` like a laptop, plus a current kernel behind standard interfaces (Panfrost,
PipeWire, iwd, BlueZ, V4L2). The project adds only its own packages on top of the official
aarch64 tarball, which the installer checks against Arch Linux ARM's pinned signing key.
The desktop is the Umbriel compositor with the Noctalia shell. [[JULIEN: why these, after
trying sway and then niri in early November?]]

The installer runs in Gemian on the Gemini itself and builds the card from Arch Linux ARM's
own files, the project's packages, and the firmware from that Gemini's own Gemian install.
No firmware, key or calibration is published, and there is no ready-made card image, since
the project is not a mirror. The installer and package list are signed with both an Ed25519
and a post-quantum ML-DSA-87 key. The project is not affiliated with Arch Linux ARM.

## What's next

Next up: a firm suspend figure, from a counter that runs through the whole sleep or an
external meter, then the GPS that goes silent,
the second USB port, 2.4 GHz Wi-Fi transmit and more security modes, and getting the A72
cores safe on battery. The modem is a feasibility question first. And a run of the
installer by somebody else, on another unit, would be the most useful test of all.
[[JULIEN: if you'd like testers, say how they should report back.]]

Thanks to Peter for the invitation, and to
[bsg100/gemini-linux](https://github.com/bsg100/gemini-linux) and
[Jasu/gemini-pda-buildroot](https://github.com/Jasu/gemini-pda-buildroot), whose earlier
work on the Gemini and the MT6797 was evidence this project leaned on.

<!--
## Questions for Julien (remove before submission)

1. (Answered: motivation and background.)
2. (Partly answered: prompt examples, from the Claude project.) Did any project use a
   spec.md, plan files or per-task prompt templates that aren't in the repository?
3. Tools: the repo shows a Codex multi-agent config (Sept) and Claude-authored records
   (from Oct); the pdalinux.com post also names OpenCode and DeepSeek V4. Is "about
   equally" still the right way to put it? Name model versions or not?
4. Cost: share a rough figure (subscriptions, API spend, Buildbox) or leave it out?
5. Upstream: keep "more of a dream" or state a plan for the four prepared topics?
6. Arch Linux ARM: your reason, and what else you considered.
7. Desktop: why Umbriel and Noctalia.
8. Tone on AI: Peter wrote that he is not an LLM enthusiast. Keep the post matter-of-fact
   as drafted, or add your own view on where agents helped and where they didn't?
9. Testers: do you want a call for testers, and where should reports go?
10. Images: include a photo of the Gemini running the desktop? It would go under static/.

## Sources (remove before submission)

- README.md and docs/ROADMAP.md, docs/RELEASE_2_PLAN.md, docs/DEV_VM.md,
  docs/KERNEL_WORKFLOW.md, AGENTS.md (gemini-pda-mainline at 2871a022d).
- AGENTS.md line counts: c7f3ad55f (46), 5ca61430d^ (307), 5ca61430d (103), HEAD (136).
- Commit 5ca61430d "Simplify agent instructions and remove custom workflow machinery"
  (22 files, 1,567 deletions), and the .codex/ files and agent-routing pilots it removed.
- Commit 1c45fac88: roadmap cut from 1,679 lines.
- experiments/2026-10-03-project-review/README.md (counts quoted above).
- experiments/2026-10-07-mt6797-wifi-phase-b-join/RUNTIME_31_RESULT.md (first complete
  bounded join with DHCP, ping and SSH).
- experiments/2026-09-08-mt6397-rtc-irq-fix/README.md (kernel rules on assisted
  contributions).
- pdalinux.com/blog/bringing-up-mainline, "Five months to mainline" (2026-12-16): tools,
  DeepSeek V4, "more of a dream", bootloader and serial lessons.
-->
