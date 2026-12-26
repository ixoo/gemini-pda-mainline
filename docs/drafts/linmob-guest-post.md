+++
title = "Mainline Linux on the Gemini PDA, mostly written by coding agents"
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

*A guest post by Julien Etienne, who spent the second half of 2026 bringing the Planet
Computers Gemini PDA to a current mainline kernel. Peter asked three questions: how coding
agents did most of the work, whether any of it goes upstream, and why Arch Linux ARM. Here
are the answers, mistakes included.*
<!-- more -->

## Where it stands

The Gemini shipped in 2018 with a MediaTek Linux 3.18 kernel that never moved. Today mine
boots Linux 7.3.8 from a spare boot partition and runs Arch Linux ARM from a microSD card,
with Gemian left untouched on the internal storage.

What I use every day: the display, with the Mali-T880 on Panfrost; keyboard, lid and touch;
audio through PipeWire; Wi-Fi with iwd; Bluetooth; the sensors; the front camera; hardware
video decode; microSD at full speed; CPU frequency scaling; and deep suspend. Asleep, the Gemini draws about 32 to 35 mA, below the 38 mA measured on Gemian on
the same unit.

What it isn't: tested beyond my one Wi-Fi-only Gemini. Calls, SMS and mobile data don't
exist yet, and the 4G model is untested. GPS finds a fix in about three minutes under open
sky. USB host works on the right port only. It is unfinished
software, used at your own risk. If you want to try it,
[pdalinux.com](https://pdalinux.com) has the overview and an installer that runs from Gemian.

## The setup

### Why I did it

I have always wanted a truly mobile cyberdeck: something I can carry while travelling, with
decent battery life, running a full Linux. The Gemini promised that, but it never got updates
past what the vendor shipped, and that made it obsolete. The device itself is still perfect.
It isn't powerful, but it is mobile, and most of the compute I use is in the cloud anyway.

I know some systems programming from hobby OS experiments years ago, but I have neither the
skill nor the time to port Linux to a new device by hand. That is the gap the agents filled.
The models came from OpenAI, Anthropic and DeepSeek (V4), switched as newer ones came
out, all driven through OpenCode as the harness. My
job was to set the goal, own the safety rules, review, and do what only a person can do:
press the side key to pick the boot partition, and decide.

The project was also a way to improve my own agentic setup and give my agents more autonomy.
Much of that tooling lives in projects I haven't made public yet.

### No spec.md, one AGENTS.md

There is no `spec.md`. Every agent first reads
[`AGENTS.md`](https://github.com/ixoo/gemini-pda-mainline/blob/main/AGENTS.md), then the
[safety policy](https://github.com/ixoo/gemini-pda-mainline/blob/main/docs/SAFETY.md), the
[roadmap](https://github.com/ixoo/gemini-pda-mainline/blob/main/docs/ROADMAP.md), which
says what comes next, and the
[support matrix](https://github.com/ixoo/gemini-pda-mainline/blob/main/docs/HARDWARE_SUPPORT.md),
which says what works. The closest thing to a spec is the mission at the top of the README:
an ordinary arm64 kernel, an upstream Device Tree, standard Linux interfaces, and no
permanent vendor fork.

My prompts were short. I kept asking for the next step on the roadmap, steered the order,
and pushed for work the agents could do on their own while I was at my day job. A few real
ones, typos fixed:

- In the first week: "Keep in mind we are not afraid of hard work. We have all the existing
  Gemian source and binaries. We can fully reverse engineer, debug step by step, to get what
  we need. We just need to be thorough and precise."
- "My main question: is there a way to run these experiments directly from a booted working
  kernel, without having to reboot every time?" The answer, in the end, was loading new
  drivers as modules on a running system, which became the main way of working.
- "You can trigger reboot remotely! Be autonomous."
- "I'm going to sleep, please keep making progress in my absence. If there is a device test
  needed, we can do it in the morning together, just queue it for me."
- "Let's stay pragmatic and focused on the value delivered. Don't overanalyze, or create
  abstractions when they are not needed." Three days later, the bureaucracy described below
  was gone.
- "Investigate device charging with RE, produce facts and hypothesis", then "Do the same
  for every remaining device", which started nine parallel investigations, one per hardware
  block.

The rest of my messages were mostly status reports from the device: "boot2 started, console
is delayed but seems ok", "white screen, automatic reboot to Gemian", dozens of them.

The repository did the rest. The rules that mattered most:

- **A build is not hardware support.** Nothing counts until it has run on the Gemini, and
  every claim points to a record of the exact build and boot.
- **Observations and guesses stay apart.** Agents sometimes presented a guess about the
  vendor kernel as fact. Keeping the two separate in every record is how those got caught.
- **Every boot asks a question.** Before a boot, state the hypothesis, what the boot will
  show, and what each outcome decides. Never repeat an identical boot.
- **The device is fenced.** Agents may write only the spare `boot2` partition, through one
  tool that checks the partition, writes it and reads it all back. The primary boot
  partition, bootloader, calibration and radio settings are off-limits.

### On the device and off it

- **A Mac**, with an ARM64 Linux VM for reverse engineering.
- **A faster machine for kernel builds**, only because the laptop is too slow.
- **An emulated Gemini** in QEMU ([gemini-pda-qemu](https://github.com/ixoo/gemini-pda-qemu))
  to test the installer and first boot. Useful, but never a substitute for the device.
- **The Gemini**, running a small development system reached over USB with SSH. New drivers
  start as modules, so an agent can reload them without a reboot; only built-in changes need
  a new image, and those get batched.
- **Gemian**, kept intact as the recovery path and as the reference for what the vendor
  kernel actually does.
- **GitHub Actions**, which builds the releases, kernel included.

### Lessons learned

**Agents will happily build a bureaucracy.** By September the project had four agent
roles, work contracts, and five "routing pilots" measuring every accepted task.
`AGENTS.md` had grown from 46 lines to 307. One commit deleted about 1,600 lines of that
machinery, and the rule that replaced it is still the most useful line in the file:
"Overengineering is prohibited unless needed to solve a concrete observed problem."

**Records grow until nobody reads them.** By October the roadmap was 1,679 lines, 500 of
them on Wi-Fi alone. Now it only states the order of work and must stay under 200 lines;
the details live in the experiment records.

**Audit from the outside, regularly.** A review three months in counted 519 experiments,
about six a day. 213 had gone into the two big A72 cores, with nothing usable to show for
it yet, while the eight small cores already ran the system fine. That review turned the work
back toward what makes the device usable.

**The cost of a boot sets the pace.** For a while, each boot answered a single question.
Wi-Fi took 104 experiments to reach a running firmware that received nothing. An audit
found that mainline never ran the vendor's common power-on sequence first. That sequence was
written as one script-driven executor that could step through every stage in a single boot,
and a week later Wi-Fi joined a WPA2 network, got an address and carried SSH.

**Many small investigations beat one big one.** Eleven parallel reverse-engineering records,
one per hardware block, each gave cited facts and ranked hypotheses, with the device test
that would settle each. One of them caught a charger voltage limit set too high before the
first mainline charging boot.

**If you want to do this for another abandoned device:**

- **Automate every step,** including the reboot and the choice of which OS boots, so the
  agent can run on its own. Every step that needs your hands is where the loop waits for
  you. A serial console from day one helps too.
- **A regular AI subscription is enough.**
- **Expect refusals.** Some models refused parts of the reverse engineering, even though it
  was legal; for those I needed DeepSeek V4. An open harness makes switching models
  easy.

## Upstream?

Honestly, more of a dream than a plan. Kernel developers are, I assume, focused on
mainstream devices, and I don't want to spend their time on a 2018 handheld. If there is
interest, I'd be happy to contribute.

Either way, the work aims at mainline quality: standard drivers and interfaces, one
logical change per patch, upstream Device Tree bindings, and for every local patch a
plausible upstream home. The main obstacle is size: about a thousand patches can't be
reviewed as they are, so the plan is to cut them down to 60 to 80 by area, the SoC
foundation first.

A few small, self-contained fixes are ready if a maintainer wants them.

## Why Arch Linux ARM

Mostly preference. I have run Arch for a long time and know its package build system. But
honestly, with AI help any other distribution would have been easy too.

For a Gemini owner it means the whole of Arch Linux ARM, updated with `pacman -Syu` like a
laptop, on a current kernel with standard interfaces: Panfrost, PipeWire, iwd, BlueZ, V4L2.
The desktop is the Umbriel compositor with the Noctalia shell; after sway and niri, it was
the best compromise between user experience and performance on the Gemini.

The installer runs in Gemian and builds the card from Arch Linux ARM's own files, the
project's packages and that Gemini's own firmware. No firmware or card image is published.
The project is not affiliated with Arch Linux ARM.

## What's next

That's up to the community. People have already reached out about 4G support, and I'm
looking forward to seeing what gets built from here. I'll be around to review and happy to
merge contributions.

Thanks to Peter for the invitation, and to
[bsg100/gemini-linux](https://github.com/bsg100/gemini-linux) and
[Jasu/gemini-pda-buildroot](https://github.com/Jasu/gemini-pda-buildroot), whose earlier
work on the Gemini and the MT6797 this project leaned on.

<!--
## Questions for Julien (remove before submission)

1. (Answered: motivation and background.)
2. (Answered: prompt examples from the Codex history and the project chat.) Did any project use a
   spec.md, plan files or per-task prompt templates that aren't in the repository?
3. (Answered: models from OpenAI, Anthropic and DeepSeek V4, through OpenCode.)
4. (Answered: a regular subscription; no figure.)
5. (Answered: upstreaming if there is interest.)
6. (Answered: Arch Linux ARM.)
7. (Answered: desktop.)
8. Tone on AI: Peter wrote that he is not an LLM enthusiast. Keep the post matter-of-fact
   as drafted, or add your own view on where agents helped and where they didn't?
9. (Answered: contributions welcome.)
10. Images: include a photo of the Gemini running the desktop? It would go under static/.

## Sources (remove before submission)

- README.md and docs/ROADMAP.md, docs/RELEASE_2_PLAN.md, docs/DEV_VM.md,
  docs/KERNEL_WORKFLOW.md, AGENTS.md (gemini-pda-mainline at 2871a022d).
- AGENTS.md line counts: c7f3ad55f (46), 5ca61430d^ (307), 5ca61430d (103), HEAD (136).
- Commit 5ca61430d "Simplify agent instructions and remove custom workflow machinery"
  (22 files, 1,567 deletions), and the agent configuration and routing pilots it removed.
- Commit 1c45fac88: roadmap cut from 1,679 lines.
- experiments/2026-10-03-project-review/README.md (counts quoted above).
- experiments/2026-10-07-mt6797-wifi-phase-b-join/RUNTIME_31_RESULT.md (first complete
  bounded join with DHCP, ping and SSH).
- experiments/2026-09-08-mt6397-rtc-irq-fix/README.md (kernel rules on assisted
  contributions).
- pdalinux.com/blog/bringing-up-mainline, "Five months to mainline" (2026-12-16): "more of a dream", bootloader and serial lessons.
-->
