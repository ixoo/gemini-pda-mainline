# Experiment: speakers, headphones and microphones through UCM

> On 2026-12-13 the files here that build the system moved, with their history, to
> [gemini-pda-arch](https://github.com/ixoo/gemini-pda-arch). Links to them lead to their last copy in this repository.

## Record

| Field | Value |
| --- | --- |
| ID | `2026-11-08-gemini-audio-ucm` |
| Status | `completed`: speaker, microphone and the S32_LE fix work under PipeWire; headphone switching untested |
| Subsystem | audio: card profile for PipeWire |
| Device variant | named Gemini PDA (MT6797X), Arch card root |
| Date(s) | 2026-11-08 |
| Investigator(s) | audio session; device runs by the project custodian |
| Tracking issue | none |

## Question or hypothesis

The owner wants the speakers as the default output and the microphones as the input. The
[Arch root](../2026-11-06-gemini-arch-root/README.md) has one PipeWire sink, on the headphones,
with no profile for the card.

Hypothesis: an ALSA UCM profile with three devices (Speaker, Headphones with the `Headphone Jack`
control, and Mic) is read by `alsaucm`, and each device's sequence sets the mixer to play on that
output or capture from the microphones. With it, WirePlumber can use the card itself: one sink with
a speaker and a headphone port, switching on the jack, and one source.

It is falsified if `alsaucm` does not find or parse the profile, a device's sequence leaves the
mixer wrong, or a tone is not heard on the selected output.

## Design

- [`HiFi.conf`](https://github.com/ixoo/gemini-pda-mainline/blob/4dc5cf370b2acaf94ca4a83aa16a61b9c96658df/experiments/2026-11-08-gemini-audio-ucm/ucm2/Gemini/HiFi.conf), and its entry,
  [`mt6797-mt6351.conf`](https://github.com/ixoo/gemini-pda-mainline/blob/4dc5cf370b2acaf94ca4a83aa16a61b9c96658df/experiments/2026-11-08-gemini-audio-ucm/ucm2/conf.d/mt6797-mt6351/mt6797-mt6351.conf). The entry's directory
  assumes the card's driver name is `mt6797-mt6351`; the test prints it.
- The [card routing](../../patches/proposals/0399-ASoC-mt6797-add-the-Gemini-speaker-amplifiers.patch)
  feeds the AW8736 inputs from the headphone outputs, as stock's `OpenSpeakerPath` does. So both
  outputs use PCM 0, and they differ only in `Speaker Switch` and `Headphone Switch`. When the
  speakers play, a plugged-in headphone gets the same signal, and `Headphone Volume` sets both levels.
- `Headphone Volume` stays at 0, −10 dB, the only tested value. Volume is PipeWire's software volume.
  The amplifiers' gain is fixed by their mode (3) at power-up, and they are enabled only while a
  stream plays.
- Headphones have the higher priority, so with the jack in they are selected; the speakers are
  the default otherwise.
- Device comments are the names the owner expects to see in the desktop's audio panel:
  "Speaker", "Headphones" and "Mic".
- The microphones are AIN0 and AIN2 at 18 dB PGA, the tested capture setting. Which physical
  microphone each one is, is not established.

## Safety assessment

Mixer writes only, through the sequences, and quiet tones: no kernel, NVRAM, calibration, radio or
eMMC change. The test uses a copy of the UCM tree in `/tmp` through `ALSA_CONFIG_UCM2` and installs
nothing. Speaker loudness at full scale is not measured, so the test uses the −40 dBFS tone at the
minimum gain. Stop on a loud or distorted speaker.

## Associated code

- [`ucm-test.sh`](ucm-test.sh): device test, root.
- [`speaker-filter-test.conf`](speaker-filter-test.conf): test only, a filtered speaker sink for a live A/B.

## Procedure

Run by the custodian on the card root, owner present, headphones out for the speaker tone and in for
the headphone tone:

1. `ucm-test.sh PROFILE_DIR TONE`, with `PROFILE_DIR` holding this experiment's `ucm2` tree and
   `TONE` the −40 dBFS 48 kHz stereo tone used before.
2. The owner says where each tone is heard.

| Observation | Next |
| --- | --- |
| Profile listed, tones on the right outputs, capture not silent, switches as expected | Hand the profile to the Arch root; WirePlumber uses the card |
| No profile found | Move the entry to the driver name `/proc/asound/cards` shows |
| A sequence fails | Fix the control name or value from `run.log` |
| Speaker tone silent with `Headphone Switch` off | The speakers need the headphone pin; enable both in the speaker sequence |

## Observations

Before any UCM test, on card-27 (boot `58bcf387`, station-work-98 kernel), run by the custodian. Speakers
enabled by hand through PipeWire's single headphone sink: `Speaker Switch` on, `Headphone Volume` 0, sink
volume 0.25. The owner first reported sound on the left speaker only. Both amplifier enables (GPIO243/244)
were owned by their amplifiers and high while playing. With the left and right tones, then music, the
owner: "all sounds ok". So both speakers work on this kernel; the first report was not a fault.

**card-31 (boot `242ba06e`, station-work-100 kernel), run by the custodian with the owner's PipeWire
stopped**, the steps of `ucm-test.sh` by hand from a copy of the profile made before the device comments
were renamed. `/proc/asound/cards` gives the driver name `mt6797-mt6351`, so the entry directory is right.

- `alsaucm` lists the `HiFi` verb and the Speaker, Headphones and Mic devices, with `PlaybackPCM` on
  device 0, `CapturePCM` on device 3 and `JackControl` `Headphone Jack`.
- Speaker, jack out: only `Speaker Switch` on; −50 dBFS tone three times, rc 0. The owner: "yes it worked".
- Headphones, jack in: only `Headphone Switch` on. The owner: "yes heard the tone only in headphones".
- Mic: both microphone switches on, `PGA Volume` 3,3; 2 s capture, rc 0, RMS −40.0 and −39.1 dBFS. The
  owner was not asked to judge it.
- Setting the verb again turns every switch off; `PGA Volume` stays 3,3.
- Speaker ladder, 1 kHz tones straight to the PCM, each twice, owner asked after each: clean at −55, −50,
  −45, −40, −35 and −30 dBFS.

Before this, on the same card with the manual sink, the owner found YouTube saturates the speakers at
100 % stream volume, and 55 % is the most without saturation, at a sink volume of 0.35. Both are the
desktop's figures. If both are PipeWire's cubic volumes, that is about −43 dB.

Same card and setup, 2 s sines on both channels straight to the speaker PCM, each twice, levels chosen by
halving, owner's words:

| Frequency | Levels (dBFS) and owner |
| --- | --- |
| 100 Hz | −40, −25, −15: not heard |
| 200 Hz | −40, −25: "nothing"; −20: "rattly"; −15: "rattly" |
| 400 Hz | −40: "nothing"; −25, −20, −15: clean |
| 1 kHz | −25, −15: clean, and −55 to −30 clean in the ladder |

At the owner's suggestion the custodian then played sines into the speakers and recorded them with the
built-in microphones (Speaker and Mic devices together, `PGA Volume` 3,3, jack out). Mic fundamental for
a −25 dBFS input, uncorrected for the microphone's own response:

| Hz | 150 | 200 | 250 | 300 | 350 | 400 | 500 | 600 | 800 | 1000 | 1500 | 2000 |
| --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- | --- |
| dBFS | −75.1 | −83.8 | −79.7 | −76.0 | −70.8 | −63.2 | −62.7 | −53.5 | −43.1 | −44.2 | −34.8 | −41.1 |

At 1 kHz the microphone tracked the input linearly from −40 to −15 dBFS. Its residual stayed at the noise
floor, about −55 dBFS, everywhere, including 200 Hz at −15 dBFS where the owner heard rattle, so this
setup cannot see the rattle.

A filter test followed: a PipeWire filter-chain sink with a 4th-order high-pass at 450 Hz and a −4 dB
cut at 1.6 kHz ([`speaker-filter-test.conf`](speaker-filter-test.conf)), ahead of the card's sink, with
the same YouTube video. With the filter the owner heard "still clipping above 60% volume", and without
it the same. Afterwards the file was removed.

The owner also described a 1 kHz −15 dBFS tone through PipeWire, from a suspended sink, as "clean in the
middle, start and stop were a bit rough". A DAPM trace of one direct play (Speaker device, jack out):
the amplifiers' power-up events (Speaker Amp R and L DRV, about 44 ms each for the mode pulses) ran at
4340.917 and 4340.962 s, before the headphone outputs' power-up events at 4341.006 and 4341.009 s. At
power-down the amplifiers went first, at 4343.013 and 4343.015 s, then the outputs at 4343.017 s.

Then the custodian found the YouTube distortion. PipeWire opens PCM 0 as S32_LE (`hw_params`: S32_LE,
48 kHz, 2 channels); every clean tone before was S16_LE through `aplay`. The owner's thresholds, stream
45 % clean and 55 % distorted at sink 0.35, put the peaks near −48 and −43 dBFS. A capture of the sink
monitor showed clean samples, peak −12.0 dBFS, at the distorting setting. Speaker into microphone, same
1 kHz tone, PipeWire off:

| Format and level | Mic fundamental (dBFS) | THD |
| --- | --- | --- |
| S16_LE −40 dBFS | −59.1 | 0.4 % |
| S32_LE −40 dBFS | −29.3 | 155 % |
| S16_LE −30 dBFS | −48.8 | 0.3 % |
| S32_LE −30 dBFS | −32.4 | 59 % |

**`0707` and `0712` on card-31 (boot `d41819cc`, `7.1.3-gemini-a53-station`), run by the custodian.** Modules
from package `97655c74` (commit `5abb47f2`): `snd-soc-aw8738.ko` `b6e12ad4…`, `snd-soc-mt6797-afe.ko`
`617327d3…`, `mt6797-mt6351.ko` `f1f743ec…`, swapped in by `rmmod` and `insmod` with no errors.

| Format and level | Mic fundamental (dBFS) | THD |
| --- | --- | --- |
| S16_LE −40 dBFS | −60.8 | 0.5 % |
| S32_LE −40 dBFS | −61.9 | 1.1 % |
| S16_LE −30 dBFS | −50.0 | 0.5 % |
| S32_LE −30 dBFS | −51.7 | 0.4 % |

DAPM trace of one play: headphone outputs' power-up events at 122.345 and 122.348 s, then the amplifiers'
at 122.348 and 122.389 s; at power-down the amplifiers at 124.439 and 124.441 s, then the outputs at
124.443 s. Three tones from silence, 8 s apart, on the speakers. The owner: "no clicks!".
Then YouTube through PipeWire on the same boot: at the old sink 0.35 it was now very quiet. With the sink
at 0.60 and the owner adjusting the browser and the output slider: "all works", with no clipping reported.
A microphone capture through PipeWire was not run, since this card has no PipeWire source yet.

On card-32 with gemini-base and station-work-101, the custodian found WirePlumber showing only "Dummy
Output". ACP opens capture PCM 3 to probe the profile before it enables the Mic device; with the UL1 route
off, the front end has no backend ("no backend DAIs enabled for Capture_1"), the open fails with EINVAL and
both HiFi profiles are dropped. With the two `UL1_CH* ADDA_UL_CH*` switches moved into the verb, Speaker and
Mic appeared. The profile now does that. The switches are DAPM routing: with the microphone pins off, they
power nothing.

gemini-base 40, with that profile, installed live on the same boot (`0bad0df9`), run by the custodian and the
Arch session: active profile "HiFi (Mic, Speaker)", sink "Built-in Audio Speaker" at 0.60, source "Built-in
Audio Mic", muted by default. With the microphone briefly unmuted, `pw-record` captured a 1 kHz −15 dBFS tone
played on the speaker: Goertzel magnitude 84-94 left and 53-60 right, against about 1.0 before the tone.

**Playback power, card-32 (boot `8990918b`, station-work-112), run by the custodian.** On battery, display
off, CPU0 only, PipeWire stopped, a silent S16 stream straight to PCM 0, 60 one-second `current_now`
samples per state. An unplanned lid-close suspend split the run; the baselines differ between parts, so
only differences within a part count.

| State | Mean (mA) | Difference |
| --- | --- | --- |
| Part 1: no stream | 150.6 | |
| Part 1: stream, both outputs off | 149.5 | about 0 over no stream: the AFE side |
| Part 1: stream, headphone output on, headphones in | 157.0 | +7.5 over outputs off |
| Part 2: no stream | 284.5 | |
| Part 2: stream, headphone output on, headphones out | 291.1 | +6.6 |
| Part 2: stream, speakers on | 355.4 | +64.3 over the headphone output |

The memif interrupt ran at 8.2 per second. The `aplay` left running across the suspend then logged
"mtk_afe_pcm_pointer hw_ptr err" 16 times after resume and failed with an I/O error.

**`0754`, card-32 (boot `4b7955ba`, station-work-114), run by the custodian.** `snd-soc-mt6797-afe.ko`
`36be2cb1…` swapped in, PipeWire stopped, both outputs off. A silent `aplay` to PCM 0 ran across a 20 s
s2idle cycle (RTC alarm, `systemctl suspend`). After resume `aplay` reported "Suspended. Trying resume. Failed.
Restarting stream. Done." and kept running: RUNNING, `hw_ptr` advancing 96,852 frames in about 2 s, no
"hw_ptr err" and no audio kernel messages. A fresh 1 s `aplay` afterwards returned 0. A PipeWire stream
across suspend was not tried. Running `audio-start` again after the module swap printed `snd-failed`,
because it tried to load modules already loaded; it now skips those.

## Analysis

The hypothesis holds: the profile is found, each device's sequence sets only its own switches, and each
tone plays only on its own output.

The speaker amplifiers are nearly all of the playback cost, and they are on only while a stream holds the
path, so the saving is in closing idle streams; PipeWire suspends idle nodes after a few seconds. A stream
open across a system suspend breaks: `0671` only stops and restarts the AFE, and a resumed stream is not
given its memif addresses again.
[`0754`](../../patches/proposals/0754-ASoC-mediatek-mt6797-keep-open-streams-working-acros.patch) saves and
restores them with the rate, format and routing registers. With it a stream left open across s2idle carries on after
resume: ALSA re-prepares it, since the AFE does not support a native resume.

Speaker saturation is not fixed by the profile. `Headphone Volume` is already at its minimum, and nothing
lower exists in hardware. A 1 kHz sine is clean at −30 dBFS, yet music distorts near −43 dB if the volume
figures are cubic. Inference: the distortion depends on frequency, such as bass overdriving the small
speakers, which a 1 kHz tone does not show. Low-frequency tones test that.

They point that way: 200 Hz rattles as soon as it is audible, and 400 Hz and 1 kHz stay clean to −15 dBFS.
So a level cap alone does not help, and the speaker needs the bass removed, a high-pass somewhere between
200 and 400 Hz; the exact corner is not measured. The microphone loop shows the speakers give about 20 dB
less at 400-500 Hz than at 1 kHz and 30-40 dB less below 350 Hz, so a high-pass there costs little audible
level. The levels do not fully fit the YouTube figures: on the
cubic reading, music's bass would sit well below −20 dBFS when it saturated. So whether the high-pass
removes the saturation the owner hears needs a listen with music. Stock's kernel does not use the AFE's
downlink IIR, so stock's speaker compensation, if any, is in its closed audio HAL.

The speakers and headphones share one PCM and one DL path, so any filter on that path also takes the
bass out of the headphones, unless it follows the selected output.

The filter test refutes the bass reading for the YouTube saturation: removing the bass made no audible
difference. The cause is still unknown. The levels argue against the speaker or DAC: at those volumes
music reaches the DAC far below the −15 dBFS that tones stay clean at.

**The YouTube distortion is S32_LE handling in the AFE.** An S32_LE sample comes out about 30 dB louder
and garbled, which fits the memif reading the low 24 bits of each 32-bit word: −48 dBFS is 2⁻⁸, where
that starts to wrap. In the driver, `mtk_memif_set_format()` handles S32_LE by setting the memif's HD
align bit, but the MT6797 memif table names no align register, so the write lands in register 0,
`AUDIO_TOP_CON0`, bit 0. [`0712`](../../patches/proposals/0712-ASoC-mediatek-mt6797-describe-the-memif-HD-alignment.patch)
gives each memif its bit in `AFE_MEMIF_HDALIGN`. Capture has the same fault, so a PipeWire microphone
source in S32_LE would be 48 dB too quiet until it lands. The level and bass readings above are
withdrawn: the tones never used S32_LE.

`0712` fixes it: S32_LE now plays within 1.7 dB of S16_LE with THD about 1 % or less.

The rough start is an ordering fault. DAPM sorts output drivers of one type by register before
component, so the amplifiers, with no register, power up before the headphone outputs that feed them,
and the outputs' power-up transient reaches the speakers. Power-down is already in the right order.
[`0707`](../../patches/proposals/0707-ASoC-aw8738-switch-the-amplifier-on-after-the-output.patch)
gives the amplifiers a later DAPM sub-sequence. With it the outputs power up first and the owner heard no
clicks at start or stop.

## Conclusion

`confirmed` for the profile on card-31 through `alsaucm`, and under PipeWire on card-32: the speaker sink
and microphone source appear with the owner's names, and capture works. The speaker distortion was the
S32_LE fault, fixed by `0712`; `0707` removes the click at start. Playing costs about 64 mA for the
two speaker amplifiers, even with silence, about 7 mA for the codec's headphone stage, and nothing measurable
for the AFE. Not established: headphone switching on the
jack under PipeWire, and pops at capture start.

## Follow-up

- [Gemini audio](../../docs/hardware/gemini-audio.md)
