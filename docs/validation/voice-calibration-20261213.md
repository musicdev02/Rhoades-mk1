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

## Artifacts

- `docs/validation/voice-scan-20261213.json` — per-key features of the
  unvoiced engine (captured before the gain was integrated).
- `docs/validation/voice-calibration-20261213.json` — all 2000 iteration
  records, the seed, bounds and winning parameters.
- `include/rhodes/mark_i_voicing.hpp` — generated curve used by the engine.
- `tests/cpp/mark_i_engine_test.cpp` — `test_keyboard_voicing_balance` asserts
  the ≤6 dB spread through G5 and the ≤20 dB full-compass bound.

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

- Core CTests after the change: **219/219 passed**.
- Full `vst3.*` host suite after the change (Linux, GCC 13, pinned SDK):
  **380/380 passed**.
- Python tooling suite: **1097/1099 passed**, 1 skipped. The two failures are
  pre-existing `test_metadata_boundaries` cases tied to running as root on this
  overlay filesystem; the same two fail at the pre-change commit `a59ddee`.

## Limits

- The target curve is an engineering/perceptual heuristic, not measured
  instrument data.
- The scan uses one velocity and one factory preset; velocity-dependent and
  effect-chain interactions are covered only by existing regression tests.
- Narrow per-key nulls in the top octave remain; a future per-key residual or
  a pickup-network correction would be needed to address them.
