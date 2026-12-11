# Experiment: MT6797 infracfg upstream preparation

## Record

| Field | Value |
| --- | --- |
| ID | `2026-09-05-mt6797-infracfg-upstream-preparation` |
| Status | exact package, intended KUnit cases and focused schema checks validated; submission preparation continues |
| Subsystem | MediaTek clocks/resets and Devicetree |
| Device variant | Gemini PDA MT6797; no hardware operation in this audit |
| Investigator | Gemini mainline project, integration owner |
| Tracking | [upstream delivery gate](../../docs/ROADMAP.md#upstream-delivery-gate) |

## Question and result

Can the corrected infracfg reset implementation become a coherent upstream
series without the historical repair chain or unrelated power diagnostics?

**Confirmed for the topic boundary, incomplete for submission.** The pinned
upstream implementation has the compact reset-index and SET/CLEAR API needed
for the two proved reset lines. It does not register an MT6797 reset provider.
The local bounds protection remains a required part of the proposed series;
using an existing API does not justify dropping a tested refusal guarantee.
The coherent review patches are now generated and replayed as recorded below.
The exact upstream profile now compiles and its package passes validation as
recorded in [build admission and execution](BUILD_ADMISSION.md). The
[first validation attempts](VALIDATION_ATTEMPT_1.md) preserved a QEMU suite-scope
refusal despite eight intended passing cases, and a schema file-size-limit
refusal. Neither original gate passed; submission readiness and new hardware
claims remain unestablished. The separately admitted
[second schema window](SCHEMA_ATTEMPT_2.md) completed all bounded checks and
integrity comparisons; its collector outcome remains review-required.

The [retained-log assessment](QEMU_OFFLINE_ASSESSMENT.md) records all eight
intended KUnit case passes while preserving the original scope refusal. The
[focused schema acceptance](SCHEMA_INTEGRATION_REVIEW.md) covers the infracfg
binding and two exact MT6797 DTBs. These validations do not settle the final
maintainer target, binding compatibility, consumer evidence mapping or authorship.

## Provenance and reproducibility

The repository parent is `77d0e419`. The observed upstream commit is
`4d7d9486c04d917265f64c55bd23b2cc4fe7749c`; the related Gemini tree is
`e744a43f9d68cd3251dc0c9743ca41aac74853a8`. These began as review inputs; the
isolated test profile now pins the upstream commit. That admission does not
select the final maintainer merge base.

[Sources](sources.json) pins complete hashes and lengths for six upstream
files, two related patches and nine historical local patches.
[The audit result](results/input-audit.json) verifies all of them and inventories
the local changed paths. Public files were fetched into memory only. No Linux
source tree or third-party patch copy was created on the host.

Run from the repository root:

```sh
python3 experiments/2026-09-05-mt6797-infracfg-upstream-preparation/scripts/test-inputs.py
python3 experiments/2026-09-05-mt6797-infracfg-upstream-preparation/scripts/audit-inputs.py --fetch
```

Without `--fetch`, the auditor verifies only local inputs and explicitly reports
remote inputs unverified. Its seven tests cover valid bytes, truncation,
same-size modification, HTTP failure, redirect, partial response and bounded
downloads. An HTTP failure never establishes source absence. This tool checks
integrity and footprint; the semantic review below is a separate human-readable
finding. It does not classify upstream readiness.

## Upstream observations

At the pinned commit:

- `clk-mt6797.c` has early and platform clock initialization but no reset
  descriptor or registration. Its PLL reset-bar bit is not an infracfg reset
  provider. Registration belongs in the platform path, with failure handling
  reviewed alongside already registered clocks and the early clock provider.
- `reset.c` already selects SET/CLEAR operations, uses a compact `rst_idx_map`
  for DT translation, and checks the public index against both exposed and map
  counts. Its SET/CLEAR handler indexes the offset array with the translated
  internal bank without checking that bank against `rst_bank_nr`.
- `reset.h` already defines the 32-bit bank width, SET/CLEAR version and offsets
  `0x120` and `0x140`. No new reset-controller API is needed for valid MT6797
  descriptor entries.
- `mediatek,infracfg.yaml` lists the MT6797 compatible and allows one reset
  cell, but does not include MT6797 in the conditional list requiring it.
  Adding that requirement needs binding review, including compatibility with
  existing DTs; it is not just a header change.
- The upstream MT6797 DTS has no reset properties. Provider export and actual
  consumer wiring are distinct changes.

The source links and full hashes are in the manifest. This is a bounded review
of a named upstream revision, not proof that no unpublished or mailing-list
work exists. Repeat overlap and target-tree discovery before submission.

## Proposed coherent boundary

| Logical change | Historical inputs | Required final behavior |
| --- | --- | --- |
| Generic bounds protection with focused tests | generic portions of 0515 and 0516 | Reject an internal bank outside the descriptor before regmap; preserve normal behavior for existing users |
| MT6797 binding | 0001 corrected by 0514 | Export only public thermal ID 0 and PWRAP ID 1; review schema requirement; no TOPRGU definitions |
| MT6797 provider and descriptor tests | 0002 corrected by 0515; SoC tests in 0516 | Two SET/CLEAR banks, compact map 0 to 0 and 1 to 32, platform registration and reviewed error path |
| SoC provider declaration | 0003 | Add one reset cell on the existing infracfg node |

This split preserves the protection in the accepted
[local design](../2026-09-03-mt6797-infracfg-reset-repair/DESIGN.md).
The generic change is a separately reviewable prerequisite, not an excuse to
remove the refusal behavior. Final test placement and helper visibility need
review against existing MediaTek conventions. Do not introduce a generic API
solely to make tests easy.

Public ID 0 resolves to assert/deassert `0x120/0x124`, mask bit 0. Public ID 1
resolves to `0x140/0x144`, mask bit 0. Public 2, historical public 64, and a
malformed mapped bank must be rejected before a register write. The unproved
RST1 pair and other historical reset names remain excluded. The
[transaction audit](../2026-09-03-mt6797-thermal-auxadc-transaction-audit/README.md)
owns primary hardware-source attribution; this review does not replace it.

The local helper narrows `unsigned long id / 32` to `unsigned int`. Its actual
mapped inputs are `u16`, so this inspection does not establish a reachable
huge-ID bug. When deriving the final helper, retain the full-width bank until
validation and cover invalid input without claiming a demonstrated exploit.

## Consumer and evidence dependencies

| Consumer/evidence | Dependency missing from a provider-only series | Limit of existing evidence |
| --- | --- | --- |
| PMIC wrapper | Historical 0007 supplies the node, reset-header include and reset phandle | [Serviceability](../2026-09-04-mt6797-pwrap-reset-serviceability/README.md) validates the local corrected deployment, not the final upstream revision |
| Thermal | Historical 0519 supplies the thermal reset phandle, with its other driver/resource prerequisites | [Corrected V4 runtime](../2026-09-04-mt6797-thermal-snapshot/results/v4-runtime-pass.txt) establishes bounded observation on the local integrated candidate |
| Reset arithmetic | Production helper/descriptor plus focused KUnit configuration | [Six-case KUnit result](../2026-09-03-mt6797-infracfg-reset-repair/README.md) does not test final rebased code or provider registration failure |

Do not silently bundle either consumer into the reset topic or treat their
runtime results as `Tested-by` for an unbuilt revision. Exact final build/schema
checks and evidence mapping remain necessary. Default profiles, A72 admission,
thermal policy and TOPRGU restart remain outside this topic.

## Related work and routing

The two pinned public patches in `bsg100/gemini-linux` are useful overlap
signals, not code imported here:

- The optional-PWRAP-reset patch bypasses the missing provider by accepting no
  reset control and relying on loader initialization. It does not implement or
  prove the corrected reset mapping.
- The second infracfg-node patch adds the `0x10201000` syscon for bus protection.
  It intentionally avoids registering a second clock provider. This does not
  relocate the reset banks from the AO `0x10001000` resource.

Pinned `MAINTAINERS` routes the clock/provider work to MediaTek and common-clock
maintainers, the binding and DTS to Devicetree/MediaTek maintainers, and the
reset binding to reset-controller maintainers as applicable. Candidate trees
are the common-clock tree, MediaTek SoC tree and Devicetree tree; exact routing
and cross-tree dependency handling remain unresolved. Run upstream
`get_maintainer.pl` on the actual final patches, rather than treating a broad
path match as the recipient list. No submission or message has been sent.

## Authorship and safety

Historical 0001–0003 contain a named author and sign-off; 0514–0516 use an
unsigned synthetic experiment identity. Existing text alone does not establish
who can truthfully certify the final implementation. Audit actual derivation
and obtain genuine certification before submission. Preserve all historical
bytes and never mechanically rename or add a certifying identity.

This audit is host-only and read-only with respect to hardware. It builds no
kernel, writes no device partition, creates no backup, and consumes no device
observer or workload budget. The current corrected thermal session remains
closed to further sampling. A new build, if needed for the final series, must
use the clean pushed revision and explicit Buildbox backend.

## Handoff

- Owner: integration owner, branch `codex/infracfg-upstream-preparation` in an
  isolated small repository worktree; review is integration diff review.
- Scope: this experiment and its upstream-topic inventory entry; no manifest,
  canonical series or candidate delta.
- State: coherent review archive generated; final upstream validation active work.
- Validation: eight public input identities, nine local patch identities and
  seven auditor fixtures passed. The common repository gate passed, including
  all 189 profile-series invariants; Linux-only provenance fixtures were
  explicitly skipped on macOS and remain mandatory in CI. No final kernel
  compilation, schema validation or hardware run was performed.
- Dependencies: final coherent patch derivation, generic bounds/error-path
  review, target selection, focused validation and truthful certification.
- Removal condition: accepted equivalent changes must be present in a selected
  pinned upstream baseline and pass regression before removing local patches.
- Follow-up priority is owned by the [roadmap](../../docs/ROADMAP.md), not this
  historical handoff. This audit does not authorize a boot or upstream send.

## Coherent derivation tooling

[The derivation manifest](derivation-inputs.json) separately freezes upstream
Kconfig, Makefile and checkpatch inputs alongside the previously audited
sources. It does not alter the historical input-audit receipt.
[The generator](scripts/generate-on-buildbox) accepts one exact clean, published
project commit on Buildbox. It fetches the pinned upstream Git commit into a
bounded sparse scratch checkout and emits six unsigned normal patches in an
ignored review package. The six commits separate generic protection, generic
KUnit, binding, provider, SoC KUnit and DTS. They do not enter the active
canonical series or any runtime profile at this preparation stage.

[Source derivation](scripts/derive-topic.py) verifies every original file hash,
every intermediate source, and absence of the new paths in the actual upstream
Git tree before editing. Reset registration precedes platform clock allocation;
this intentionally differs from the historical placement and needs final build
and failure-path validation. The private reset helper retains a full-width bank,
rejects a missing offset table and leaves output addresses untouched on error.
The generated KUnit suites cover generic arithmetic separately from MT6797
mapping; their presence is not a claim that they have run.

[Eight derivation tests](scripts/test-derivation.py) passed against the pinned
public inputs, including all eleven parent-input mutations and all six repeated
phase refusals. They also check exact phase footprints, source anchors, provider
registration order and exclusion of consumer/TOPRGU changes. They fetch public
inputs into memory and do not compile or execute kernel C. The initial DTS
anchor allowed a repeated insertion; its closing-node boundary was tightened
before publication and the repeat fixture now rejects it.

The generation gate performs normal patch replay against the complete upstream
Git tree using a second index, compares the resulting tree identity, and runs
pinned strict checkpatch. Missing sign-off, new-file MAINTAINERS bookkeeping and
commit-log line length are explicitly excluded from this internal style gate;
certification and final routing remain required before submission. The sparse
checkout is removed on exit. Generated review patches remain outside the active
kernel patch inventory until a separately reviewed integration mechanism exists.
No build, schema validation, hardware operation or submission is implicit.

The first Buildbox generation at `b18a0a13` reproduced all six commits through
exact-tree patch replay, then correctly refused publication on five KUnit
continuation-alignment checks and one short Kconfig help paragraph. The
[sanitized refusal](results/first-generation-style-refusal.json) preserves that
result. The sparse source checkout and unpublished partial were removed. The
continuations and help text were corrected before a new exact revision was
submitted; no kernel compilation or device operation occurred in the failed run.


## Coherent review archive result

Exact generator revision `aa9828f93fe111ff80abec73d5a79c1af2873ae6` produced
six normal patches against upstream `4d7d9486c04d917265f64c55bd23b2cc4fe7749c`.
The generated head is `885ecc4a32ec54bc60b570d7a2c88d7b89fd4e18`, with final tree
`04572ddae2b7f5fefaac76525f74c216a98a8c5d`. Replay through a separate Git index
reproduced that exact complete upstream tree. All six patches pass pinned strict
checkpatch with zero errors, warnings or checks under the declared exclusions.

[The generation receipt](results/coherent-topic-generation.json) records each
patch digest, all eleven changed-source digests, replay identity, style counts,
package manifest and successful Linux repository CI. Host review verified the
complete ten-file package inventory and every digest, then inspected each patch.
The review archive is retained privately under
`artifacts/upstream-review/infracfg-aa9828f9/`; it is not an active kernel series.
Buildbox retains the matching small review package, and both disposable sparse
source and project checkouts have been removed.

At that stage this established reproducible derivation and patch applicability to the pinned
upstream tree. It does not establish C compilation, KUnit execution, binding/DT
schema validity, controller registration behavior or runtime support for this
revision. Those gates, actual author certification and current maintainer
routing remain open. The active device inputs and all historical patch bytes
are unchanged; the topic inventory now links this bounded preparation record.

## Exact-upstream build dependency

The original builder and package validator used one global kernel source and
assumed an xz release archive with root `linux-VERSION`. The exact upstream topic
is based on a post-7.3-rc1 commit; the existing 7.1.3 local repair build cannot
validate that whole revision. A [tested integration handoff](SOURCE_INTEGRATION.md)
now supplies a complete source-selection/provenance contract and preservation
fingerprints for all 189 existing profiles. Production integration and its
corrective review are recorded in [INTEGRATION_REVIEW.md](INTEGRATION_REVIEW.md).
The global source remains unchanged. The isolated profile and six appended
canonical patches were subsequently admitted and built as recorded below.

The [concrete profile proposal](PROFILE_PROPOSAL.md) supplies exact source and
patch identities, KUnit/QEMU expectations and cache migration requirements.
[Build admission](BUILD_ADMISSION.md) records integration of those inputs and
the remaining build, package and execution gates. Neither record selects a
device candidate.

## Maintainer discovery method

[The maintainer auditor](scripts/audit-maintainers.py) runs the pinned upstream
`get_maintainer.pl` against all six exact generated patch digests on Buildbox.
It records path-only and path-plus-keyword modes separately, with Git history,
mailmap, file-address harvesting and Fixes-derived recipients disabled. Empty
local configuration and ignore files prevent account-specific exclusions.
The resulting routes are candidates for review, not an automatic mailing list or
proof of the final merge tree. No message or patch submission is sent.

The maintainer audit completed for all six patches in both modes.
[Review notes](REVIEW_NOTES.md) map their routes, identify the path-only omission
of MediaTek reviewers for the generic changes, and record the binding
compatibility question and source-level registration/resource review. The
[full routing result](results/maintainer-routing.json) is pinned evidence;
reviewer discovery does not establish a merge agreement or submission readiness.

## Upstream source archive acquisition

[The bounded acquisition helper](scripts/acquire-upstream-archive.py) downloads
one immutable upstream snapshot directly on Buildbox, with a 512 MiB compressed
limit, five-minute download bound and eight-GiB member-content ceiling. It scans
archive headers without extracting a source tree, refuses traversal, lexically
escaping link targets, duplicate members and special nodes, and compares twelve reviewed files
against [pinned inputs](archive-inputs.json), including the upstream Makefile.
Five [fixture groups](scripts/test-archive-members.py) cover member safety and
actual small archive content refusals. This is source acquisition, not a build
or an independent full-Git-tree equivalence proof. A retained archive may be
reused only against its subsequently published checksum; unexpected existing
state is preserved and refused. Regenerable abandoned partial downloads are
cleaned under an exclusive acquisition lock.

Exact acquisition revision `68edda42` passed: the gzip archive is 269,814,253
bytes, SHA-256
`45590c057805bc9cf7281ce04d5dbde5316b7c8b017998cafac301f67e92682d`, with root
`linux-4d7d9486c04d917265f64c55bd23b2cc4fe7749c`. All 102,310 members passed the
header safety scan; all twelve reviewed input hashes agree. The
[archive receipt](results/upstream-archive.json) records the exact source URL,
content counts and reusable Buildbox cache location. No Linux tree was extracted
and no archive or kernel source was copied to the host. The complete upstream
Git tree was not independently reconstructed by this archive scan.
The acquisition scanner is not an extraction validator; production preparation
additionally checks complete link traversal as recorded in the integration review.
The original acquisition location is historical: the verified archive was
subsequently adopted into the production checksum-keyed cache and used by the
successful build. [The execution record](BUILD_ADMISSION.md#completed-build-and-fetch)
owns those results; do not reacquire another copy at the old location.

## Submission readiness integration

The [unsigned readiness packet](SUBMISSION_READINESS.md) and
[cover draft](UNSIGNED_COVER_LETTER.md) from `bca8d158` are adopted after
independent review of advertised refs, selected primary-file identities, patch
pins, routing and the concrete pending MT6797 common-probe conversion.
No message has been sent and no author certification is inferred.

The review accepts the proposed optional reset-cell compatibility correction
and the separate common-helper cleanup fix for reset failure after clock
publication. Normal driver-core failed-probe cleanup already clears driver data;
the minimal correction need not add a second clear. Publication failure must
retain its existing unwind path. These are reviewed implementation directions,
not changed patch inputs. The validated six-patch topic and its original
receipts remain unchanged; revised inputs need their relevant checks.

## Common-helper cleanup integration

The [separate cleanup proposal](cleanup-proposal/README.md), generator and
[completed generation record](cleanup-proposal/GENERATION_RESULT.md) are
adopted through `20254243`. Independent review confirmed the reset-error
edge and actual-C fixture coverage. The generator's publication and stale
scratch corrections passed 14 actual-shell guard cases in coordinator review.
Integration verified all four original package members, their byte counts and
SHA-256 identities, and the original inventory's explicit patch-path mapping.
The receipt records successful full-tree replay and strict style checks.
No second generation, private transport reproduction or device action occurred.

The fix removes the published clock provider before freeing its data after
reset-registration failure; clock-publication failure keeps its existing unwind.
Actual author certification and in-kernel validation remain separate. The
original six-patch topic and its prior results remain unchanged.

The separate [provider compilation](PROVIDER_COMPILE.md) selects only the two
reviewed lifecycle proposals; it does not replace the six-patch validation.

## Binding compatibility preparation review

The five-file [compatibility preparation](binding-compatibility/README.md)
from `369d2cbc` is adopted after coordinator review. The pure derivation was
reproduced: it retains the exact eight-line two-ID header diff, omits only the
schema hunk and rejects all three changed inputs. The 25 prepared DTS cases
cover old/new MT6797 descriptions, malformed values and eight existing required
compatible branches. Their outcomes remain expectations; no schema case has
been executed by this preparation or its integration. Original patch bytes,
selected profiles and the just-built two-patch source state remained unchanged
at that preparation checkpoint.

Subsequently, [compatibility attempt 3](binding-compatibility/ATTEMPT_3.md)
completed the accepted 50-row comparison, and the
[revised application series](revised-topic/INTEGRATION.md) passed independent
source comparison and full-tree replay. Those records supersede the pending
execution status above. The [September 10 routing refresh](SUBMISSION_READINESS.md#september-10-refresh)
records current selected upstream files and maintainer sections; authorship,
certification and final submission coordination remain open.

The [unsent ordering inquiry](ORDERING_INQUIRY_DRAFT.md) states the one
maintainer decision needed before selecting reset-first or conversion-first
integration. It is a draft for review, not an upstream message or patch
submission.

## Target-tree discovery (2026-10-06)

For the six-patch `series-mt6797-infracfg-revised-kunit` selection:

- **Existing files.** `reset.c`, `clk-mt6797.c`, `Makefile` and
  `mt6797.dtsi` are byte-identical at the profile base `165768bb…`, torvalds
  `master` `67f0943b394d920b6c142aad8c6af94340342ae7` and linux-next
  `master`. `drivers/clk/mediatek/Kconfig` differs in linux-next only by an
  unrelated `depends on OF` for the MT8173 mfgtop driver.
- **New files.** `reset-internal.h`, `reset-test.c`,
  `clk-mt6797-reset.h`, `clk-mt6797-reset-test.c` and
  `include/dt-bindings/reset/mt6797-resets.h` exist in none of these trees, so
  no one else has added them.
- **Application.** All six patches apply, in order, to the linux-next copies
  of these files.
- **Not done.** A search of the lore.kernel.org archives for overlapping
  postings: the archive's bot challenge blocks it from this host. Check it
  manually.

The earlier KUnit and schema results stay valid for the touched files, which
are unchanged at mainline HEAD. Certification and routing remain the
owner's.

## Upstream refresh (prepared 2026-12-11)

Checked against torvalds `master`
`b3b75d4f18c4fe2f2be3cb718095483d46330808` (after v7.4-rc6, committed
2026-12-10), in a shallow clone deepened to 2026-08-01. The six patches are
the ones [`series-mt6797-infracfg-revised-kunit`](../../patches/series-mt6797-infracfg-revised-kunit)
selects, unchanged.

- **Applies cleanly.** Plain `git am` of all six, in order, with no three-way
  fallback. No rebase was needed, so there is no `rebased-*` directory.
- **Not merged or superseded.** The out-of-bank check is still missing from
  `reset.c`, `clk-mt6797.c` still registers no reset provider, and
  `mt6797-resets.h` doesn't exist. Since 2026-08-01 the touched files had only
  `8d5fa37307` ("clk: mediatek: reset: Fix device registration kernel-doc").
  It doesn't overlap. The MT6797 common-probe conversion named in the
  [ordering inquiry](ORDERING_INQUIRY_DRAFT.md) hasn't landed, so that question
  is still open. Mailing-list archives weren't searched.
- **Build.** With the three upstream topics applied together, `allnoconfig`
  plus the profile fragments, the touched objects built with `W=1` and no
  warnings, both KUnit test objects included. The KUnit suites weren't run on
  this base.
- **DT.** `make dt_binding_check DT_SCHEMA_FILES=mediatek,infracfg.yaml`
  passed, with dtschema 2026.6. `CHECK_DTBS=y` on `mt6797-evb.dtb` and
  `mt6797-x20-dev.dtb` gave no warnings before or after the series, and the
  patched DTB has `#reset-cells = <1>` on the infracfg node.
- **`checkpatch.pl --strict`.** Every patch has the expected missing
  `Signed-off-by` error. Patches 1, 2, 4, 5 and 6 also have commit-message
  lines over 75 columns. Patches 1 to 5 also get the "does MAINTAINERS need
  updating" warning for new files, but `get_maintainer.pl` already maps every
  new file to an existing section. There are no code style findings.
  Earlier records said only the sign-off was missing. That was either from a
  narrower run or an older checkpatch.
- **Maintainers** (`get_maintainer.pl --nogit`). Patches 1, 2, 4 and 5 go to
  the MediaTek clock drivers maintainer (AngeloGioacchino Del Regno), the
  common clock framework maintainers (Stephen Boyd, Brian Masney, Jerome
  Brunet) and the MediaTek SoC maintainer (Matthias Brugger). The lists are
  the MediaTek clock list and the moderated MediaTek and ARM lists. Patch 3,
  the header, goes to the reset controller maintainer (Philipp Zabel), the DT
  binding maintainers (Rob Herring, Krzysztof Kozlowski, Conor Dooley) and the
  MediaTek SoC maintainers, with the devicetree list. Patch 6, the DTS, goes
  to the DT binding and MediaTek SoC maintainers.
- **Authorship.** All six have the placeholder `From:` and no sign-off. None
  says that tools were used.

The owner's remaining steps:

1. Settle the ordering question: reset first, or the conversion first.
2. Apply the six patches to the chosen base and review each one until you
   can defend it in review.
3. Rewrap the commit messages to 75 columns.
4. Add the tool disclosure that the kernel's `generated-content.rst` asks for,
   in each changelog and in the cover letter: which tools, which parts, and
   how it was tested. See the summary in the
   [RTC record](../2026-09-08-mt6397-rtc-irq-fix/README.md#upstream-refresh-prepared-2026-12-11).
5. Make yourself the author and add your own `Signed-off-by` as a single
   step, which is the DCO certification: with your own `user.name` and
   `user.email` set, run
   `git rebase --exec 'git commit --amend --no-edit --reset-author -s' BASE`.
6. Re-run the KUnit suites on the final base, then `checkpatch.pl --strict`
   and `get_maintainer.pl`, and search the archives for overlapping work.
7. Update the [unsigned cover draft](UNSIGNED_COVER_LETTER.md) and send the
   series yourself.
