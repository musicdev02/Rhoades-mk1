# Ardour named-DAW smoke test — 13 December 2026

**Scope:** Linux x86_64, headless Ardour 8.4.0 using its dummy audio backend.
This verifies that a real DAW loads the built VST3, applies parameter edits,
produces stereo audio from MIDI, damps on pedal release, and restores state on
session reload. It does not verify a physical audio device, the graphical
editor embedding, or any other DAW.

## Environment

| Item | Value |
|---|---|
| Host | Ardour 8.4.0 (`1:8.4.0+ds1-2ubuntu8`, Ubuntu package) |
| Runner | `/usr/lib/ardour8/luasession` |
| Plugin | `RhodesMarkI.vst3`, built from the revision of this record |
| Source script | `tools/ardour_mark_i_smoke.lua` |
| Rates | 44.1, 48 and 96 kHz |

The bundle was linked into `~/.vst3/` and scanned with
`ardour-vst3-scanner -f`; the scanner reported `Found Plugin: Rhodes Mark I`.
The scan must be repeated after every rebuild, otherwise Ardour's cache makes
the Lua script report `Mark I VST3 not found`.
The Ardour command-line tools require its private libraries and paths:

```sh
export LD_LIBRARY_PATH=/usr/lib/ardour8
export ARDOUR_CONFIG_PATH=/root/.config/ardour8
export ARDOUR_DLL_PATH=/usr/lib/ardour8
export ARDOUR_DATA_PATH=/usr/share/ardour8
```

## Reproduction

```sh
ardour_smoke_dir=$(mktemp -d)
for rate in 44100 48000 96000; do
    /usr/lib/ardour8/luasession tools/ardour_mark_i_smoke.lua create "$ardour_smoke_dir/$rate" "$rate"
    /usr/lib/ardour8/luasession tools/ardour_mark_i_smoke.lua recall "$ardour_smoke_dir/$rate" "$rate"
done
```

## Observed output

```text
PASS create at 44100 Hz, 3 controls, stereo peaks -23.88 -20.21 dBFS, pedal down/up -24.27 -69.25 dBFS
PASS recall at 44100 Hz, 3 controls, stereo peaks -23.27 -20.38 dBFS, pedal down/up -24.38 -68.66 dBFS
PASS create at 48000 Hz, 3 controls, stereo peaks -23.79 -20.24 dBFS, pedal down/up -24.74 -69.27 dBFS
PASS recall at 48000 Hz, 3 controls, stereo peaks -24.36 -19.82 dBFS, pedal down/up -24.61 -68.90 dBFS
PASS create at 96000 Hz, 3 controls, stereo peaks -23.10 -20.61 dBFS, pedal down/up -24.71 -70.00 dBFS
PASS recall at 96000 Hz, 3 controls, stereo peaks -21.97 -21.57 dBFS, pedal down/up -23.66 -65.06 dBFS
```

Each create step checks silence before MIDI, then note-on audio on both
channels. The pedal check holds a bass note with CC64, releases the key, and
then releases the pedal; the post-fader level falls by more than 20 dB. The
recall step reopens the saved session in a new process and checks the changed
Volume (0.430), Cabinet (Twin) and Phaser Mix (0.360) values before repeating
the audio and pedal checks.

## Limits

- Ardour's dummy backend, not a real audio interface.
- Ardour 8.4.0 here; the earlier project record used Ardour 8.12.
- No GUI editor embedding, no other DAW, no Windows/macOS host.
- No physical Rhodes or measured fidelity claim is involved.
