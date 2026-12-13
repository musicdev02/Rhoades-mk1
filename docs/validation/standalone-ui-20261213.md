# Standalone UI affordances — 13 December 2026

This is a Linux/X11 development observation of the standalone panel, not a
named-DAW or macOS/Windows editor result.

## Changes

- **F1 help overlay** listing playback, knob, preset, user-sound and window
  shortcuts. Click anywhere or press F1/Escape to close.
- **Knob hover feedback** with a highlight ring and a tooltip containing the
  full parameter name and formatted value.
- **Output meters** now show a decaying peak-hold marker and a clip indicator.

## Verification

```sh
cmake --build build --target rhodes_mark_i_standalone --parallel 1
./build/rhodes_mark_i_standalone --headless-test
# PASSED (16 presets verified)
xvfb-run -a ./build/rhodes_mark_i_standalone --gui-smoke-test
# exit 0
```

The screenshots below were captured from the actual binary running on
Xvfb `:87` at 1280x800:

- [Default panel](standalone-ui-20261213.png)
- [F1 help overlay](standalone-help-20261213.png)

They are visual records, not an automated pixel comparison. The GUI smoke test
covers launch/render/exit; the help overlay itself was exercised with
`xdotool key F1` before the second capture.
