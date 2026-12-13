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

## Verification

- Core CTests: **219/219 passed**.
- The exact direct-sine references in `mark_i_engine_test.cpp` were
  re-recorded for this documented envelope change.
- VST3 host suite and Ardour smoke results for the same source revision are
  recorded with the commit.

## Limits

- The brightness proxy is not perceptual brightness and no listening test was
  performed.
- Only one velocity range and the factory preset were audited; the full
  parameter space is not covered.
- No physical specimen or measured contact force is available to validate the
  envelope.
