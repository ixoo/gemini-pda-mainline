# Experiment: the emulated Gemini in a web page

## Record

| Field | Value |
| --- | --- |
| ID | `2026-12-13-gemini-wasm` |
| Status | `running`; the kernel reaches its prompt in a page |
| Subsystem | tooling, website |
| Device variant | Gemini PDA, MT6797X (the [QEMU model](../2026-12-12-gemini-qemu/README.md); no device is used) |
| Date(s) | 2026-12-13 |
| Investigator(s) | Julien Etienne, Claude |
| Tracking issue | none |

## Question or hypothesis

Can the QEMU model run in a browser, unmodified image and all, fast enough for the project's
[website](../../docs/RELEASE_2_PLAN.md#website-and-a-gemini-in-the-browser)? This first test stops at
a text prompt one can type at: it has no GPU, storage or Arch root.

As for the model itself, nothing here is hardware evidence.

## Provenance and environment

- QEMU 11.1.4 (`d82d183997549b1c62836a19621dad1cb48fbaf5`) and the model at repository commit
  `90307bc4b`.
- Code generation: QEMU 11.1.4 only has an interpreter for the browser, and so does 11.2.0-rc4. The
  fast build adds Kohei Tokunaga's series
  [wasm: Add Wasm TCG backend based on wasm64, v4](https://patchew.org/QEMU/cover.1769407033.git.ktokunaga.mail@gmail.com)
  (`0c1260ac95d5e345e9b97ea261f212fb532bf638`), rebased here. Its MIPS host parts are dropped, as
  11.1.4 has no MIPS host.
- Emscripten 4.0.10 and QEMU's own recipe for the libraries, with the changes listed in
  [`build-deps.sh`](build-deps.sh).
- Boot image 158, SHA-256 `ec7e9778eda887bc9f9ca9cf72cc97c7616f03185b4c4bf59b13fb1bfa4b3d20`, unchanged.
- An Apple M3 Mac with 16 GB; Node 26.13.1 and Chrome 158, run headless with an empty profile.

## Safety assessment

No device is involved. The page is served to this machine only. The boot image holds the station's
public SSH key, and is not to be published as it is
([release plan](../../docs/RELEASE_2_PLAN.md#what-has-to-be-fixed-first)).

## Associated code

- [`build-deps.sh`](build-deps.sh) and [`build.sh`](build.sh): everything from source, on Linux, in
  about 15 minutes on 48 cores.
- [`page.c`](page.c): the panel and the keyboard, shared with the page.
- [`index.html`](index.html) and [`serve.py`](serve.py): the test page, which times itself, and a
  local server with the headers that threads need.

## Procedure

```sh
experiments/2026-12-13-gemini-wasm/build-deps.sh WORK
experiments/2026-12-13-gemini-wasm/build.sh WORK
experiments/2026-12-13-gemini-wasm/serve.py WORK/b-jit BOOT_IMAGE
```

Open the address it prints in Chrome, wait for `station#`, click the screen and type. The browser
must support 64-bit WebAssembly memory. Only Chrome and the desktop app's own browser were tried.

## Observations

The same boot with 2 GiB, no GPU and no storage, from the start to the driver loading just before
the prompt, one run each unless stated:

| Where | Time |
| --- | --- |
| QEMU on the Mac | 34 s, about 30 s of it the station waiting for its absent storage |
| Chrome 158, code generator | 128 to 170 s, three runs |
| Node, code generator | 140 s |
| Desktop app's browser, pane hidden, code generator | 222 s |

With the guest's clock tied to its instructions (`-icount shift=1,sleep=off`), so that waits cost
nothing, the interpreter took 342 s in Node against 4.3 s for QEMU on the Mac: about 80 times slower.
The code generator printed only its first lines in 240 s in that mode, and aborted with a single thread, so
it has no such number.

- **Download:** 5.2 MB of emulator, compressed, and a 13 MB boot image.
- **Typing:** slow typing works, and a letter shows 0.1 to 0.4 s after its key in Chrome. Fast typing
  does not: `echo hello gemini` at 160 ms a key came out as `ecohellllll gi`, some letters missed and
  others repeated, even with the page sending one key at a time.
- **Spread:** three Chrome runs took 128, 140 and 170 s to the same line.

What had to change, none of it in the model's sources:

- libffi computes addresses with 32-bit shifts, so it read nonsense above 2 GiB. The guest's
  reservations need 2 GiB of memory, which puts the program's own above that.
- The loader's 30 s watchdog restarted the guest before its kernel took it over. The build leaves it out.
- The GPU model's `_Float16` becomes `__fp16`.
- Emscripten answers a read of the standard input with a browser dialog, which stopped the page in
  Chrome. The page now says there is none.
- Of five taps each, 80 ms registered none, 120 ms one, 160 and 200 ms all five once, and 250 ms
  seven letters, as the kernel repeats a held key. The page sends each key as a tap of 180 ms, one
  after the other, so a held key does not repeat.

## Analysis

The processor is the limit, and WebGPU would not help it. A text Gemini answers once it has
started, but two to three minutes is long to wait, and the guest scans its keyboard too slowly for
normal typing. No fixed tap length fits that: the page has to learn from the model when a key was
read. About thirty seconds of that are the missing storage. A
saved state would skip the rest, but the model cannot save its state yet.

The desktop needs far more: its GPU jobs took up to a second each in the model's interpreter on the
Mac itself. Nothing here measured them in a browser.

## Conclusion

`confirmed`: the unmodified boot image 158 starts in a web page, shows its console on the emulated
panel and takes typed keys.

`inconclusive`: whether the desktop can run in one.

## Follow-up

- Let the model say when the guest has read a key, so that the page can send the next one.
- Skip the storage wait with a small emulated eMMC, then a saved state.
- Firefox and Safari, a phone, and a machine with less memory.
- A release boot image without the station's key, before anything is published.
- The code generator's faults with one thread and with `-icount`, for its author.
