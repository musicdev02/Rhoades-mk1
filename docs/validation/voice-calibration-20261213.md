# Per-key voicing calibration — 13 December 2026

**Scope: synthetic development measurement of the current Mark I model.**
This is not a measurement of a physical Rhodes, not a fidelity claim, and not a
listening test. The project's fidelity status remains `unvalidated`.

## Observed problem

A dry DI scan of all 73 keys at MIDI velocity 100 showed a 47.3 dB level spread
from E1 to E7. The top octave was effectively inaudible next to the bass, which
is not a usable musical balance for an instrument.

## Method

`tools/voice_calibration.py` renders every key through the real
`MarkIEngine` (via `rhodes_mark_i_capture`, factory preset 0, dry DI), extracts
level, spectral centroid and decay, and then runs a deterministic bounded
simulated-annealing campaign over nine gain control points. Each of the 2000
iterations evaluates all 73 keys against a target of a gentle −4 dB treble
taper relative to the keyboard median, with smoothness and intervention
penalties. Gain is clamped to −12…+36 dB.

The campaign is deterministic (`seed = 20261213`). The winning curve is emitted
into `include/rhodes/mark_i_voicing.hpp` and applied per key in the engine.

## Result

| Measurement | Before | After |
|---|---|---|
| Full-compass level spread (E1–E7) | 47.3 dB | 16.9 dB |
| Level spread through E6 (keys 28–88) | 18.3 dB | 3.9 dB |
| Proxy objective | 158.776 | 7.067 |

The proxy objective improved by a factor of 22.5 over 2000 evaluated
iterations. Residual outliers remain in the top octave (notably G#6 and D#7),
where the raw model has narrow response nulls; the smooth nine-point curve
cannot follow them. Those keys are documented as a remaining limitation rather
than hidden by the aggregate.

## Residual refinement

A second 2000-iteration campaign (greedy coordinate descent, same seed) then
optimized one bounded residual point per key (±6 dB) on top of the smooth curve,
using the already-voiced scan. Its objective adds a second-difference smoothness
penalty and a small magnitude penalty so that narrow nulls are corrected without
turning the table into an arbitrary EQ.

| Measurement | After base campaign | After residual campaign |
|---|---|---|
| Full-compass level spread (E1–E7) | 16.9 dB | **9.2 dB** |
| Level spread through E6 (keys 28–88) | 3.9 dB | **3.1 dB** |
| Proxy objective | 7.073 | **0.792** |

The residual is largest around G#6/D#7 (+6.0/+3.5 dB), where the raw model has
narrow response dips, and trims several keys around C6/C7 by 3–4 dB.

## Artifacts

- `docs/validation/voice-scan-20261213.json` — per-key features of the
  unvoiced engine (captured before the gain was integrated).
- `docs/validation/voice-calibration-20261213.json` — all 2000 iteration
  records, the seed, bounds and winning parameters.
- `docs/validation/voice-residual-20261213.json` — the 2000 residual iteration
  records and the final per-key table.
- `include/rhodes/mark_i_voicing.hpp` — generated curve used by the engine.
- `tests/cpp/mark_i_engine_test.cpp` — `test_keyboard_voicing_balance` asserts
  the ≤5 dB spread through G5 and the ≤12 dB full-compass bound.

## Reproduction

```sh
# On the unvoiced revision:
python3 tools/voice_calibration.py scan --out /tmp/voice-scan.json
python3 tools/voice_calibration.py optimize --scan /tmp/voice-scan.json \
    --iterations 2000 --out /tmp/voice-calibration.json
python3 tools/voice_calibration.py emit \
    --calibration /tmp/voice-calibration.json > include/rhodes/mark_i_voicing.hpp
```

## Verification

- Core CTests after both campaigns: **219/219 passed**.
- Full `vst3.*` host suite after both campaigns (Linux, GCC 13, pinned SDK):
  **380/380 passed**.
- Named-DAW smoke test in Ardour 8.4.0 (headless `luasession`, dummy backend):
  create and recall pass at 44.1, 48 and 96 kHz, including stereo audio,
  pedal damping and saved-state recall. See
  [the Ardour record](ardour-named-daw-20261213.md).
- Python tooling suite: **1097/1099 passed**, 1 skipped. The two failures are
  pre-existing `test_metadata_boundaries` cases tied to running as root on this
  overlay filesystem; the same two fail at the pre-change commit `a59ddee`.

## Limits

- The target curve is an engineering/perceptual heuristic, not measured
  instrument data.
- The scan uses one velocity and one factory preset; velocity-dependent and
  effect-chain interactions are covered only by existing regression tests.
- A 9.2 dB spread remains, concentrated in the top octave. The residual table
  is a bounded correction of narrow model dips, not a physical explanation of
  them; a pickup-network or contact-time correction would be the proper fix.
