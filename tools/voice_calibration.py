"""Per-key voicing calibration for the Mark I engine.

The Mark I tine/pickup model gets progressively quieter toward the treble
because the tine excursion, modal velocity and pickup aperture all shrink with
frequency.  A real instrument is voiced key by key so that the compass stays
musically usable.  This tool measures the unvoiced engine, then runs a bounded,
deterministic optimization over a smooth per-key gain curve.

Every reported number is a synthetic development measurement against the
current model.  It is not a measurement of a physical instrument and it is not
a fidelity claim.

Usage:
    python3 tools/voice_calibration.py scan --out /tmp/voice-scan.json
    python3 tools/voice_calibration.py optimize --scan /tmp/voice-scan.json \
        --iterations 2000 --out docs/validation/voice-calibration-20261213.json
    python3 tools/voice_calibration.py refine --scan /tmp/voice-scan-voiced.json \
        --base docs/validation/voice-calibration-20261213.json \
        --iterations 2000 --out docs/validation/voice-residual-20261213.json
    python3 tools/voice_calibration.py emit --calibration \
        docs/validation/voice-residual-20261213.json
"""

from __future__ import annotations

import argparse
import json
import math
import os
import random
import struct
import subprocess
import sys
import tempfile
import wave

MIN_MIDI = 28  # E1, matching kMarkIMinMidi
MAX_MIDI = 100  # E7, matching kMarkIMaxMidi
VELOCITY = 100
CAPTURE_FRAMES = 24000  # 0.5 s at 48 kHz
SAMPLE_RATE = 48000

CONTROL_POINTS = 9
GAIN_MIN_DB = -12.0
GAIN_MAX_DB = 36.0
TARGET_TILT_DB = -4.0

RESIDUAL_POINTS = MAX_MIDI - MIN_MIDI + 1
RESIDUAL_MIN_DB = -6.0
RESIDUAL_MAX_DB = 6.0
RESIDUAL_SMOOTHNESS = 0.1
RESIDUAL_MAGNITUDE = 0.002

DEFAULT_SEED = 20261213


def midi_frequency(midi: int) -> float:
    return 440.0 * 2.0 ** ((midi - 69) / 12.0)


def _read_pcm16_stereo(path: str) -> tuple[list[float], int]:
    with wave.open(path, "rb") as handle:
        if handle.getsampwidth() != 2:
            raise ValueError("expected 16-bit PCM capture")
        channels = handle.getnchannels()
        rate = handle.getframerate()
        raw = handle.readframes(handle.getnframes())
    values = struct.unpack(f"<{len(raw) // 2}h", raw)
    if channels == 2:
        mono = [(values[i] + values[i + 1]) / 65536.0 for i in range(0, len(values), 2)]
    elif channels == 1:
        mono = [value / 32768.0 for value in values]
    else:
        raise ValueError(f"unsupported channel count {channels}")
    return mono, rate


def _fft_magnitude(samples: list[float]) -> list[float]:
    """Iterative radix-2 FFT magnitude for a power-of-two Hann-windowed block."""
    n = len(samples)
    if n & (n - 1):
        raise ValueError("FFT block must be a power of two")
    re = [samples[i] * (0.5 - 0.5 * math.cos(math.tau * i / n)) for i in range(n)]
    im = [0.0] * n
    j = 0
    for i in range(1, n):
        bit = n >> 1
        while j & bit:
            j ^= bit
            bit >>= 1
        j ^= bit
        if i < j:
            re[i], re[j] = re[j], re[i]
            im[i], im[j] = im[j], im[i]
    length = 2
    while length <= n:
        angle = -math.tau / length
        w_re, w_im = math.cos(angle), math.sin(angle)
        half = length // 2
        for start in range(0, n, length):
            cur_re, cur_im = 1.0, 0.0
            for k in range(start, start + half):
                u_re, u_im = re[k], im[k]
                v_re = re[k + half] * cur_re - im[k + half] * cur_im
                v_im = re[k + half] * cur_im + im[k + half] * cur_re
                re[k], im[k] = u_re + v_re, u_im + v_im
                re[k + half], im[k + half] = u_re - v_re, u_im - v_im
                cur_re, cur_im = cur_re * w_re - cur_im * w_im, cur_re * w_im + cur_im * w_re
        length <<= 1
    return [math.hypot(re[i], im[i]) for i in range(n // 2 + 1)]


def measure_pcm(samples: list[float], rate: int) -> dict:
    """Level, spectral centroid and late/early decay of one rendered note."""
    if not samples or rate <= 0:
        raise ValueError("empty capture")
    early = samples[: int(0.5 * rate)]
    rms = math.sqrt(sum(value * value for value in early) / max(1, len(early)))
    level_db = 20.0 * math.log10(max(rms, 1e-12))

    block = 1
    while block * 2 <= min(8192, len(samples)):
        block *= 2
    start = min(int(0.02 * rate), max(0, len(samples) - block))
    magnitude = _fft_magnitude(samples[start:start + block])
    freqs = [i * rate / block for i in range(len(magnitude))]
    total = sum(magnitude) or 1.0
    centroid = sum(f * m for f, m in zip(freqs, magnitude)) / total

    def window_rms(a: float, b: float) -> float:
        lo, hi = int(a * rate), min(len(samples), int(b * rate))
        chunk = samples[lo:hi]
        return math.sqrt(sum(v * v for v in chunk) / max(1, len(chunk)))

    early_rms = window_rms(0.05, 0.15)
    late_rms = window_rms(0.40, 0.50)
    decay_db = 20.0 * math.log10(max(late_rms, 1e-12) / max(early_rms, 1e-12))
    return {
        "rms": rms,
        "level_db": level_db,
        "peak": max(abs(v) for v in samples),
        "centroid_hz": centroid,
        "decay_db": decay_db,
    }


def scan(capture: str, preset: int = 0, dry: bool = True) -> dict:
    """Render every Mark I key once and retain its measured features."""
    keys = []
    with tempfile.TemporaryDirectory(prefix="rhodes-voice-scan-") as work:
        events = os.path.join(work, "events.tsv")
        for midi in range(MIN_MIDI, MAX_MIDI + 1):
            with open(events, "w", encoding="ascii") as handle:
                handle.write(f"0\t144\t{midi}\t{VELOCITY}\n")
                handle.write(f"{CAPTURE_FRAMES - 1}\t128\t{midi}\t0\n")
            output = os.path.join(work, f"key-{midi}.wav")
            command = [capture, events, str(CAPTURE_FRAMES), output, "--preset", str(preset)]
            if dry:
                command.append("--dry")
            subprocess.run(command, check=True, capture_output=True)
            samples, rate = _read_pcm16_stereo(output)
            feature = measure_pcm(samples, rate)
            feature.update(midi=midi, nominal_hz=midi_frequency(midi))
            keys.append(feature)
    return {
        "kind": "mark-i-voice-scan",
        "sample_rate": SAMPLE_RATE,
        "velocity": VELOCITY,
        "preset": preset,
        "dry": dry,
        "keys": keys,
    }


def gain_curve_db(parameters: list[float], midi: int) -> float:
    """Piecewise-linear gain in dB across the 73-key compass."""
    reg = (midi - MIN_MIDI) / (MAX_MIDI - MIN_MIDI)
    position = reg * (CONTROL_POINTS - 1)
    index = min(int(position), CONTROL_POINTS - 2)
    fraction = position - index
    return parameters[index] + fraction * (parameters[index + 1] - parameters[index])


def score(parameters: list[float], levels_db: list[float]) -> float:
    """Level flatness plus smoothness and intervention penalties."""
    count = len(levels_db)
    ordered = sorted(levels_db)
    reference = ordered[len(ordered) // 2] if ordered else 0.0
    error = 0.0
    for index, level in enumerate(levels_db):
        midi = MIN_MIDI + index
        reg = index / max(1, count - 1)
        target = reference + TARGET_TILT_DB * reg
        voiced = level + gain_curve_db(parameters, midi)
        error += (voiced - target) ** 2
    error /= max(1, count)
    curvature = sum(
        (parameters[i - 1] - 2.0 * parameters[i] + parameters[i + 1]) ** 2
        for i in range(1, CONTROL_POINTS - 1)
    ) / max(1, CONTROL_POINTS - 2)
    magnitude = sum(value * value for value in parameters) / CONTROL_POINTS
    return error + 0.05 * curvature + 0.002 * magnitude


def _clamp_parameters(parameters: list[float]) -> list[float]:
    return [min(GAIN_MAX_DB, max(GAIN_MIN_DB, value)) for value in parameters]


def optimize(levels_db: list[float], iterations: int = 2000, seed: int = DEFAULT_SEED) -> dict:
    """Deterministic simulated annealing over the gain control points."""
    if iterations <= 0:
        raise ValueError("iterations must be positive")
    if not levels_db:
        raise ValueError("no scanned keys")
    rng = random.Random(seed)
    current = [0.0] * CONTROL_POINTS
    current_score = score(current, levels_db)
    best = list(current)
    best_score = current_score
    history = []
    for step in range(iterations):
        progress = step / max(1, iterations - 1)
        temperature = 2.0 * (1.0 - progress) ** 2
        scale = 6.0 * (1.0 - progress) + 0.05
        candidate = list(current)
        moves = 1 if rng.random() < 0.6 else 2
        for _ in range(moves):
            index = rng.randrange(CONTROL_POINTS)
            candidate[index] += rng.gauss(0.0, scale)
        candidate = _clamp_parameters(candidate)
        candidate_score = score(candidate, levels_db)
        delta = candidate_score - current_score
        if delta <= 0.0 or rng.random() < math.exp(-delta / max(temperature, 1e-9)):
            current, current_score = candidate, candidate_score
            if candidate_score < best_score:
                best, best_score = list(candidate), candidate_score
        history.append(
            {
                "iteration": step + 1,
                "score": round(current_score, 9),
                "best_score": round(best_score, 9),
                "temperature": round(temperature, 6),
            }
        )
    return {
        "kind": "mark-i-voice-calibration",
        "seed": seed,
        "iterations": iterations,
        "control_points": CONTROL_POINTS,
        "gain_min_db": GAIN_MIN_DB,
        "gain_max_db": GAIN_MAX_DB,
        "target_tilt_db": TARGET_TILT_DB,
        "initial_score": round(score([0.0] * CONTROL_POINTS, levels_db), 9),
        "best_score": round(best_score, 9),
        "best_parameters_db": [round(value, 4) for value in best],
        "history": history,
    }


def residual_score(residual: list[float], levels_db: list[float]) -> float:
    """Level flatness after the base curve, plus smoothness and size penalties."""
    count = len(levels_db)
    ordered = sorted(levels_db)
    reference = ordered[len(ordered) // 2] if ordered else 0.0
    error = 0.0
    for index, level in enumerate(levels_db):
        reg = index / max(1, count - 1)
        target = reference + TARGET_TILT_DB * reg
        error += (level + residual[index] - target) ** 2
    error /= max(1, count)
    curvature = sum(
        (residual[i - 1] - 2.0 * residual[i] + residual[i + 1]) ** 2
        for i in range(1, count - 1)
    ) / max(1, count - 2)
    magnitude = sum(value * value for value in residual) / max(1, count)
    return error + RESIDUAL_SMOOTHNESS * curvature + RESIDUAL_MAGNITUDE * magnitude


def optimize_residual(levels_db: list[float], iterations: int = 2000,
                      seed: int = DEFAULT_SEED) -> dict:
    """Deterministic annealing over one bounded residual point per key."""
    if iterations <= 0:
        raise ValueError("iterations must be positive")
    if len(levels_db) != RESIDUAL_POINTS:
        raise ValueError(f"expected {RESIDUAL_POINTS} scanned keys")
    rng = random.Random(seed)
    current = [0.0] * RESIDUAL_POINTS
    current_score = residual_score(current, levels_db)
    best = list(current)
    best_score = current_score
    history = []
    for step in range(iterations):
        progress = step / max(1, iterations - 1)
        scale = 0.8 * (1.0 - progress) + 0.01
        candidate = list(current)
        centre = rng.randrange(RESIDUAL_POINTS)
        candidate[centre] += rng.gauss(0.0, scale)
        if 0 < centre < RESIDUAL_POINTS - 1 and rng.random() < 0.5:
            spread = 0.5 * rng.gauss(0.0, scale)
            candidate[centre - 1] += spread
            candidate[centre + 1] += spread
        candidate = [min(RESIDUAL_MAX_DB, max(RESIDUAL_MIN_DB, value)) for value in candidate]
        candidate_score = residual_score(candidate, levels_db)
        if candidate_score < current_score:
            current, current_score = candidate, candidate_score
            if candidate_score < best_score:
                best, best_score = list(candidate), candidate_score
        history.append(
            {
                "iteration": step + 1,
                "score": round(current_score, 9),
                "best_score": round(best_score, 9),
                "step_scale_db": round(scale, 6),
            }
        )
    return {
        "kind": "mark-i-voice-residual",
        "seed": seed,
        "iterations": iterations,
        "residual_points": RESIDUAL_POINTS,
        "residual_min_db": RESIDUAL_MIN_DB,
        "residual_max_db": RESIDUAL_MAX_DB,
        "initial_score": round(residual_score([0.0] * RESIDUAL_POINTS, levels_db), 9),
        "best_score": round(best_score, 9),
        "residual_db": [round(value, 4) for value in best],
        "history": history,
    }


def _load_scan(path: str) -> list[float]:
    with open(path, "r", encoding="utf-8") as handle:
        document = json.load(handle)
    keys = document.get("keys")
    if not isinstance(keys, list) or not keys:
        raise ValueError("scan has no keys")
    return [float(key["level_db"]) for key in keys]


def _emit_header(parameters: list[float], residual: list[float] | None = None) -> str:
    values = ", ".join(f"{value:.4f}" for value in parameters)
    lines = [
        "// Generated by tools/voice_calibration.py. Synthetic development",
        "// calibration of the current model; not a physical measurement.",
        "#pragma once",
        "",
        "#include <cstddef>",
        "",
        "namespace rhodes {",
        "",
        f"inline constexpr std::size_t kMarkIVoiceGainPointCount = {CONTROL_POINTS};",
        f"inline constexpr double kMarkIVoiceGainDb[kMarkIVoiceGainPointCount] = {{{values}}};",
        "",
    ]
    if residual is not None:
        residual_values = ", ".join(f"{value:.4f}" for value in residual)
        lines += [
            f"inline constexpr std::size_t kMarkIVoiceResidualCount = {RESIDUAL_POINTS};",
            "inline constexpr double kMarkIVoiceResidualDb[kMarkIVoiceResidualCount] = {",
            f"    {residual_values}}};",
            "",
        ]
    lines += [
        "// Smooth per-key voicing gain across the 73-key compass (E1..E7).",
        "// Interpolates the calibrated control points; key 0 is MIDI 28.",
        "[[nodiscard]] constexpr double mark_i_voice_gain_db(std::size_t key) noexcept {",
        "    constexpr double span = 72.0;",
        "    constexpr std::size_t last = kMarkIVoiceGainPointCount - 1;",
        "    const double reg = static_cast<double>(key) / span;",
        "    const double position = reg * static_cast<double>(last);",
        "    std::size_t index = static_cast<std::size_t>(position);",
        "    if (index >= last) { index = last - 1; }",
        "    const double fraction = position - static_cast<double>(index);",
        "    const double base = kMarkIVoiceGainDb[index] +",
        "        fraction * (kMarkIVoiceGainDb[index + 1] - kMarkIVoiceGainDb[index]);",
    ]
    if residual is not None:
        lines += [
            "    const std::size_t clamped = key < kMarkIVoiceResidualCount ? key : kMarkIVoiceResidualCount - 1;",
            "    return base + kMarkIVoiceResidualDb[clamped];",
        ]
    else:
        lines += ["    return base;"]
    lines += ["}", "", "} // namespace rhodes", ""]
    return "\n".join(lines)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    sub = parser.add_subparsers(dest="command", required=True)

    scan_parser = sub.add_parser("scan", help="render and measure every key")
    scan_parser.add_argument("--capture", default="build/rhodes_mark_i_capture")
    scan_parser.add_argument("--preset", type=int, default=0)
    scan_parser.add_argument("--rig", action="store_true", help="keep the effects chain")
    scan_parser.add_argument("--out", required=True)

    optimize_parser = sub.add_parser("optimize", help="run the calibration campaign")
    optimize_parser.add_argument("--scan", required=True)
    optimize_parser.add_argument("--iterations", type=int, default=2000)
    optimize_parser.add_argument("--seed", type=int, default=DEFAULT_SEED)
    optimize_parser.add_argument("--out", required=True)

    refine_parser = sub.add_parser("refine", help="run the per-key residual campaign")
    refine_parser.add_argument("--scan", required=True)
    refine_parser.add_argument("--base", required=True, help="winning calibration JSON")
    refine_parser.add_argument("--iterations", type=int, default=2000)
    refine_parser.add_argument("--seed", type=int, default=DEFAULT_SEED)
    refine_parser.add_argument("--out", required=True)

    emit_parser = sub.add_parser("emit", help="print the generated C++ curve header")
    emit_parser.add_argument("--calibration", required=True)

    args = parser.parse_args(argv)
    if args.command == "scan":
        document = scan(args.capture, args.preset, dry=not args.rig)
        with open(args.out, "w", encoding="utf-8") as handle:
            json.dump(document, handle, indent=1)
            handle.write("\n")
        print(f"scanned {len(document['keys'])} keys -> {args.out}")
    elif args.command == "optimize":
        levels = _load_scan(args.scan)
        document = optimize(levels, args.iterations, args.seed)
        os.makedirs(os.path.dirname(os.path.abspath(args.out)), exist_ok=True)
        with open(args.out, "w", encoding="utf-8") as handle:
            json.dump(document, handle, indent=1)
            handle.write("\n")
        print(
            f"{document['iterations']} iterations: score {document['initial_score']} -> "
            f"{document['best_score']}; parameters {document['best_parameters_db']}"
        )
    elif args.command == "refine":
        levels = _load_scan(args.scan)
        with open(args.base, "r", encoding="utf-8") as handle:
            base = json.load(handle)
        document = optimize_residual(levels, args.iterations, args.seed)
        document["base_parameters_db"] = base["best_parameters_db"]
        os.makedirs(os.path.dirname(os.path.abspath(args.out)), exist_ok=True)
        with open(args.out, "w", encoding="utf-8") as handle:
            json.dump(document, handle, indent=1)
            handle.write("\n")
        print(
            f"{document['iterations']} residual iterations: score {document['initial_score']} -> "
            f"{document['best_score']}"
        )
    else:
        with open(args.calibration, "r", encoding="utf-8") as handle:
            document = json.load(handle)
        parameters = document.get("base_parameters_db", document.get("best_parameters_db"))
        sys.stdout.write(_emit_header(parameters, document.get("residual_db")))
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
