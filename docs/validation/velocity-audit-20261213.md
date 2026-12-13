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
already even. A velocity-dependent voicing trim is the next candidate fix.

## Verification

- Core CTests: **219/219 passed**.
- The exact direct-sine references in `mark_i_engine_test.cpp` were
  re-recorded for this documented envelope change.
- VST3 host suite: **380/380 passed** for the same plugin source.
- Ardour 8.4.0 named-DAW create/recall passes at 44.1/48/96 kHz; see
  [the Ardour record](ardour-named-daw-20261213.md).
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
