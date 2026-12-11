# Stage-73 V parity plan

Reference: [Arturia Stage-73 V overview](https://www.arturia.com/products/software-instruments/stage-73-v/overview), inspected 2026-12-08. The page is evidence of the advertised features, not of the engine internals, measured sound, or interactive behavior. Marketing mixes Stage-73 V and V2 naming. Record the exact installed reference version before any comparison.

## What to compare

| Reference feature | Local starting point | First evidence to collect |
| --- | --- | --- |
| Sample-free Stage and Suitcase variants, including earlier Tone and later Bass Boost Stage circuits | Mark I engine and standalone with 16 factory presets, alongside separate research targets | Dry same-MIDI renders by model, with amp, pedals and noise bypassed where supported |
| Pickup distance/alignment, damper duration, mechanical/electrical noise, and editable velocity response | Inspect Mark I parameters and observable ranges before assigning equivalents | Sweep one control at a time, with controls at default, midpoint and extremes |
| Four pedal slots, 13 effects, amp/cabinet and stereo tremolo | Inventory existing effects, routing and persisted controls | Isolated impulse, short notes and chords, then wet/dry, routing and state-recall passes |
| Advanced panel, preset search/filter/favorites and over 50 curated presets | Compare the native standalone and VST3 workflows separately | Record actions, feedback and restored state for equivalent tasks at two window sizes |

Use original graphics, labels where appropriate, preset names and voicings. The goal is the same quality and functional workflow, not reuse of Arturia assets or recordings in the product.

## Reproducible A/B

1. Freeze patch names, reference version, host settings and exact MIDI. Render both at 48 kHz with the same events. Include bass, middle and treble at six velocities, repeated notes at short and long gaps, pedal down/up, polyphonic chords and silence. Keep dry and rig passes separate.
2. Retain raw renders and report latency, onset, pitch, attack peak and crest factor, normalized early harmonic levels, partial decay over time, release attenuation, retrigger behavior and stereo movement. Analyze gain-matched copies for timbre without discarding the raw velocity-to-level curves.
3. Certify perceptual similarity only with level-matched, randomized blind comparisons across the matched patches and performance cases. Set numeric tolerances before tuning, using reference repeatability and a separate holdout set. Public demos may guide taste but cannot substitute for controlled captures, as they mix performances, patches and processing.
4. Verify UI separately through preset discovery, sound loading, velocity editing, rig editing, switching models, resize, keyboard/MIDI use and save/reopen. Record which tasks succeed and where controls and interaction feedback diverge. Verify parameter automation and state compatibility in a Linux VST3 host.
5. Track callback budget at common buffer sizes and polyphony, including worst observed callback and deadline misses. Compare with the current Linux build after each DSP batch.

## Execution order

- Establish the repeatable Mark I stimulus and capture path, then capture the Linux baseline before tuning.
- Improve the dry instrument and playing response first. Use effects and presets after the dry comparisons, not to conceal mismatches.
- Build and test original workflows for the instrument, advanced controls, rig and sound browser. Keep state migration and host recall in the loop.
- Commit and push independently verified increments to main. Defer Windows and macOS workflow changes until the Linux acceptance pass. Verify artifacts and then update download links.

Controlled Arturia renders, exact reference patch settings and interactive reference access are not yet available. A matched export from a licensed reference host is sufficient for the audio comparison. The product page is sufficient to begin feature mapping and baseline instrumentation, but not to claim 1:1 parity or physical accuracy against a particular vintage specimen.

## Linux baseline stimulus v1

Run from the repository root after building the Release preset. Use a new
output directory. The generator writes one shared performance in two formats,
a MIDI file for the DAW and a frame-indexed event list for the native probe.
Record the reference at 120 BPM, 48 kHz, from project time zero, without
normalization, trimming, or changing the MIDI velocity curve in the host.

```sh
capture_dir=$(mktemp -d)/stage73
frames=$(python3 tools/mark_i_stimulus.py "$capture_dir")
build/release/rhodes_mark_i_capture "$capture_dir/events.tsv" "$frames" "$capture_dir/local-di.wav"
```

The local probe uses default Mark I voicing with Direct DI, neutral EQ, and
zeroed drive, damper noise, tremolo depth, chorus, phaser and reverb. It does
not bypass the physical model, pickup, or normal output chain. This is one
local configuration, not proof of matching any Stage or Suitcase specimen.

The first Linux run (GCC 14.2, Release, engine from `cda38be`) produced
2,088,000 frames of stereo 16-bit PCM at 48 kHz, with pre-quantization peak
0.54512. Two renders were byte-identical. The first half-second was silent
and all 18 note windows produced nonzero signal. An out-of-order event list
was rejected without creating a WAV. The recorded SHA-256 values are for
this run and are not portable floating-point golden values.

| File | SHA-256 |
| --- | --- |
| stimulus.mid | cd12785951996ff34cacbcacd3daba8a4235de7978fd5ee4cb5567412d439 |
| events.tsv | 694036e4528f06bd2e123ea57a9e15c4a6d6d5bb014a5b36add01b4900cf3273 |
| local-di.wav | 203ee530df085c821a3f19201324a77df68bb228978eb557efae1b622c30c35d |

At MIDI velocity 120, the peak absolute PCM value in the first 50 ms
was 7618, 6083 and 2151 for MIDI notes 36, 60 and 84 respectively. The
upper-register drop is a concrete comparison target, not by itself evidence of
an error. Check it against controlled reference renders before revoicing it.

For each time-aligned render, write a source-hashed note-envelope report:

```sh
python3 tools/mark_i_analyze.py "$capture_dir/manifest.json" "$capture_dir/local-di.wav" > "$capture_dir/local-di.json"
```

The analyzer requires the exact manifest frame count and stereo 16-bit PCM at
48 kHz. It does not trim, normalize or align recordings. A matched export must
share the same timeline origin. Compare attack peak and its time over 0–50 ms,
held RMS at 50–150 and 550–700 ms, and release RMS at 0–50 and 100–200 ms
after note-off. The channels are pooled by power, without summing waveforms.
The analyzer reports undefined dB ratios as null rather than applying a floor.
These are fixed-window envelope observations, not latency estimates or
spectral comparisons.

For the initial Linux capture, MIDI velocity 120 yielded these observations:

| MIDI note | Attack peak time (ms) | Held late/early (dB) | Late release/late hold (dB) |
| --- | ---: | ---: | ---: |
| 36 | 15.667 | -1.781 | -21.598 |
| 60 | 31.125 | -2.847 | -34.248 |
| 84 | 6.271 | -7.015 | -51.579 |

### Half-pedal continuity

The original Mark I code switched on the Decay adjustment at 10% sustain,
causing a discrete tail-level jump between pedal positions 0.0999 and 0.1001.
The updated model applies the Decay adjustment to the freely vibrating endpoint
and interpolates continuously from the fully damped endpoint. This corrects
an internal playability issue without fitting the pedal curve to Arturia.

A Linux regression reproduced the jump against the prior engine and passed
against the new engine. At both extreme Decay settings it checks less than 2%
change across that small pedal move and increasing tail energy at 0%, 50%,
and 100% pedal. The original baseline MIDI uses binary sustain only and its
render remained byte-identical after the change.

### Standalone keyboard audition

The ALSA MIDI path already forwards intermediate CC64 positions. The Linux
standalone computer keyboard, however, originally applied the current octave
at release, leaving the old note held when the octave changed mid-press.
The X11 standalone now retains each physical key's pressed-note identity,
ignores note autorepeat, and clears its audition inputs on focus loss.

With the native X11/Cairo/ALSA build on Linux, the GUI smoke run passed under
Xvfb. With an injected X11 press, octave change, and release, the original key
highlight stayed active during the octave change and cleared on release. The
CTest also covers overlapping keyboard mappings and release-all behavior.
No physical ALSA device was connected during the test.

### Standalone preset discovery

The native Linux standalone now searches its 16 original presets across
name, category and description. Multiple keywords narrow the results.
The panel supports keyboard selection and mouse load, shows the current
preset, and reports an empty search without changing the active sound.
This is the factory search slice of the standalone browser workflow.

On Xvfb, injected F2 and Browse-button actions opened the panel. Enter on an
empty search left it open, Escape closed it without changing the active rig,
and searching for `dirty twin` and pressing Enter closed it and selected the
Twin cabinet rather than the previous Suitcase setting. The search CTest
covers case folding, multi-term name, category and description matches,
stable preset indices and no results.

The standalone browser also supports locally saved favorites, with a row
star, keyboard toggle, and a favorites-only filter that combines with search.
On Linux/Xvfb, holding the favorite shortcut saved only one toggle. After
restarting with the same temporary XDG config directory, filtering and loading
the saved result selected the expected Twin cabinet. Clicking its star removed
it from the saved list. The Linux persistence test covers missing and malformed
files, replacement, permissions and failed-save cleanup. Favorites are not
synced between machines or exposed in the VST3 editor.

### Standalone resizing

The native Linux standalone now scales its panel and preset browser to the
window, preserving proportions. Rendering and mouse input share the same
transform. In an Xvfb run at 780×500 and 1248×760, a scaled Browse click and
keyword search selected the intended preset at each size. At the smaller
size, clicking and releasing a scaled piano key lit and cleared its highlight.
At the larger size, a click in the space above the panel left the active rig
unchanged. The geometry CTest covers both directions of letterboxing and
round trips between logical and window coordinates.

### Mark I plug-in automation timing

The headless Linux VST3 build uses Steinberg SDK `3cdf9ca` with the
repository's pinned core submodules. The Mark I processor previously took the
last point from each automation queue at the beginning of the block. It now
schedules supplied points at their offsets, before equal-offset note events,
using a fixed-size queue cursor array. It holds values between points and
retains existing instrument smoothing rather than adding a new interpolation
model in this change.

The host-style regression supplies staggered expression and half-pedal
changes in one 512-frame block and again split at those change points. With
the prior processor the renders differed. With the fix both schedules
match the explicitly triggered engine timeline sample for sample, in
32-bit and 64-bit stereo. The fixture also exercises a parameter-only
zero-frame flush. Steinberg's validator passed on the built RhodesMarkI
bundle in this Linux configuration. This checkpoint does not exercise the
VSTGUI editor or a named DAW.

### Native Mark I plug-in editor on Linux

The new loaded-bundle editor test reproduced a crash in the original Mark I
X11 attach path (process exit 139). Its SDK base did not configure VSTGUI with
the host run loop. The Mark I panel now uses the SDK's VST3 editor binding
with a bundled view template, and releases active gestures on close.

The Xvfb fixture loads the actual bundle through the SDK host, verifies
the child window geometry and painted regions, drives a volume gesture
through X11, and observes teardown and reopen of the same public view.
It also closes the reopened editor during a volume gesture and verifies
balanced host edit callbacks and that no native registrations survive.
This is a Linux editor-host regression, not a named-DAW or other-OS result.

The native Mark I VST3 editor now shares the standalone factory search index.
It uses its own in-host panel and sends preset selection through the
controller's usual host edit callbacks. In the loaded X11 test, Enter on an
empty query changed nothing, keyboard search loaded Dirty Twin, and clicking
a filtered row loaded Gospel Warmth. Each load produced one preset edit plus
22 balanced parameter edits. No new host parameters or state fields were
added. Plug-in favorites remain out of scope for this checkpoint.

The Mark I VST3 panel accepts host resize requests in a bounded 13:7 aspect
ratio and scales the VSTGUI view tree for both painting and input. The loaded
X11 host verified actual child geometry, repainted color patches and preset
selection at 780×420 and 1248×672, then returned the editor to 1040×560.
It also checked incorrect aspect-ratio rejection, minimum/maximum constraints,
and that host-driven resize did not request another host resize. These
observations use standard display scaling, not a separate HiDPI qualification.

### Held pitch and harmonic landmarks

Add `--spectrum` to the capture analyzer to inspect the same 100–550 ms
held window in each aligned render. It projects a periodic-Hann-windowed
stereo signal onto candidate frequencies, averaging channel power so
out-of-phase material does not disappear. The expected MIDI frequency
centers a ±75-cent search. The report includes the local fundamental peak
and harmonic projections 2–6 relative to that peak. A boundary candidate,
weak fundamental, or partial below −80 dBFS is reported as null where
applicable. This is a bounded pitch estimate and harmonic fingerprint,
not a blind pitch tracker or a substitute for listening. It does not yet
measure inharmonic bell partials or the first 100 ms of the strike.

On the byte-identified Linux DI baseline, note 36's third harmonic rose
from −31.91 dB relative to the fundamental at velocity 16 to −1.34 dB
at velocity 120. At the louder strike it was −8.60 dB for note 60 and
−32.01 dB for note 84. Estimated fundamentals in those six cases stayed
within 0.6 cents of equal temperament. These are local observations only.
The strong register and velocity contrast is useful to compare with the
same dry Arturia patch and exact MIDI before changing pickup voicing.

### Pitch-bend callback cost

In the Mark I renderer, a held pitch bend used to recompute sine and cosine
for every enabled pitched mode on every substep. The engine now recomputes
those same rotations only when the active key needs a new bend ratio.
Oscillator state is retained, and the mechanical mode remains unbent.
Linux tests verify that reset restores centered rotations and that changing
sample rate invalidates rotations from the previous rate.

The new probe times the engine using a direct stereo
binary64 callback path, not a named DAW. For example, run
`build/release/rhodes_mark_i_performance held 48 128 512`. The three paired
runs used 48 voices, 128-frame blocks at 48 kHz, 512 measured blocks per run,
and one pinned virtual CPU. Results below are medians of the per-run
statistics, in microseconds.

| Pitch-bend scenario | Prior median | Cached median | Prior p99 | Cached p99 |
| --- | ---: | ---: | ---: | ---: |
| Centered | 424.6 | 421.3 | 1017.0 | 979.9 |
| Held | 1143.2 | 422.7 | 3103.3 | 1295.8 |
| Moved once per block | 1143.1 | 428.8 | 2300.7 | 1116.1 |

The stereo fingerprints matched before and after in every case, and the
standard DI WAV remained byte-identical. The [raw paired results](../validation/mark-i-bend-cache-linux-20261208.json)
include each run's maximum and exceeded block budget count. These are
observed cloud timings, not a hard real-time guarantee or a claim about
per-sample wheel automation.

### VST3 velocity response graph

The Mark I editor exposes its existing velocity-shape parameter in a graph
whose forward mapping is shared with the engine. The graph's midpoint is
draggable between the existing Soft Touch and Firm Touch limits. Natural is
linear. This is one adjustable exponent, not a free-form multi-point curve.
It changes internal strike strength, not the incoming MIDI event or a
measured hammer velocity.

The loaded Linux test verifies graph paint and midpoint coloring, a dragged
adjustment, keyboard steps, and balanced edits of the existing parameter.
The standard DI WAV stayed byte-identical when no curve edit was made.
This work also connected the preset overlay to the editor's draw path.
The loaded preset-browser regression now proves that the panel is painted
and cleared, in addition to testing its preset edits through the host.

### Preset and session recall

The loaded Mark I controller previously applied the preset and each control
as it was read. A truncated record therefore returned failure after silently
moving controls, while the processor retained the previous sound. Both
interfaces now validate and normalize a complete v1 record before applying
the settings. Finite legacy values are clipped and discrete values are
canonicalized consistently. The record size, field order, IDs and format
version are unchanged.

The native SDK host fixture reproduces partial updates on the previous
bundle. It checks every shorter length of the 188-byte record, invalid magic
and version, and late NaN and infinity values. It also checks byte-exact
round-trip of a valid record and matching normalized cabinet, vibrato, and
preset values in both interfaces.

### Pedal-lift damper contact

The Mark I already damped released notes when the sustain pedal rose, but
did not add the felt-contact sound if the key had been released under the
pedal. The model now adds a small contact pulse on moving, released tines
during damper closure. The pulse scales with motion, closing travel and the
existing Mechanical control. It leaves held keys alone, does not trigger on
pedal depression or a stationary pedal, and adds no sound when no active
released key is moving. This is a synthetic mechanical cue, not a fit to a
measured Fender or Arturia reference.

The regression isolates the cue by changing the Mechanical control after
key-up. It fails on the prior engine and verifies a smaller pulse for partial
travel and lower Mechanical settings. The baseline DI capture with the
Mechanical control off remained byte-identical.

### Paired A/B report

After exporting the same MIDI on a reference device or plug-in, compare the
two unnormalized WAV files using the shared stimulus manifest:

```sh
python3 tools/mark_i_compare.py "$capture_dir/manifest.json" \
  "$capture_dir/local-di.wav" /path/to/stage73-reference.wav > "$capture_dir/comparison.json"
```

Deltas are candidate minus reference. The report keeps raw attack-level
differences and also removes a single median offset across all comparable
notes to expose note-to-note and velocity differences. It does not apply
separate per-note gains. It reports signed attack-peak timing, held decay,
late release, pitch and harmonic deltas, with counts of missing measurements.
It hashes both audio inputs and the manifest. No resampling, time shift,
threshold for parity, or blind listening verdict is implied.

A same-file control gave zero for every comparable metric. A digitally
half-scaled copy of the local DI baseline recovered the expected −6.02 dB
level offset, with only PCM-quantization residue after subtracting it.
These are controls for the comparison method and not Stage-73 V results.

### VST3 overlapping note releases

Mark I keeps one resonator per physical key. Every valid positive strike
still excites that resonator, even when another input holds the key. The VST3
adapter now tracks MIDI channel and note identity, including overlapping
anonymous note messages, instead of damping the key on the first note-off.
It keeps editor audition ownership separate from MIDI ownership. The damper
does not close until the last owner releases the key, subject to the shared
sustain state. Storage is fixed and it uses the same note tracker as the
research plug-ins.

Before this change the host test differed from the direct-engine oracle
when an editor release or an older note-off damped a newer held strike.
The updated VST3 rendering now matches the explicit physical timeline
sample for sample across multiple host blocks. The fixture includes MIDI
channels sharing a note ID, an unknown note-off, overlapping anonymous
notes and releases shared with editor audition.

### Chorus, phaser and reverb mix changes

Changing a wet mix to zero used to cut the wet signal on the automation
sample. The Mark I now slews those three mix targets with its existing
12 ms control time constant. Once a mix settles at zero, its output is
exact bypass. Initial preset values still start at their exact saved mixes.
The arrangement, effect algorithms and preset state format are unchanged.

A signal-chain regression distinguishes the transition from the prior
abrupt cut. For each effect it checks measurable wet output, controlled
deviation from the still-wet signal over the first 128 samples after bypass,
and exact dry output once the transition settles. The fixed-setting demo WAVs
for 1973 Mark I Suitcase, 70s Funk Phaser and Dyno-My-Piano 80s were
byte-identical before and after on Linux.

The Mark I VST3 rack now also exposes immediate chorus, phaser and reverb
bypass controls. They edit the existing automatable mix IDs, using the
mix transitions above. Each switch remembers its previous wet level in
the controller for re-enabling, and does not add a state field.
The loaded Linux host tests actual on/off paint, restoration after
reopening the editor, the initially dry phaser, preset-specific reset
of the remembered level, and rejection of a host-refused edit.

### Cabinet transitions while playing

The existing Direct DI, Suitcase and Twin choices retain their fixed
voicings. Changing the cabinet while audio is running now crossfades over
12 ms rather than replacing the active filter output mid-note. A second
selection during that fade starts from the currently audible blend.
The stationary path still processes only the selected cabinet, and the
change does not add parameters or change saved state.

The Linux fixture checks the six directed cabinet changes against stable
source and destination renders, and checks retargeting during a transition.
The abrupt-cut check fails with the previous engine. The three fixed-preset
demos and the baseline DI capture remained byte-identical after the change.

### Ardour 8.12 instrument and session smoke test

On Linux, Ardour 8.12 scanned the native Mark I VST3 as one event input,
no audio inputs, and stereo output. Its headless session runner instantiated
the instrument on a MIDI track at 44.1, 48, and 96 kHz. The test sent MIDI note 60 at
velocity 96 and measured both channels at the post-fader meter. After saving
and reopening the session in a separate process, Ardour restored the changed
volume (0.430), Twin cabinet selection, and phaser mix (0.360). Both
channels sounded again at each sample rate. The test checks
for silence before MIDI to avoid accepting unrelated audio on the track.
It also holds a bass note with MIDI CC64 after note-off, then releases the
pedal and checks that the post-fader output falls by more than 20 dB.
This checks audible pedal behavior, not just whether Ardour accepted the
MIDI message. The same test sends All Notes Off (CC123 with its standard
zero data byte) instead of key-up. The prior Mark I VST3 left the note
ringing at about −19 dBFS in Ardour because it treated this MIDI command
as a switch that had to be turned on. The corrected plug-in damps the note
with the pedal up and retains the normal sustain behavior with the pedal
down.

To reproduce, install the native VST3 in Ardour's search path. Scan it in
Ardour, or run the installation's `ardour-vst3-scanner -f` on the bundle
path. Then run both commands with the configured `luasession` runner. Use a new,
nonexistent session directory for the create step.

```sh
ardour_smoke_dir=$(mktemp -d)
for rate in 44100 48000 96000; do
    luasession tools/ardour_mark_i_smoke.lua create "$ardour_smoke_dir/$rate" "$rate" || exit 1
    luasession tools/ardour_mark_i_smoke.lua recall "$ardour_smoke_dir/$rate" "$rate" || exit 1
done
```

This exercises Ardour's real plug-in loading and state path via its dummy
audio backend. It does not verify physical audio devices, Ardour's graphical
editor embedding, or the Arturia reference.

### Standalone sustain controls

The Linux standalone now keeps MIDI CC64, the spacebar, and demo sustain
separate. MIDI channels retain their own CC64 positions. The strongest
active control determines the shared damper position, so releasing one
MIDI channel does not cancel a pedal position still held on another.
Releasing the spacebar or losing window focus no longer cancels an external
pedal, and lifting that pedal no longer cancels keyboard sustain. Ending the
demo clears only its own sustain. The input regression exercises overlapping
sources and partial pedal travel. The native app build and all seven Mark I
tests passed on Linux. A physical pedal was not used for this test.

The standalone also tracks which MIDI channels, audition keys, mouse, and
demo hold each tine. Releasing one source no longer damps a note still held
by another. All Notes Off releases only the sending MIDI channel. The
regression checks the engine's held-key state for a shared note, an unrelated
note on the released channel, demo cleanup, and zero-velocity note-off.
All seven native Mark I tests passed on Linux.

### Standalone mouse audition

Dragging across the keybed now plays successive keys without having to click
each one. The old key releases when the pointer leaves it, motion within a
key does not retrigger it, and leaving the keybed releases the note without
ending the drag. Re-entering can play again until mouse-up or focus loss.
The automated input regression checks the event sequence. A native Linux
Xvfb run verified by sampling the rendered pixels that the held highlight
moved to the next key, cleared on exit, returned on re-entry, and cleared on
mouse-up. All seven native Mark I tests passed.

The VST3 editor uses the same drag gesture as the standalone. The prior
plug-in kept the last note held when the pointer left the keybed. The
loaded Linux X11 host test now checks the highlight on press, across two
keys, outside the keybed, on re-entry, and after button release. This
checks the editor's interaction and paint, not a DAW audio capture.
All nine targeted native VST3 checks and all seven native Mark I tests passed.

The standalone and VST3 now share the 73-key hit map and mouse velocity
curve. The regression visits every key and checks that the white key below
each short black key can still be played. Positions outside the keybed are
silent, and the same relative pointer depth produces the same velocity
in both versions.

### Standalone touch response

The standalone Touch panel exposes the same strike-response curve as the
VST3. It offers Soft, Natural, and Firm anchors, continuous graph dragging,
arrow-key adjustment, and Home to reset. The keyboard stays playable
while the panel is open so the curve can be auditioned immediately.
A native X11 run verified the painted graph after selecting Soft, dragging
to two response levels, resetting with Home, playing a note, and closing
the panel with Escape. All seven native Mark I tests passed on Linux.

### Standalone effect bypass

The standalone rack now has chorus, phaser, and reverb switches beside the
existing mix knobs. Bypass sets the smoothed mix to zero. Re-enabling restores
the previous wet level, or uses the preset mix or an audition level when no
previous wet level exists. Loading a preset clears the standalone's prior
mix memory. The standalone and VST3 share the same toggle rule. A native
X11 smoke test verified on/off paint for all three switches, including the
initially dry phaser. The seven native Mark I tests and nine targeted VST3
tests passed, including the VST3 wet level restore and rejected edit checks.

The standalone stereo meters moved off the Browse button onto the rail.
They display peaks on a −60 to 0 dBFS scale, with immediate attack and
24 dB per second falloff so short notes remain visible between repaints.
The regression checks the scale and falloff across block boundaries.
A native X11 smoke test verified that both meters respond to a note,
return to silence, and no longer cover the Browse control. All seven
native Mark I checks passed.

The standalone demo button now toggles between Play Demo and Stop Demo.
Stopping releases only the demo's held notes and pedal, and the next play
starts the phrase from the beginning. A native Linux X11 smoke test
verified the demo's first note on start and restart, its release on stop,
and preservation of a simultaneously held computer-keyboard note. All
seven native Mark I checks passed.

The standalone now renders a sustain lamp driven by the combined pedal
position and a vibrato lamp driven by the engine's modulation phase.
A native X11 smoke test checked sustain lamp changes from the spacebar
and demo, plus the vibrato pulse and its dark state after bypass. External
pedal hardware was not used. All seven native Mark I checks passed.

### Linux regression checkpoint

At source `34b233433f1e`, the standard Linux Release build passed all 214
CTest checks and the headless Steinberg SDK build passed all 546 CTest
checks. The Python unittest suite ran 1,089 checks with no failures and
three skips. These counts are per configuration, not additive coverage.
Project-state validation and its generated-state drift check also passed.

The current native VST3 passed Ardour's audio and recall assertions, but
one invocation aborted after printing its result during runner teardown.
With an explicit session close and dummy-engine stop before the runner
destroys Lua, all six create/recall invocations returned zero at 44.1, 48,
and 96 kHz on Linux. This records the observed rerun, not proof the
upstream runner cannot fail intermittently. Neither suite establishes
Arturia sound parity or macOS/Windows readiness.

### Linux engine block-budget sweep

The direct-engine probe now accepts an explicit sample rate. The Linux
Release sweep ran 87 pinned single-vCPU measurements on a Xeon Platinum
8573C with GCC 14.2. Each case measured 512 blocks in each of three repeats.
It covered 12, 48, and 73 active voices, 64/128/256 frames, and 44.1/48/96
kHz, with moving pitch bend. Centered and held bend were also sampled at
48 voices and 48 kHz. All repeat fingerprints matched within their case,
and the explicit 48 kHz path matched the default.

Selected moving-bend results show median-of-run p99, worst observed block,
and total budget exceedances across the three repeats.

| Rate | Voices | Frames | Budget µs | p99 µs | Worst µs | Over budget / 1,536 |
| ---: | ---: | ---: | ---: | ---: | ---: | ---: |
| 48 kHz | 12 | 64 | 1,333 | 184 | 2,437 | 1 |
| 48 kHz | 48 | 128 | 2,667 | 1,256 | 4,179 | 3 |
| 48 kHz | 73 | 64 | 1,333 | 1,079 | 4,823 | 15 |
| 96 kHz | 73 | 64 | 667 | 709 | 3,428 | 44 |
| 96 kHz | 73 | 128 | 1,333 | 1,774 | 6,992 | 30 |
| 96 kHz | 73 | 256 | 2,667 | 3,040 | 67,722 | 29 |

This is elapsed wall time around direct binary64 rendering, not a count of
DAW dropouts or isolation of DSP time from cloud scheduling. Dense 96 kHz
playback is not accepted as reliably inside budget on this evidence.
The [raw runs](../validation/mark-i-linux-render-budget-20261208.json)
retain the tail results and fingerprints. Reproduce a point with
`rhodes_mark_i_performance moving 73 64 512 96000`.

### Live modal coefficient cache

Mark I now reuses each key's damping and pickup coefficients until the
corresponding controls change. The cache keeps the original arithmetic
order and does not change the 2× oversampling, oscillator state, or pickup
model. A new `controls` probe moves Bark, Bell, Decay, and sustain, and
alternates releasing and retriggering the chord.

The [paired Linux runs](../validation/mark-i-coefficient-cache-linux-20261208.json)
used one pinned virtual CPU and five alternated pairs per case, with 1,024
measured blocks per run. All 30 paired stereo fingerprints matched at
binary64 precision. The median dense 64-frame run at 96 kHz improved from
290.0 to 230.0 µs with moving pitch bend. The median per-run p99 moved from
679.8 to 614.0 µs against a 666.7 µs budget, and exceedances dropped from
65 to 29 of 5,120 blocks. The live-control scenario at the same rate and
size improved from 330.0 to 267.2 µs at the median. Its p99 was still above
budget, at 800.7 µs. Cloud scheduling is part of these wall-clock readings,
and the worst block did not improve in every case.

The three standalone demos (1973 Mark I Suitcase, 70s Funk Phaser,
Dyno-My-Piano 80s) also matched byte for byte. All 216 standard CTest
checks passed when run serially, and all nine targeted native VST3 checks
passed. The standard engine's wall-clock assertion had exceeded its
threshold during a parallel pass that overlapped a WAV comparison.

### Held-key specialization experiment

A candidate kernel omitted the energy estimate used only to sleep released
voices. All 20 paired fingerprints remained exact, but the specialization
did not improve the dense case consistently. At 96 kHz with 73 held keys
and 64 frames, the median moved from 230.1 to 239.5 µs and the median
per-run p99 from 550.3 to 589.1 µs. The live-controls case showed a slightly
lower median but a worse p99. The candidate was not merged. The
[paired observations](../validation/mark-i-held-kernel-experiment-linux-20261208.json)
preserve the block-budget counts without attributing cloud scheduling
outliers to the kernel. A retained regression confirms a quiet held key
remains active and can sleep after release.

### Linux thread CPU timing

The probe now reports Linux thread CPU time alongside the existing wall
clock. The CPU clock encloses the wall interval and includes its two clock
reads, so the counters need not partition exactly near the deadline. It
shows time charged to the render thread by Linux, not hardware-cycle
attribution. The probe is outside the actual audio callback.

Five pinned repeats per case measured 2,048 blocks each. At 96 kHz with
73 voices, 64-frame blocks, and moving pitch bend, the medians of the
per-run wall and CPU p99s were 597 and 594 µs. With live controls and
retriggering, those rose to 1,219 and 1,204 µs against the 667 µs budget.
Only two of that case's 527 wall-clock overruns had an under-budget CPU
measurement. Ordinary time descheduled by Linux did not explain most
observed overruns. This does not isolate virtualization or hardware stalls.
The repeatable live-control workload is the useful next profiling target.

The [raw runs](../validation/mark-i-thread-cpu-linux-20261208.json)
include both sets of timings and the wall-only count. The three benchmark
smoke tests passed, and all four instrumented scenarios retained their
uninstrumented audio fingerprints in the fixed-input check.

The live-controls probe now separates retrigger, held, release, and
pedal-tail blocks. In the 73-voice, 96 kHz, 64-frame case, retriggers were
most likely to exceed the CPU budget (23 of 640, or 3.6%). Held blocks
contributed the largest count (75 of 4,480, or 1.7%). The median per-run
thread CPU medians were 438 µs for retriggers, 275 µs for held blocks,
244 µs for release, and 244 µs for the pedal tail. At 128 frames,
retrigger p99 was still above budget (1,651 µs against 1,333 µs), while
the other phase p99s were below budget in the median of the five repeats.

Each phase includes the scheduled control changes and audio rendering.
The data suggest looking first at the cost of repeatedly striking a full
chord, but also retaining a separate check for held-block tail latency.
The [raw phase timings](../validation/mark-i-control-phases-linux-20261208.json)
include counts and wall/CPU p99 by phase. Phase counts and exceedances
sum to their run totals, and the 64-frame fingerprints match the previous
probe. All three benchmark smoke tests passed.

### Hammer sine reuse experiment

A bounded candidate reused exact `sin(phase)` values across simultaneous
strikes. All 25 paired fingerprints matched. With five repeating strike
velocities at 96 kHz, the 64-frame retrigger median improved from 449.4 to
405.4 µs. The new `controls_spread` workload gives each of the 73 notes a
different velocity, covering a weaker case for phase reuse. There the
64-frame median was effectively unchanged (444.3 to 443.1 µs), and at
128 frames it rose from 893.7 to 921.9 µs. The candidate was not merged.
The [paired observations](../validation/mark-i-hammer-cache-experiment-linux-20261208.json)
preserve both workloads. The distinct-velocity probe and its smoke test
remain available for future optimization checks.

### Rotating the hammer pulse

The hammer now initializes sine and cosine at note-on and advances them
with a two-value rotation during the short contact pulse. It keeps the
original accumulated phase for the cutoff at pi. This replaces repeated
trigonometry without changing the hammer force equation, contact duration,
or oscillator state on retrigger.

In five paired pinned Linux runs per case, at 96 kHz and 73 voices,
the distinct-velocity retrigger CPU median fell from 446.1 to 304.3 µs at
64 frames, and from 895.5 to 610.8 µs at 128 frames. In the 128-frame case
the median per-run retrigger p99 fell from 1,662.8 to 985.6 µs. Some
retrigger blocks still exceeded budget. The repeating-velocity schedule
also improved. These measurements are of the direct engine, not DAW
dropout counts.

The [raw timing and sample comparisons](../validation/mark-i-hammer-rotation-linux-20261208.json)
include 15 binary64 before/after renders. They span 32, 44.1, 48, 96, and
192 kHz across three presets with 73 varied velocities, repeated chord
strikes, damper release, and moving bend and hardness. The worst absolute
sample delta was `3.995e-12` full scale. The new regression compares
selected attack, retrigger, and release samples at the two supported rate
endpoints to the prior direct-sine engine within `1e-9`. All 217 standard
Linux CTest checks passed.
The 16-bit WAV demo exports for those three presets were byte-identical,
and nine targeted Linux VST3 checks passed, including the SDK validator.

### Rotating the damper contact cue

The key-up and pedal-closing damper cue now advances a sine/cosine pair
using coefficients prepared once at the engine sample rate. Envelope decay
and phase-reset rules stay the same. The new `damper` benchmark sends
individual note-offs with the pedal up, so it exercises the release cue
rather than only clearing held flags.

In the five paired 96 kHz, 73-voice runs, median thread CPU time for
64-frame damper tails fell from 279.7 to 226.9 µs. At 128 frames it fell
from 609.6 to 467.9 µs. The 128-frame p99 worsened despite fewer over-budget
tail blocks, so the median improvement does not establish worst-case
readiness. The [raw comparisons](../validation/mark-i-damper-rotation-linux-20261208.json)
include both the pedal-up and live half-pedal cases.

The largest absolute difference across 15 binary64 renders at 32–192 kHz
was `4.096e-12` full scale. The comparison alternated individual key-up
with the pedal up and pedal-held release, followed by two steps of pedal
closing. The regression adds a pre-change direct-sine reference for key-up
and stepped pedal release at 96 kHz.
All 218 standard and nine targeted VST3 Linux checks passed.

### Effects timing and reverb feedback cache

Impulse checks now verify the first stereo chorus and reverb taps at
32, 44.1, 48, 96, and 192 kHz. The chorus remains near 7.53 and 13 ms.
The reverb return starts at the rate-scaled 1,087th and 1,283rd samples
of the 48 kHz design. The test changes reverb decay before the first
return and checks its gain against the original FDN equation.

The engine now caches the eight feedback gains until reverb decay or
the sample rate changes. It retains the existing delay lengths, damping,
and gain formula. In five pinned Linux pairs per case, a one-voice 48 kHz
64-frame block fell from 20.0 to 14.0 µs median CPU time. The 12-voice
128-frame case fell from 103.9 to 89.6 µs. The 73-voice 96 kHz case
improved at the median but not at p99. All paired benchmark fingerprints
matched. A separate 500,000-stereo-frame binary64 comparison with
automated reverb decay and bypass was byte-identical across the five
rates. See the [raw measurements](../validation/mark-i-fdn-gain-cache-linux-20261208.json).
All 218 standard and nine targeted native VST3 checks passed on Linux.

### Shared Linux preset favorites

Both the standalone and VST3 preset browsers now offer a star column,
F3 to toggle a favorite, and a Favorites filter (F4). On Linux they share
the existing XDG factory-preset favorites file, without changing the
instrument or DAW session state. Reopening a browser rereads it. An editor
that cannot save keeps its choices locally and reports the failure.
Persistence on other operating systems has not been implemented or tested.

The loaded Linux VST3 editor test reads a seeded standalone-format file,
filters and loads the correct preset, adds a new star without loading
it, and verifies the saved row after closing and reopening the editor.
The standalone GUI also preserved a favorite written externally after
launch. Five standalone checks and nine targeted VST3 checks passed.

Both preset browsers now show the selected factory preset's description
and its configured cabinet, vibrato mode, and enabled effects before
loading. Arrow keys change the preview in either browser, and pointer
motion also highlights a row in the standalone. Previewing does not
change the sound or write plug-in parameters. A Linux native VST3 test
verified the preview card, keyboard navigation without a host edit, and
the existing load/favorites workflow. The standalone X11 smoke verified
pointer selection and explicit load. Five standalone and nine targeted
VST3 checks passed.

The browsers also offer a style menu that composes with text search and
favorites. Click All styles or press F5 to open it. Choose a style with
the mouse or arrow keys and Enter, then load a preset separately. The
categories come from the factory bank, are sorted, and match exactly.
A Linux VST3 host test verified that choosing Ballad leaves the host
preset unchanged and that loading the filtered row selects factory
slot 3. The standalone X11 test verified the same result using mouse
selection for the filter. Five standalone and nine targeted VST3 checks
passed.

Ctrl-clicking a rotary knob now restores that control's value from the
loaded factory preset in both editors, leaving other edits intact. The
VST3 applies it as one balanced host gesture and rolls back the displayed
value if the host rejects the change. The native Linux test verified
both outcomes with an independently edited Bark control. The standalone
X11 test verified that the Volume knob returned to its original paint
after a drag while Bark stayed at its edited position. Five standalone
and nine targeted VST3 checks passed.

Shift-drag now gives the rotary knobs one fifth of their normal
sensitivity in both editors. Pressing or releasing Shift mid-gesture
anchors the next segment to the last value instead of rescaling previous
motion. A loaded VST3 test verified coarse, fine, and coarse movement
within one balanced host edit. The standalone X11 test compared the
rendered knob after equivalent coarse and fine moves. Five standalone
and nine targeted native VST3 tests passed.

### Standalone user sound slot

The Linux standalone now offers one persistent user sound. Save User
(Ctrl+S) writes all 22 instrument controls and the factory base. Load User
(Ctrl+O) applies the sound without restarting the engine or replacing the
factory bank. Saving again replaces the slot. Loading is explicit, and
missing or invalid files leave the current sound unchanged. The file is
`user-sound-v1` beside the existing XDG favorites, with private temporary
file permissions and atomic replacement. The factory base still defines
the Ctrl-click knob reset target.

The Linux X11 smoke test restored an edited knob after restarting the
app and verified that a malformed file left it unchanged. The storage
test covers binary64 round-trip, invalid discrete values, truncation,
nonfinite values, and oversized input. All five standalone checks and the
VST3 browser/validator checks passed. This checkpoint adds the user slot
to the standalone only, not to the VST3 browser.

### VST3 preset and control ordering

When a host supplies a preset change and an individual knob value at the
same sample, Mark I now loads the factory base first and applies the
knob override second. Previously, the host's parameter-queue order
could let the preset erase an explicit value. The same rule applies to
zero-frame parameter flushes. The regression supplies both queue orders
and both split and joined buffers, then compares the binary32 and
binary64 output to an independent timeline. All nine targeted Linux VST3
checks passed. This prepares the processor for portable user sounds, but
does not yet add user-slot controls to the VST3 editor.

### Shared Linux user sound

The VST3 editor now has Save User and Load User buttons for the same
single slot as the Linux standalone. Save reads the current editor
controls and does not emit host edits. Load publishes the factory base
and all 22 settings through the existing parameters. It requests a
grouped host edit when supported, so the preset base and overrides can
land at the same timestamp. The plug-in restores its prior display on
a refused edit and attempts to send compensating old values if the host
has already accepted some changes. This is not a guarantee that every
host can atomically roll back rejected automation.

The loaded Linux VST3 editor test verified a standalone-compatible
file, all parameter values, group balancing, refusal before any
accepted edit, compensation after partial refusal, and a saved file
that includes an edited knob. All nine targeted VST3 checks passed.
The test uses a controlled SDK host, not every named DAW.

Ardour 8.12 on Debian Linux also passed a graphical session-recall
check at 48 kHz with the None (Dummy) backend. In a fresh Ardour profile,
Load User in the native VST3 editor showed Dirty Twin Amp with the
fixture's overrides (including 37% volume, 63% bark, Suitcase cabinet,
and vibrato off). Ardour's saved session contained the factory base
and all 22 normalized overrides, each within 0.000001 of the fixture.
After quitting Ardour and moving the shared user slot out of its config
directory, reopening the session and editor reproduced the same base
and visible overrides. This verifies Ardour session persistence
independently of the slot file. It is not a hardware audio or reference
listening comparison.

Factory preset navigation and browser selection now use the same
guarded host edit as user sounds. A rejected preset edit restores the
prior controller values instead of showing a preset the host did not
accept. The native browser regression checks a refused Next click
after editing the current sound, including balanced host gestures and
preserved factory base and volume. All nine targeted Linux VST3 checks
passed, including the SDK validator and the loaded native editor.

### Linux A/B baseline refresh

The Linux capture rebuilt from `7e86aa9` produced two byte-identical
43.5-second DI renders. The generated MIDI and manifest also matched
the reference handoff kit byte for byte. The WAV retained the original
baseline SHA-256 listed above. The comparison between the two renders
reported zero for every comparable metric, with unmeasurable late
releases and upper harmonics still excluded. No Arturia WAV was used.

### Retrigger and sustain comparison

Add `--performance` to `tools/mark_i_compare.py` to compare the existing
v1 stimulus tail. This adds raw stereo RMS and candidate-minus-reference
dB for the first and second attacks at 25 ms and 250 ms retrigger gaps,
and for the chord before key-up, after key-up under sustain, and after
pedal-up. It does not modify the MIDI or interpret the raw comparison
as a pass threshold. The second attack includes any residual sound
from the first strike.

The two Linux control renders returned seven zero deltas. In the local
DI candidate, the chord RMS was 0.126981 while held, 0.098014 after
key-up under sustain, and 0.001615 after pedal-up. These characterize
the candidate only. Eleven focused Python tests passed, including
window boundaries and out-of-phase stereo power.

Pass `--diagnostics` to either capture analysis or comparison to report
the absolute PCM peak, count of frames touching either PCM rail,
pre-roll peak before the first MIDI onset, and whether the entire file
is digitally silent. Rail hits warrant checking export gain but are
not proof of clipping or normalization. A nonzero pre-roll may be
instrument noise and is not proof of misalignment. Neither tool
modifies the audio. The Linux DI control showed a peak of 17862 counts,
zero rail hits, and zero peak across the initial 24000 frames.

### Reference-host availability

Arturia's [product overview](https://www.arturia.com/products/software-instruments/stage-73-v/overview)
lists Windows and macOS compatibility, and its
[Stage-73 V demo page](https://www.arturia.com/demo/stage-73-v)
states a 20-minute demo limit. No vendor-supported Linux instrument
was identified. The reference workflow therefore calls for an
authorized macOS or Windows host to supply the WAV and patch details.
A reference-only render does not change the Linux-first requirement
for testing or packaging this repository. Demo export capability and
its equivalence to a licensed export have not been tested.

### Linux regression checkpoint

At `ccc727b`, the native Linux Release configuration built all
targets and passed all 597 configured CTest tests. That includes the
Mark I engine, standalone headless smoke, loadable VST3, SDK validator,
native editor interactions, and performance smoke tests. The Mark I
bundle also passed a separate SDK module metadata check.
Python discovery ran 1,092 cases with 1,089 passes and three skips.
No legacy bundle root was configured for this run.

This is a local regression checkpoint, not a distributable qualification.
The existing pre-alpha packager enumerates the three research bundles
and does not include `RhodesMarkI.vst3`. Its download links are not
Mark I delivery evidence. No cross-platform workflows, published
downloads, or reference parity claims were changed.

### Opt-in Linux package with RhodesMarkI

With all four native editor bundles built, create a local development
archive with the existing packager in opt-in mode:

```sh
python3 tools/package_prealpha.py --include-mark-i \
  --bundle-root build/vst3-native/VST3/Release \
  --output-dir build/mark-i-package --name rhodes-linux-mark-i
```

The default package remains unchanged. Mark I's processor/controller
IDs, editor resource, pinned notices and native architecture are
validated before archive publication. The local Linux archive passed
the sidecar checksum check. The extracted Mark I bundle passed SDK
metadata validation, host state recall, and the native preset browser
test. All 45 packaging unit tests passed. These checks used the local
Linux runtime libraries and do not qualify a different distribution
or any macOS or Windows package.

The local x86_64 ELF audit found directly required symbols through
GLIBC_2.38, GLIBCXX_3.4.32 and CXXABI_1.3.15, plus dynamic XCB,
xkbcommon, GLib, Cairo, Pango, Fontconfig and Expat dependencies.
Those symbol versions describe this build, not a tested distribution
support matrix. The Linux Mark I target now omits the absolute
build-time library search path so the plug-in uses the host's runtime
library search. A rebuilt module had neither RPATH nor RUNPATH and
passed its metadata check and all nine focused Linux VST3 tests
with the workspace's runtime libraries available. This change does
not alter the three research targets.

Scroll vertically over a Mark I knob to adjust it by two percentage
points per wheel notch, or hold Shift for a 0.2-point step. Both
Linux editors use the same normalized steps. The native VST3 test
checked coarse and fine wheel edits and balanced host gestures.
In the standalone, the same two steps moved the default volume
from 0.80 to 0.818, as read back from the saved user sound.

### Refreshed Linux development archive

Clean source `83a3e5b` passed 597/597 native Release CTest checks.
Python discovery recorded 1,090 passes and three skips. The opt-in
x86_64 four-bundle archive had 85 payload entries and SHA-256
`a036716c928225db1f90a421fe09ef6b094aa6ba1205d9f8dd64620fa90c3cf7`.
Ardour 8.12 scanned the extracted Mark I VST3 and passed the
48 kHz Dummy-backend create and recall smoke checks in separate
processes. Three controls persisted, stereo output was present,
and lifting the pedal reduced the measured meter level in both
runs. The dummy backend logged an unrelated MMC-to-click port type
warning. This is a local host and archive check, not a physical
audio-device test, published release, or Arturia comparison.

### High-polyphony timing checkpoint

The Linux Release engine at `0d758dd` ran on a cloud Xeon Platinum
8573C with GCC 14.2. Each row represents three sequential runs of
2,048 blocks, skipping the first eight in each run. The engine was
driven with 73 keys. These figures exclude audio hardware and plug-in
host scheduling. Audio fingerprints repeated within each row.

| Rate / frames | Scenario | Budget (µs) | Wall p99 range (µs) | Wall / thread-CPU deadline misses |
| --- | --- | ---: | ---: | ---: |
| 48 kHz / 64 | Moving | 1,333 | 505–781 | 12 / 12 |
| 48 kHz / 64 | Live controls | 1,333 | 465–562 | 2 / 2 |
| 48 kHz / 64 | Damper | 1,333 | 585–611 | 5 / 5 |
| 96 kHz / 64 | Moving | 667 | 549–559 | 26 / 26 |
| 96 kHz / 64 | Live controls | 667 | 555–573 | 32 / 32 |
| 96 kHz / 64 | Damper | 667 | 582–594 | 36 / 35 |
| 96 kHz / 128 | Damper | 1,333 | 958–1,151 | 31 / 31 |
| 96 kHz / 256 | Damper | 2,667 | 1,956–3,097 | 53 / 53 |

The 96 kHz / 64 damper case left only about 11% wall-clock headroom
at the worst observed p99. Its 35 thread-CPU overruns show that
wall-clock-only descheduling does not explain all misses. The larger
blocks did not eliminate misses either. These observations make
full-polyphony 96 kHz processing a profiling target, not a qualified
real-time guarantee.

An instrumented GCC 14.2 Release-equivalent profiling build attributed
about 86% of sampled self time to `evaluate_pickup_substep` in the
73-key, 96 kHz damper workload. Effects processing accounted for
about 2%. These are gprof hotspot observations, not deadline timings.

A scratch-only experiment moved hammer injection out of the steady
modal loop, while retaining the same per-mode arithmetic. Five
alternating, uninstrumented 4,096-block runs per build produced one
identical audio fingerprint. The median of the thread-CPU medians
moved from 234.10 to 231.79 µs, but p99 results overlapped widely
and improved in only two of five pairs. The candidate was not
retained. The evidence points to the per-key modal/pickup kernel
for further profiling, not to simplifying the effects rack.

A second scratch-only experiment asked GCC to unroll all six modes
in the pickup loop. The baseline and candidate used the same GCC
14.2 flags, with alternating order across five pairs per sample
rate for the 73-key damper workload. Fingerprints matched at each
rate. Unrolling increased the median thread-CPU block time in
all ten pairs. Median CPU time across runs moved from 227.01 to
230.95 µs at 48 kHz and from 230.47 to 232.49 µs at 96 kHz.
The candidate had fewer aggregate overruns, but p99 varied widely
between pairs and did not improve consistently at either rate.
The loop hint was not retained.

Separating four rarely used coefficients from each oscillator's
per-sample state was also tested in a scratch build. That layout
preserved fingerprints and looked better in an initial 96 kHz
damper-only run, so it was rechecked with both builds pinned to
the same logical CPU and alternating order. Across five pairs per
scenario, median thread-CPU time moved from 221.96 to 223.29 µs
for moving, 223.51 to 225.70 µs for live controls, and 231.35 to
230.58 µs for damper. The damper p99 worsened in that repeat.
The layout was not retained. The measurement spread calls for
paired results across multiple workloads before claiming better
deadline headroom.

An explicit x86 SSE2 prototype packed displacement and velocity
into two lanes per oscillator and kept the scalar pickup reduction.
At 96 kHz, 73 keys and 64 frames, five alternating pinned pairs
per scenario had identical fingerprints. Median thread-CPU block
time increased from about 222 to 292 µs for moving, 230 to 289 µs
for live controls, and 231 to 291 µs for damper. This particular
per-oscillator vector implementation was rejected. A future
vector design would need to keep batches of independent modes or
keys packed through enough work to justify rearranging the data.

### Batched modal rotation

The retained pickup optimization stores each voice's oscillator fields
in contiguous arrays and rotates the independent modes before the
ordered scalar pickup sum. GCC reported 16-byte vectorization of the
rotation loop. No platform-specific intrinsics, approximation, or
change to the reduction order were needed.

Five alternating pinned pairs per workload at 96 kHz, 73 keys and
64 frames gave median thread-CPU block times of 211.04 to 168.24 µs
for moving, 221.11 to 176.66 µs for live controls, and 230.22 to
183.95 µs for damper. Audio fingerprints matched within each workload.
P99 and deadline misses were mixed, so the result establishes lower
typical work, not a worst-case deadline guarantee. On the native
Linux Release build, all 16 standalone preset demo WAVs matched
byte for byte and all 597 configured CTest tests passed.

A GCC 14.2 cross-check at `9046333` matched the old modal loop and
the new loop with and without `-fno-tree-vectorize` in all fifteen
cases. The matrix used moving, live-control and damper workloads
with 73 keys and 64-frame blocks at 32, 44.1, 48, 96 and 192 kHz,
comparing fingerprints over each complete measured run after
warmup. This verifies same-machine sample equivalence without
auto-vectorization, not a separate compiler or architecture.

An extended damper repeat at 96 kHz and 64 frames alternated four
8,192-block pairs on each of two logical CPUs. All sixteen runs
had the same audio fingerprint. The median of the thread-CPU
block medians fell from 231.63 to 185.44 µs on CPU 2 and from
229.54 to 182.97 µs on CPU 3. Against the 666.67 µs deadline,
thread-CPU misses fell from 1,784 to 827 on CPU 2 but rose from
222 to 236 on CPU 3, out of 32,736 measured blocks for each build
on each CPU. The repeat confirms the typical cost reduction but
does not isolate or eliminate long outliers. Logical CPU affinity
does not isolate the underlying cloud hardware from other load.

The Linux standalone sustain lamp now sits inside a clickable latch.
Click Sustain once to hold the pedal while playing the mouse keybed
and again to release its contribution. Space remains momentary.
MIDI, demo and keyboard sustain remain independent of the mouse
latch. The native X11 check observed the latch and pedal lamp stay
on after a Space press and release, then turn off on a second click.
Six focused standalone/engine tests passed.

The Mark I VST3 now offers a transient Sustain latch for editor
audition. The editor latch and DAW pedal contribute independently,
with the higher sustain amount taking effect. The latch is not in
preset or automation state and closing the editor clears its
contribution. Native Linux tests obtained a different release tail
with the latch held and the ordinary release when closing a latched
editor. A processor-render comparison also confirmed that turning
off the editor latch with the DAW pedal down did not change the
audio. All nine focused VST3 checks passed.

Ardour 8.12 also loaded the `850ffef` editor at 48 kHz using the
Dummy backend. With Direct DI and chorus, phaser and reverb off,
a mouse-key strike left more level on Ardour's master meter at the
same post-release capture delay when Sustain was latched. Turning
Sustain off dimmed the button and lowered the observed meter
level. This is a named-host graphical smoke check of the editor
message path, not a measured audio envelope. Exact release-tail
comparisons remain covered by the native SDK host test.

In the VST3 panel, click a knob to give it keyboard focus. Up and
Down adjust it, Shift makes the step finer, Home restores its
factory value, and Tab or Shift-Tab moves to the next or previous
knob. Escape clears knob focus. The focused bezel is amber, and
letter keys are not captured by knob focus. The native Linux
editor regression covered normal and fine steps, Tab to the next
knob, and Escape returning control. All nine focused VST3 checks
passed.

The Linux standalone now uses the same click-to-focus knob shortcuts.
Esc clears knob focus before it acts as the ordinary quit shortcut.
A native X11 check used Up, Shift-Down and Tab to change Volume
and Bark, then saved and checked both values. It also observed a
QWERTY key highlight while the knob had focus. All six focused
standalone/engine tests passed.

The local x86_64 archive was refreshed from clean source `521c3b6`
after the batched engine, sustain latch and knob navigation changes.
All 597 configured native Linux tests passed. The archive checksum
was `173b56924b404bb098e05c5911bde40bd42c4f90f1467c5d48fc14ff14d2e7b9`.
The extracted Mark I VST3 passed SDK metadata validation, state
recall, and the native X11 editor test including audible latch
behavior and keyboard knob controls. No published links were changed.

### Four shared user sound slots

The Linux standalone and VST3 now share four numbered user slots.
Select a number, then Save User or Load User. Selecting a slot by
itself does not alter the sound. Slot 1 keeps the original
`user-sound-v1` filename, so older saves need no migration.
Standalone Ctrl-S and Ctrl-O use the selected slot. Saving replaces
only that slot. Empty or invalid files do not change the sound.

The native VST3 browser regression saved a second sound, then
recalled both slots with their original distinct volumes. The
standalone X11 check independently saved distinct settings in
both files. All 14 focused standalone and VST3 checks passed.

A Linux round trip at `3d81514` loaded slot 2, written by the
standalone, in Ardour 8.12's native Mark I VST3 editor. The saved
Ardour session contained the same factory base and all 22 values
within 0.000001 of the slot file. An edit in Ardour changed volume
from 82% to 84% and saved back to slot 2. The standalone then
loaded that edited sound and saved it byte for byte into slot 3
using the same isolated configuration directory.

A small corner marker now identifies each slot with a saved file.
Markers refresh on editor open, slot selection, save and load, not
on the audio thread or during repaint. The marker indicates that a
file exists, not that its contents are valid. The native VST3 test
checks the empty, occupied-selected and occupied-unselected states.
All 14 focused Linux checks passed.

### Public demo guidance

The [Arturia product overview](https://www.arturia.com/products/software-instruments/stage-73-v/overview)
labels both Classic B (Stage) and Classic B (Suitcase), then lists
separate Suitcase amp, tremolo, phaser and chorus examples. Those
labels suggest collecting a dry Stage/Suitcase pair first and
isolating powered cabinet and modulation in later passes if
matching settings are available. They do not establish that the
public clips share MIDI, velocity, output gain or a dry signal
path. The same page describes parameter automation in Natural
Aggressive Tone and external instruments or effects in Rhoderies.
Do not use either performance as a tuning target for the raw
model. This review checked the published descriptions only and
did not compare the clip audio.

### Factory preset captures

The Linux probe accepts `--preset INDEX` (0–15) after the output
path to render the factory rig. Add `--dry` after the index to keep
that preset's voicing, output level and velocity curve while
selecting Direct DI, neutralizing EQ and disabling drive, mechanical
noise, vibrato, chorus, phaser and reverb. Without an index, the
original diagnostic DI run is unchanged and retained its WAV hash.

On the full v1 timeline, the Suitcase preset and Dirty Twin Amp
each produced distinct original-rig and dry WAVs. These are local
candidate settings, not models or patch equivalences certified
against Arturia. The new capture test passed and verified that
an out-of-range preset writes no WAV.

### Blinded listening copies

Run `python3 tools/mark_i_listening_pair.py MANIFEST CANDIDATE.wav REFERENCE.wav NEW_DIRECTORY`
to prepare anonymous A/B files. Share only the `listener` folder
until impressions are recorded. The separate answer key records
the roles, raw input hashes and gains. A single global attenuation
matches pooled 50–150 ms held-note RMS. There is no per-note gain,
alignment, trimming or processing of the original files. This
prepares an informal blinded comparison, not an ABX result or a
perceptual equivalence test.

The local Suitcase dry/rig control matched within 0.001 dB on that
level metric after 16-bit quantization, and both input file hashes
were unchanged. Fourteen focused Python tests passed. No Arturia
audio was included in the control.

### Linux sanitizer checkpoint

At `649ea0a`, the GCC 14.2 Mark I engine, capture, standalone
headless and performance smoke tests all passed in the optimized
RelWithDebInfo build with AddressSanitizer, leak detection and
UndefinedBehaviorSanitizer enabled (12/12 CTest cases). The initial
instrumented Debug run passed 11/12 and failed the engine's
450 ms wall-time smoke threshold, with no sanitizer diagnostic in
that run. The optimized sanitizer result does not qualify Debug
timing, and this check did not load a VST3 or open the native GUI.

The headless Linux VST3 built at `2508290` with the same optimized
sanitizer configuration passed the SDK validator, sample automation,
note/pedal ownership and loaded state recall (4/4). The executable
hosts were linked to the sanitizer runtime so the instrumented module
could be loaded. This check covers the headless SDK module and its
processor path, not a sanitizer run of the native VSTGUI editor.

With the native X11 editor enabled at `bb50465`, four of nine
instrumented VST3 checks passed without suppressions. LeakSanitizer
flagged all five native cases at process exit (5,833–6,121 bytes
each). A full allocation stack on the resize case traced the XCB
allocations to `xcb_request_check` inside `cairo_xcb_surface_create`
during VSTGUI frame creation. The other allocations were in
Fontconfig. These traces identify the allocation paths, not the
underlying ownership or cleanup defect.

A diagnostic rerun with leak detection left on, slow allocation
unwinding, and LeakSanitizer filters for `libfontconfig.so.1` and
`cairo_xcb_surface_create` passed 9/9. That includes native
open/close/reopen, preset browser, resize, velocity response,
effects, and the four module checks. No other address or undefined
behavior diagnostics surfaced. The unfiltered native leak check
remains open. No suppression was installed in the repository.

A transport control narrowed the XCB finding. All five native
Mark I cases passed with leak detection and only the Fontconfig
filter on a private Unix-socket Xvfb. The resize case also passed
over TCP when the server stopped advertising MIT-SHM. With
MIT-SHM disabled in the TCP-only runner, all nine instrumented
Mark I VST3 cases passed with only the Fontconfig filter
(`leak:libfontconfig.so.1` and slow allocation unwinding). The
Linux Release build also passed 22 targeted VST3 cases with the
updated runner, including the research editor lifecycle tests.
The TCP fix is test-only. The native exit check without the
Fontconfig filter is still open.

The Mark I now has a dedicated X11 stress test that closes and
reopens the same view ten times, checks that each retired native
child is gone, and confirms the reopened controls paint. With
the updated TCP runner and leak detection enabled, the reopen
stress and the single-attach velocity response control both
passed with only the Fontconfig filter. Each reported the same
83 filtered allocations (5,761 bytes), so no per-reopen growth
was observed in that exit-time finding.

The Linux Release build at `389ce09` passed all 23 targeted
Mark I and research editor lifecycle cases with a writable,
warmed `XDG_CACHE_HOME`. The Mark I native editor and reopen
cases also passed five consecutive runs each in that environment.
Without a writable Fontconfig cache in this workspace, the new
reopen case still passed, but the existing native editor test
intermittently timed out while checking the initial repaint.
This establishes the cache-equipped baseline, not a clean
uncached repaint result.

### Treble hammer contact and keyboard balance

A dry DI sweep (default voicing, Linux, 48 kHz, first 80 ms) showed the top
octave collapsing: at full velocity C7 (MIDI 96) peaked at −42 dB against
−12 dB for C2, and at velocity 0.3 it was −60 dB, close to inaudible. The
open-loop raised-cosine hammer pulse lasted about 1 ms there, roughly two
fundamental periods, which is the first null of that pulse's spectrum. A
real hammer separates once the tine swings away, so it cannot keep pushing
through the return swing. The pulse is now capped smoothly at 0.7 periods of
the key's fundamental (`kContactPeriods`, a synthetic voicing constant). Bass
and middle keys, whose material contact time is already well below a period,
change little.

The strike amplitude floor was also lowered from 0.14 to 0.06, so the softest
strikes are quieter instead of compressed toward mezzo-piano. After both
changes the same sweep at velocity 1.0 spans −11.4 dB (E1) to −21.0 dB (E7)
peak with a monotonic, gradual tilt, and velocity 0.1 → 1.0 spans 15–20 dB
of peak level per register. An A-weighted 0–400 ms loudness sweep no longer
shows a treble hole. Aliasing against a 192 kHz render stayed below −76 dB of
the band energy for bright and overdriven presets, so the 2× decimator was
left unchanged.

`mark_i.engine` now checks this balance: from MIDI 40 to 100, no key falls
more than 12 dB below C2 or jumps up by 3 dB over its neighbour, at three
velocities, and 0.1 → 1.0 velocity covers 14–30 dB. The hammer and damper
golden samples were regenerated by applying the same direct-`sin` substitution
to the new source; the harness reproduced the previous committed references
from the previous source within 1e−13 before the new values were taken.
These are synthetic voicing corrections, not a fit to a measured instrument
or to Arturia renders.

### Gain staging and preset loudness

After the treble fix, a fixed phrase (single notes at C3, C4 and C5 then a
four-note chord, velocity 0.7, 3.5 s at 48 kHz) measured 21.2–26.6 dB RMS
across the 16 factory presets, and a fortissimo ten-note chord drove every
preset into the output soft limiter for hundreds to thousands of samples.
Most of the spread came from Drive: its preamp stage added up to about
8 dB of small-signal gain on top of its saturation.

Drive is now divided by its small-signal slope, so it adds saturation and
peak compression without raising quiet passages (`mark_i.engine` checks a
velocity-0.15 note stays within 1.5 dB at Drive 0, 0.5 and 1). The master
scale went from 1.45 to 1.25 and each factory preset's Volume was set from
the measured phrase level. All 16 presets now measure −26.0 ± 0.1 dB on that
phrase, and the same chord peaks between −7.9 and −3.1 dBFS with no limiter
engagement. The engine test keeps presets within 1.5 dB of each other and the
chord below the 0.85 limiter knee. Golden hammer/damper samples were
regenerated with the same validated direct-sine harness. User sound slots
saved with the old scale play about 1.3 dB quieter, more if they used Drive.
