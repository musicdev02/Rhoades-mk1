# Listening test pack

The engine can only be judged as an instrument by human ears. This page
describes the reproducible audition pack and blind A/B harness that prepare
that judgement; the listening itself is a manual step.

## Generate the pack

```sh
cmake --build build --target rhodes_mark_i_capture rhodes_mark_i_standalone --parallel 2
python3 tools/listening_pack.py \
    --capture build/rhodes_mark_i_capture \
    --standalone build/rhodes_mark_i_standalone \
    --out build/listening-pack
```

The WAVs are build artifacts and are not committed. The pack contains:

- 36 short notes: E1, C4, C6 and E7 at pp/mf/ff, rendered with a dry Mark I,
  the Suitcase rig and the Ballad preset.
- 3 full-performance phrases from the standalone renderer.
- Matching Standard MIDI files for every note.
- `manifest.csv` with SHA-256 hashes of every render.
- `index.html`, a browser A/B harness with free audition, blind preference
  voting and CSV export.

## Listen

Open `build/listening-pack/index.html` in a browser, use good headphones or
monitors at a moderate level, and work through the blind pairs. Each vote is
stored locally until the CSV is exported. Useful questions:

- Does a harder strike open the timbre, or only get louder?
- Does the treble keep the same character as the bass?
- Does the Suitcase rig sound like a Rhodes rather than a generic chorus?
- Are there notes where the level or brightness jumps unnaturally?

## What this can and cannot show

Without an identified specimen and reference recordings, the test can show
internal consistency and relative preference between renders. It cannot
establish fidelity to a particular physical instrument. The project's
`fidelity_status` remains `unvalidated` until measured specimen data exists.

Attach the exported CSV to any listening report; do not describe a pack as a
passed listening test before someone has actually listened.
