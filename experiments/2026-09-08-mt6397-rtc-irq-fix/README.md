# MT6397 RTC alarm interrupt-enable correction

Status: compile and regression checks passed, 2026-09-08. This remains an
unsigned upstream-preparation checkpoint, not MT6351 RTC enablement or a
boot candidate.

## Problem and change

The RTC compatibility audit found an independent bug in
`mtk_rtc_irq_handler_thread()` at Linux commit
`4d7d9486c04d917265f64c55bd23b2cc4fe7749c`. The handler writes `IRQ_EN` using
a value derived from `IRQ_STA`, although these registers represent different
state. For example, `IRQ_EN=0x000d` (alarm, one-shot and low-power enables)
and alarm-only status `0x0001` produce `IRQ_EN=0x0000`, losing the other bits.
Conversely, low-power status can set its enable bit when it was disabled.

The [single patch](../../patches/upstream-4d7d9486/rtc/0001-rtc-mt6397-preserve-interrupt-enables-on-alarm.patch)
clears only the alarm enable through a masked update of `IRQ_EN`, under the
existing mutex. The example now preserves `0x000c`. Notification, IRQ return
behavior and the write trigger after successful modification are retained.
A failed enable-register read or write does not issue the trigger. The fix
does not add retries or claim recovery from a bus failure.

This corrects existing-chip driver behavior needed before any MT6351 reuse.
The separate [RTC source correction](../2026-07-11-mt6351-pmic-recovery/results/rtc-source-audit-20260908.md)
still owns the unresolved reload semantics. Neither that uncertainty nor
MT6351 binding/core work is hidden in this patch.

## Reproduction and evidence

[Source inputs](source-inputs.json) pin the inspected upstream driver, header,
configuration, maintainer entry and checkpatch files. Individual files were
retrieved from the public revision or the already validated Buildbox prepared
source for the same revision. Overlapping RTC files matched byte for byte.
No Linux source tree is stored in this repository.

The [focused test](test-alarm-mask.py) compiles the actual handler against a
small register/IRQ fixture. It covers independent status and enable values,
unrelated bits, no pending alarm, failed status reads, failed enable reads,
and failed enable writes. The unchanged upstream handler compiles but fails
the enable-preservation assertion; the corrected handler passes 160 cases.
The fixture models transport and locking, not real interrupt timing or PMIC
write-latch behavior.

```sh
python3 experiments/2026-09-08-mt6397-rtc-irq-fix/test-alarm-mask.py \
  /path/to/prepared/linux/drivers/rtc/rtc-mt6397.c
KERNEL_PROFILE=mt6397-rtc-compile ./scripts/build-kernel --backend buildbox
KERNEL_PROFILE=mt6397-rtc-compile ./scripts/buildbox fetch-package
```

The named profile selects only this patch against the manifest-pinned source
and explicitly enables the upstream RTC driver. Existing profiles retain
their exact definitions and selected patch bytes/order. It adds no Gemini DT.
The [Buildbox receipt](compile.json) records the successful compile from
project commit `6e3e94d4`, with zero compiler warnings or errors. The RTC driver
is enabled in the final configuration, its object was compiled, and its alarm
handler is present in the final kernel symbol map. The validated package was
fetched with matching inventory and checksums. The same 160-case regression
also passed against Buildbox's exact prepared source.
Strict checkpatch passes with only `MISSING_SIGN_OFF` excluded; that exclusion
does not establish submission readiness. Repository checks passed before
publication. No DT binding/schema check was needed because this patch changes
no bindings or DT. No device access, alarm programming or kernel boot was
performed.

## Upstream boundary

The pinned `MAINTAINERS` entry names the RTC subsystem and
[Alexandre Belloni's tree](https://git.kernel.org/pub/scm/linux/kernel/git/abelloni/linux.git/).
A targeted public search found the existing status-to-enable assignment and
its historical review, but no matching fix; this is not an exhaustive
mailing-list or maintainer-tree check. Recheck overlap and run maintainer
discovery against the final series before submission.

The change was prepared independently from upstream source during this audit.
Its synthetic archive author makes no DCO certification. Actual authorship
and truthful certification must be resolved before sending. No message was
sent. Remove the local patch after an equivalent upstream fix is included in
the project's selected baseline.

## Target-tree discovery (2026-10-06)

- **Mainline.** `drivers/rtc/rtc-mt6397.c` at torvalds `master`
  `67f0943b394d920b6c142aad8c6af94340342ae7` is byte-identical to the
  pinned base `4d7d9486…`. Both patches,
  [0001](../../patches/upstream-4d7d9486/rtc/0001-rtc-mt6397-preserve-interrupt-enables-on-alarm.patch)
  and
  [0002](../../patches/upstream-4d7d9486/rtc/0002-rtc-mt6397-report-alarm-IRQ-wake-errors.patch),
  pass `git apply --check` on it.
- **Subsystem tree.** The RTC maintainer's `rtc-next` and linux-next `master`
  carry the same newer copy, which adds spare-byte NVRAM support. Nothing
  there touches the alarm IRQ path, and both patches still apply.
- **Not done.** A search of the lore.kernel.org archives for overlapping
  postings: the archive's bot challenge blocks it from this host. Check it
  manually before submission.

Authorship, sign-off and the kernel's current rules on assisted
contributions remain the owner's to settle.

## Upstream refresh (prepared 2026-12-11)

Checked against torvalds `master`
`b3b75d4f18c4fe2f2be3cb718095483d46330808` (after v7.4-rc6, committed
2026-12-10), in a shallow clone deepened to 2026-08-01.

- **Applies cleanly.** Plain `git am` of
  [0001](../../patches/upstream-4d7d9486/rtc/0001-rtc-mt6397-preserve-interrupt-enables-on-alarm.patch)
  and [0002](../../patches/upstream-4d7d9486/rtc/0002-rtc-mt6397-report-alarm-IRQ-wake-errors.patch),
  with no three-way fallback. No rebase was needed, so there is no
  `rebased-*` directory.
- **Not merged or superseded.** The handler still writes `IRQ_EN` from a
  value derived from `IRQ_STA` (`irqen = irqsta & ~RTC_IRQ_EN_AL`). Since
  2026-08-01 the driver had only `1aaaf94a61` ("rtc: mt6397: expose the spare
  bytes of the alarm registers as nvmem"), which arrived with the `rtc-7.4`
  merge and doesn't touch the alarm IRQ path. Mailing-list archives weren't
  searched.
- **Tests.** [`test-alarm-mask.py`](test-alarm-mask.py) passes all 200 cases
  on the patched source and aborts on the unpatched one. With `W=1`,
  `rtc-mt6397.o` built with no warnings.
- **`checkpatch.pl --strict`.** 0001 has only the missing `Signed-off-by`.
  0002 is missing it too, and also gets a warning ("Non-standard signature:
  Assisted-by:") and an error ("Unrecognized email address: 'LLM'") for its
  `Assisted-by: LLM` trailer. A `Name:model` value gets the same two findings.
  There are no code style findings. There are no DT changes, so no DT check
  was needed.
- **Maintainers** (`get_maintainer.pl --nogit`). The MediaTek RTC driver
  maintainers (Eddie Huang, Sean Wang), the RTC subsystem maintainer, whose
  tree takes the patch (Alexandre Belloni), and the MediaTek SoC maintainers
  (Matthias Brugger, AngeloGioacchino Del Regno). The lists are the RTC list
  and the moderated MediaTek lists.
- **Authorship.** 0001 has the placeholder author "Gemini Mainline
  Experiment" and 0002 has "Gemini PDA contributors". Neither has a sign-off.

### The kernel's rules on assisted contributions

Read in `Documentation/process/` at the same upstream commit, and the same
on docs.kernel.org (7.4.0-rc6):

- **`coding-assistants.rst` ("AI Coding Assistants").** "AI agents MUST NOT
  add Signed-off-by tags." Only a human can certify the DCO. The human
  submitter reviews all the generated code, checks licensing compatibility
  (GPL-2.0-only compatible, with SPDX identifiers), adds their own
  `Signed-off-by` and takes full responsibility. For bugs found with an
  assistant, the fix carries a `Fixes:` tag, and anything that couldn't be
  built, tested or reproduced has to be stated. The assistant never sends
  anything itself.
- **`generated-content.rst` ("Kernel Guidelines for Tool-Generated
  Content").** These rules apply when a meaningful amount of the content came
  from a tool rather than from someone in the `Signed-off-by` chain. That
  includes changelogs written by AI. Disclose it in the changelog and the
  cover letter: which tools, what you gave them (the prompts, or a summary
  for long sessions), which parts they affected, and how it was tested. A
  tool that found the bug should be named in the changelog. Maintainers
  decide how to treat such patches, and may reject them outright. You have to
  understand everything you submit and be able to defend it.
- **No disclosure tag is defined.** Neither document, nor
  `submitting-patches.rst`, defines an `Assisted-by:` tag, and `checkpatch.pl`
  reports it as non-standard. Even so, merged mainline commits since
  2026-08-01 carry about 4,500 `Assisted-by:` trailers in several forms,
  `LLM` and `Tool:model` among them, so maintainers accept it in practice
  (inference from the log). Keep the prose disclosure the documents ask for
  either way.
- **`submitting-patches.rst`.** `Signed-off-by` certifies the DCO 1.1 under a
  known identity. Every `Co-developed-by:` must be followed immediately by
  that co-author's `Signed-off-by:`. The last `Signed-off-by:` belongs to the
  submitter. A tool is not a co-developer.

The owner's remaining steps:

1. Review both patches until you can defend them in review.
2. Replace or reword the `Assisted-by: LLM` trailer, and add the
   tool disclosure to 0001, which has none.
3. Decide whether 0001 gets a `Fixes:` tag for the commit that introduced
   the `IRQ_STA`-to-`IRQ_EN` assignment. It wasn't identified here.
4. Make yourself the author and add your own `Signed-off-by` as a single
   step, which is the DCO certification: with your own identity set, run
   `git rebase --exec 'git commit --amend --no-edit --reset-author -s' BASE`.
5. On the RTC maintainer's `rtc-next`, re-run `checkpatch.pl --strict` and
   `get_maintainer.pl`, search the archives for overlapping work, and send
   the patches yourself.
