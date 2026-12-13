# Velocity response audit and hammer-envelope comparison — 13 December 2026

**Scope: synthetic development measurements of the current Mark I model.**
This is not a listening test and not a measurement of a physical instrument.

## Audit

A new `test_velocity_level_and_brightness_audit` in
`tests/cpp/mark_i_engine_test.cpp` renders every key (E1–E7) at velocities
0.25, 0.5, 0.75 and 1.0 with a dry DI signal. For each strike it records:

- **level** — RMS of the first 2048 frames;
- **brightness proxy** — RMS of the first difference divided by RMS of the
  signal, i.e. a spectral-centroid-like measure that is cheap and stable.

The test requires level to increase with velocity for every key, rejects a
severe (more than 4×) per-step brightness collapse, and requires the hardest
strike to retain at least 70% of the softest strike's brightness.

## Hammer envelope comparison

The original contact force used a raised-cosine (`sin²`) envelope. Its spectrum
has deep nulls whose position depends on the velocity-dependent contact time,
so some top-octave keys got less energy at a *higher* velocity. Measured over
73 keys × 4 velocities:

| Envelope | Level inversions | Worst per-step brightness ratio |
|---|---|---|
| Raised cosine `sin²` | 4 keys (88, 89, 92, 96) | 0.38 |
| Gaussian, σ = 0.4·π/2 | **0 keys** | 0.30 |

The Gaussian envelope has no spectral nulls and removes the level inversions,
so it is retained. Its σ is a synthetic assumption (a smooth impact envelope),
not a measured contact force. The brightness proxy still shows narrow dips in
the top octave for both envelopes; that is recorded as a remaining limitation,
not hidden by the aggregate.

## Held-out generalization

A second regression (`test_voicing_generalizes_across_velocity_and_presets`)
renders all 73 keys at conditions that were not used for calibration: soft and
hard velocity on the dry preset, plus two factory presets with their effects
rig. Because the applied gain is known exactly, the unvoiced level is
reconstructed as `voiced level − gain(key)`; it is a derived quantity, not a
second render.

| Held-out condition | Voiced spread full / E1–E6 | Reconstructed unvoiced full / E1–E6 |
|---|---|---|
| velocity 50, preset 0 dry | 22.6 / 18.5 dB | 53.1 / 33.9 dB |
| velocity 127, preset 0 dry | 16.9 / 5.6 dB | 38.4 / 12.1 dB |
| velocity 100, preset 7 rig | 14.3 / 5.1 dB | 36.4 / 13.7 dB |
| velocity 100, preset 5 rig | 11.7 / 5.1 dB | 40.1 / 18.3 dB |

The calibration generalizes well at medium/hard velocity and through the
effect rigs. The soft-velocity top octave remains the weak case: keys 85–96
are 8–15 dB below the target at velocity 50, even though the voicing still
removes more than 30 dB of the raw spread. The regression therefore encodes
the current validated bounds (full spread < 24 dB, E1–E6 < 20 dB, and > 15 dB
full-spread improvement per condition) rather than pretending the soft case is
already even. The velocity-dependent campaign below addresses that case.

## Velocity-dependent voicing campaign

> This was the first trim pass. It was later recalibrated after the
> mechanical-path change below; the latest parameters are in that section.

The soft-velocity top octave stayed 8–15 dB low after the static calibration. A
third deterministic 2000-iteration campaign fit a bounded register tilt that
fades out as strike velocity rises:

| Parameter | Value | Bound |
|---|---|---|
| lift | 7.8729 dB | 0…12 dB |
| register start | 0.5774 | 0.30…0.95 |
| velocity pivot | 1.0000 | 0.20…1.0 |
| velocity power | 0.5000 | 0.5…3.0 |

The lift is capped at 12 dB to limit dynamic compression, and the objective
penalizes any key where a harder strike would become quieter. The campaign was
fitted on preset 0 dry at MIDI velocities 32/64/95/127 and evaluated on the
held-out preset 7 rig scan.

| Condition | E1–E6 spread before | after |
|---|---|---|
| fitted, velocity 32 | 22.7 dB | 15.2 dB |
| fitted, velocity 64 | 14.2 dB | 8.1 dB |
| fitted, velocity 95 | 4.5 dB | 3.1 dB |
| held-out rig, velocity 32 | 16.5 dB | 9.0 dB |
| held-out rig, velocity 64 | 6.7 dB | 3.4 dB |
| held-out rig, velocity 95 | 4.6 dB | 7.1 dB |

The trim substantially improves the targeted soft/mid E1–E6 balance on both
fitted and held-out data, but it is not a free win: full-compass spread can
rise on some held-out conditions (for example 8.1 → 12.5 dB at velocity 64 on
the rig), and up to ~1.3 dB of local velocity inversion remains on four top
keys whose base level is flat between steps. The audit therefore allows at
most 2 dB of local inversion while requiring at least 8 dB of overall
soft-to-hard dynamics. Further work needs a model-level fix, not more trim.

## Mechanical-path register scaling (implemented)

The brightness probe showed that the keybed thump mode, not pickup gain,
dominated the remaining dips. The mechanical mode's pickup weight is now
scaled by `(1 − 0.8·reg)` instead of a register-independent 0.22. This is a
synthetic voicing assumption motivated by a lighter treble hammer coupling less
keybed noise into the pickup; no measured coupling data exists.

The change alters level and timbre, so two further 2000-iteration measured
campaigns were run on the new engine:

| Campaign | Initial score | Final score |
|---|---|---|
| residual re-fit | 6.794 | 0.738 |
| velocity trim re-fit | 28.792 | 24.806 |

The final velocity trim is lift 5.5014 dB, register start 0.5725, pivot 1.0,
power 0.5.

Brightness proxy at the default `Mechanical` setting, before → after:

| Key / velocity | Before | After |
|---|---|---|
| 96 / 0.50 | 0.043 | 0.125 |
| 96 / 0.75 | 0.125 | 0.242 |
| 99 / 0.50 | 0.104 | 0.270 |
| 99 / 0.75 | 0.054 | 0.184 |
| 100 / 0.50 | 0.073 | 0.244 |
| 100 / 0.75 | 0.029 | 0.080 |

Static level spread at velocity 100 improved from 9.2 to **4.8 dB** full
compass and from 3.1 to **1.9 dB** through E6. The soft-velocity E1–E6 spread
after the final trim is 18.1 dB at velocity 32, better than the original
22.7 dB but worse than the 15.2 dB of the previous trim-only cycle: reducing
the thump makes the treble brighter and the static balance better, but the
soft-velocity level is harder to flatten. Key 100 at velocity 0.75 remains
darker than its neighbours even after the change (0.080), so a tine-mode
cancellation still needs explanation.

Evidence: `voice-residual-thump-20261213.json`,
`velocity-scan-thump-20261213.json`, `velocity-trim-thump-20261213.json` and
`voice-scan-final-20261213.json`.

### Remaining null at key 100 / velocity 0.75

The probe now also attributes the attack to individual partials with a Goertzel
transform over 4096 frames (dry, factory preset, levels relative to the
fundamental):

| Key / velocity | Level | Brightness | h2 | Thump |
|---|---|---|---|---|
| 100 / 0.50 | −16.8 dB | 0.275 | −46.7 dB | −5.5 dB |
| 100 / 0.75 | −16.7 dB | 0.093 | −27.7 dB | **+10.5 dB** |
| 96 / 0.50 | −32.8 dB | 0.149 | −31.7 dB | +1.0 dB |
| 96 / 0.75 | −21.2 dB | 0.254 | −52.1 dB | −11.4 dB |

At the null the thump is 10.5 dB *above* the fundamental. A bell sweep has no
effect on it (brightness 0.093, 0.093 and 0.092 at bell 0, 0.5 and 1.0), so the
tine bell modes are not the cause. Further reducing the thump strike weight
(`1 − 0.9·reg`, tested) raised that one key only to about 0.159 and left four
keys with non-monotonic level, so it was reverted. The remaining null is not a
simple thump or bell weighting problem; it likely needs per-mode pickup
geometry/phase work.

Reproduce the probe with:

```sh
cmake --build build --target rhodes_mechanical_probe --parallel 2
./build/rhodes_mechanical_probe
```

## Final velocity-response calibration

Two further model changes were measured against the audit:

1. **Velocity-independent hammer contact time.** The previous near-linear
   `1.25 − 0.65·velocity` swing moved the pulse spectrum enough to create
   velocity-dependent modal nulls. Contact duration now depends only on
   hammer/tine compliance. A Hertzian `v^-1/5` variant was measured first but
   only moved the null to another velocity, so it was rejected.
2. **Weaker thump velocity dependence.** The keybed thump strike weight grew
   2.5× from pp to ff, faster than the tine excitation, so harder treble
   strikes became darker. It now grows 1.5×.

After both changes, two more 2000-iteration campaigns were run: residual
5.345 → 0.383, and velocity trim 3.883 → 2.219 (lift 4.4244 dB, register start
0.95, pivot 1.0, power 0.5).

Final measured state:

| Check | Result |
|---|---|
| Static level spread, velocity 100 | 6.8 dB full compass, **3.8 dB through E6** |
| Velocity-scan E1–E6 spread | **3.8–5.5 dB** at all four velocities |
| Key 100 attack brightness, v0.50 / v0.75 | 0.237 / 0.226 (was 0.275 / 0.093) |
| Key 100 thump relative to fundamental, v0.50 / v0.75 | −4.1 / −2.9 dB (was −5.5 / +10.5) |

The top-octave brightness null is substantially reduced and no longer
velocity-dependent. Remaining costs: the top octave's full velocity range is
compressed (minimum 5.9 dB from pp to ff), and isolated keys under a factory
rig can still exceed the E1–E6 spread in the full-compass aggregate (held-out
rig full spread 27.1 dB while E1–E6 stayed at 6.6 dB). The regression bounds
encode these actual limits.

Evidence: `voice-residual-cf2-20261213.json`, `velocity-scan-cf2-20261213.json`,
`velocity-trim-cf2-20261213.json` and `voice-scan-cf2-final-20261213.json`.

### Isolated rig outlier at key 97

The held-out preset 7 full-compass aggregate is dominated by key 97
(−40.8 dB) against key 100 (−13.8 dB). Removing effects one at a time does
not recover it: dry −39.0 dB, no chorus −40.8, no phaser −40.8, no reverb
−40.3, no vibrato −39.8, direct DI −40.5. It is therefore a tine-mode null at
that key and velocity, not an effect notch.

Substituting preset 0's parameter values one at a time isolates the cause:
hardness alone recovers the key (−39.0 → −26.6 dB), while bark, bell,
mechanical, decay, velocity curve, bass, treble and drive change nothing.
Preset 7 uses hardness 0.70 instead of 0.50, so the shorter contact time moves
the pulse spectrum into another null. This matches the earlier hardness sweep
at key 100 and points at the prescribed-pulse approximation rather than the
pickup network. The bounded residual table cannot absorb it (it would need
roughly +20 dB), so it remains an open model-level item; a proper fix means
moving toward the solved-contact model already used offline, not another
weight trim.

## Register-scaled contact time (root-cause fix)

The hardness isolation showed that the prescribed contact pulse, not the
pickup or the bell modes, produced the isolated nulls. Tine stiffness rises
steeply with pitch, so a treble tine is in contact for far less time than a
bass tine. Contact duration now scales as `0.45^reg` in addition to hardness,
while remaining velocity-independent. This is a synthetic stiffness estimate,
not measured tine data.

The full calibration chain was then re-run from zero:

| Stage | Result |
|---|---|
| raw compass (unvoiced) | **28.1 dB full / 9.3 dB E6** (was 47.3 / 18.3) |
| base curve, 2000 iterations | 28.9 → 0.92; top control +18.5 dB (was +36) |
| residual, 2000 iterations | 4.60 → 0.064; range −3.0…+1.1 dB |
| velocity trim, 2000 iterations | 3.92 → 2.06; lift 4.32 dB, start 0.95 |

Final measured state:

| Check | Result |
|---|---|
| Static spread, velocity 100 | **3.6 dB full compass / 3.5 dB through E6** |
| Velocity-scan E1–E6 spread | **3.5–4.9 dB** at all four velocities |
| Key 100 attack brightness, v0.50 / v0.75 | 0.342 / 0.342 |
| Key 100 hardness sweep 0 / 0.5 / 1 | 0.336 / 0.342 / 0.344 (null gone) |
| Key 100 thump relative to fundamental, v0.50 / v0.75 | −33.5 / −32.3 dB |

The hardness-dependent null is gone and the thump is now negligible at the
top of the compass. The remaining uncertainty is the synthetic register
stiffness factor itself; measured tine data would replace it.

Evidence: `voice-scan-raw-cf3-20261213.json`, `voice-base-cf3-20261213.json`,
`voice-residual-cf3-20261213.json`, `velocity-scan-cf3-20261213.json`,
`velocity-trim-cf3-20261213.json` and `voice-scan-cf3-final-20261213.json`.

## Runtime and aliasing after the change

- CPU, 73 voices / 64-frame blocks / 48 kHz: median **~670 µs** per block,
  thread-CPU p99 ~700 µs, **0 thread-CPU deadline overruns** against the
  1333 µs deadline. Wall-clock p99 spikes (2.7–6.7 ms) are scheduler noise, not
  DSP overruns.
- Non-harmonic (image/aliasing) energy share in an 8192-frame attack spectrum:
  0.09% at C6, 0.09% at F#6, 0.49% at C7 and 0.54% at E7 (−23 to −31 dB). The
  stronger treble excitation did not increase aliasing.

## Verification

- Core CTests after the register-scaled contact time: **219/219 passed**.
- Full `vst3.*` host suite: **380/380 passed**.
- Ardour 8.4.0 named-DAW create/recall at 44.1/48/96 kHz: **6/6 PASS**; see
  [the Ardour record](ardour-named-daw-20261213.md).
- The exact direct-sine references in `mark_i_engine_test.cpp` were re-recorded
  for each documented engine change.
- A second named host was investigated: Carla and Qtractor are installable on
  this image, but neither offers a headless MIDI-in/audio-out session path
  comparable to Ardour's `luasession`. Verifying them requires a manual GUI
  session, so it remains an open manual step.

## Limits

- The brightness proxy is not perceptual brightness and no listening test was
  performed.
- Only one velocity range and the factory preset were audited; the full
  parameter space is not covered.
- No physical specimen or measured contact force is available to validate the
  envelope.
