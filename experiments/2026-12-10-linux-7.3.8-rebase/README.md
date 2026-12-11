# Experiment: rebase the station series onto Linux 7.3.8

## Record

| Field | Value |
| --- | --- |
| ID | `2026-12-10-linux-7.3.8-rebase` |
| Status | `running`: the series is rebased and reproduces exactly; the station-dvfs profile builds on Buildbox (package `c3f77bd3`); a boot is pending |
| Subsystem | Kernel baseline, all station patches |
| Device variant | Named Gemini PDA development unit, mainline station on boot2 |
| Date(s) | 2026-12-10 |
| Investigator(s) | Julien Etienne; Claude (rebase) |
| Tracking issue | none |

## Question or hypothesis

Does the `series-a53-station` series, written against Linux 7.1.3, carry onto
the 7.3.8 stable release so that the station profiles build from it without
losing any change?

## Provenance and environment

- Kernel release: 7.3.8, released 2026-12-06, from
  `https://cdn.kernel.org/pub/linux/kernel/v7.x/linux-7.3.8.tar.xz`, SHA-256
  `92e118f37ec9971bb20f91144cc5907fac4af7899f60109681ce2462e0e22eec`.
- Input: the 1037 entries of `patches/series-a53-station` at `714b61ca8`
  (510 `v7.1.3/`, 522 `proposals/`, 5 `upstream-4d7d9486/`).
- Output: 1036 patches in [`patches/v7.3.8/`](../../patches/v7.3.8/); their
  concatenation hashes to
  `f6aa11c3fab65501d983e833e4e1bd650f01d1495b700acc88408d2a38ac201b`.
- [`results/origins.tsv`](results/origins.tsv) maps each new patch to the
  patch it was rebased from.
- Work done in the dev VM; compile check with the VM toolchain only.

## Safety assessment

Repository and VM work only. Nothing is written to the device. The 7.1.3
patches, `patches/series-v7.1.3` and the experiments that link to them stay
unchanged.

## Procedure

1. Import the 7.1.3 series onto a 7.1.3 tree, one commit per patch, applied
   with the build's own `git apply --unidiff-zero`.
2. Rebase the commits onto the v7.3.8 tag, resolving each conflict against the
   upstream change that caused it.
3. Export with `git format-patch`; apply the export to a clean v7.3.8 with
   `git apply --unidiff-zero --index` and compare `git write-tree` with the
   rebased branch's tree.
4. Build `Image`, the modules and the device trees for the
   `mt6797-a53-station-dvfs` profile in the VM.

## Observations

- One patch was dropped: "regulator: core: hold the late cleanup off during a
  system suspend". 7.3.8 already does this upstream.
- The export applied to clean v7.3.8 gives tree `d0f66924`, the same as the
  rebased branch.
- The VM build of `Image`, all 313 modules and the device trees passed. The
  three warnings it printed are also printed on 7.1.3.
- Conflicts and how they were resolved, by patch subject:
  - Late-CPU static census: `ARM64_HAS_BBML2_NOABORT` became
    `ARM64_HAS_BBML3` upstream. The MIDR list moved to file scope as
    `supports_bbml3_list`, and the census classifies BBML3 by that list only
    (the A72 is ARMv8.0, MMFR2.BBM=0).
  - P32A rollback prefix (`kernel/cpu.c`): upstream split the rollback result
    into `rollback_ret`, so the recorder logs `rollback_ret`.
  - SCPSYS confirmed-OFF, retain-failed state and CONN primary-first OFF:
    upstream took caps `BIT(13)` and `BIT(14)`. The local caps move to
    `BIT(15)`, `BIT(16)` and `BIT(17)`, and the caps field widens to `u32`.
  - SCPSYS status-read errors: upstream moved the OFF ACK poll into
    `scpsys_ctl_pwrseq_off` and `scpsys_modem_pwrseq_off`, so the
    coherent-state wait moves there too. Primary-first OFF now falls through
    to that wait instead of returning before it.
  - Panfrost idle power-off: upstream already drops the leftover runtime-PM
    reference in `panfrost_remove`, so the duplicate put was dropped.
  - Panfrost rate drain: only `rate_lock` is still initialised in
    `panfrost_device_init`.
  - DSI IRQ mask: upstream moved `lane_ready` and `clk_hs_mode` out of
    `mtk_dsi_poweron`; the interrupt clear and enable stay at the end of
    power-on.
  - MTU3 suspended bus and reconnect: upstream now soft-disconnects the gadget
    on system suspend, which is what fails on a suspended bus.
    `reconnect_on_resume = connected && bus_suspended` skips that
    disconnect.
  - API renames: `of_drm_get_panel_orientation` became
    `drm_of_get_panel_orientation`, `MMSYS_ROUTE` takes seven arguments, and
    the struct device offline flags use accessors.
- Authorship: at the owner's direction, every new patch names Julien Etienne
  as author and carries his `Signed-off-by`. This replaces placeholder authors
  on 552 patches and placeholder sign-offs on 29; the 7.1.3 originals keep
  theirs.
- Buildbox built `mt6797-a53-station-dvfs` with modules from `6b3f59d96`,
  after the Qualcomm-only `CONFIG_QCOM_PBS=y` was dropped from the station
  fragment (7.3.8 no longer kept it). Package inventory
  `c3f77bd31fcccacc6188bca44e78ca49462fdaf506ee4e0e3ae7334234c53ea7`,
  config `aab7ac1646cfc408d0cf86ecd5414894b28133e88e40348805bd016bdd55501e`,
  `Image.gz` `b1b1ac5dc01121fc112b236925c104ae5eb21cb1d5ae06da3f865bfc4f16d26a`,
  313 modules, 128 device trees; the fetched copy matches its checksums.

## Analysis

The export reproduces the rebased tree exactly, so the files in
`patches/v7.3.8/` are what was compiled. A compile is not a boot. The MTU3
change alters behaviour: the USB gadget link is now soft-disconnected across
a system suspend.

## Conclusion

`inconclusive` until the Buildbox package is validated and boots.

## Follow-up

- Boot it on boot2 and check the USB gadget across a system suspend.
