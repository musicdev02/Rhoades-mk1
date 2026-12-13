"""Tests for the per-key voicing calibration tool."""

import math
import unittest

from tools import voice_calibration as calibration


class VoiceCalibrationTests(unittest.TestCase):
    def test_gain_curve_hits_control_points(self):
        parameters = [float(i) for i in range(calibration.CONTROL_POINTS)]
        self.assertAlmostEqual(calibration.gain_curve_db(parameters, calibration.MIN_MIDI), 0.0)
        self.assertAlmostEqual(calibration.gain_curve_db(parameters, calibration.MAX_MIDI), 8.0)
        midpoint = (calibration.MIN_MIDI + calibration.MAX_MIDI) // 2
        self.assertGreater(calibration.gain_curve_db(parameters, midpoint), 0.0)
        self.assertLess(calibration.gain_curve_db(parameters, midpoint), 8.0)

    def test_measure_pcm_recovers_level_and_centroid(self):
        rate = 8192
        frequency = 512.0
        samples = [0.25 * math.sin(math.tau * frequency * i / rate) for i in range(rate)]
        measured = calibration.measure_pcm(samples, rate)
        self.assertAlmostEqual(measured["centroid_hz"], frequency, delta=8.0)
        self.assertAlmostEqual(measured["level_db"], 20 * math.log10(0.25 / math.sqrt(2)), delta=0.5)
        self.assertLessEqual(measured["peak"], 0.26)

    def test_optimizer_improves_and_is_deterministic(self):
        # Synthetic 30 dB treble rolloff with a gentle curve.
        levels = [-0.5 * i - 0.01 * i * i for i in range(73)]
        first = calibration.optimize(levels, iterations=400, seed=7)
        second = calibration.optimize(levels, iterations=400, seed=7)
        self.assertLess(first["best_score"], first["initial_score"])
        self.assertEqual(first["best_parameters_db"], second["best_parameters_db"])
        self.assertEqual(len(first["history"]), 400)
        for value in first["best_parameters_db"]:
            self.assertGreaterEqual(value, calibration.GAIN_MIN_DB)
            self.assertLessEqual(value, calibration.GAIN_MAX_DB)

    def test_residual_optimizer_reduces_spread(self):
        levels = [-26.0 + 0.4 * math.sin(i * 0.3) for i in range(73)]
        levels[92 - 28] -= 12.0  # isolated top-octave null
        result = calibration.optimize_residual(levels, iterations=2000, seed=3)
        self.assertLess(result["best_score"], result["initial_score"])
        self.assertEqual(len(result["residual_db"]), calibration.RESIDUAL_POINTS)
        for value in result["residual_db"]:
            self.assertGreaterEqual(value, calibration.RESIDUAL_MIN_DB)
            self.assertLessEqual(value, calibration.RESIDUAL_MAX_DB)
        corrected = levels[92 - 28] + result["residual_db"][92 - 28]
        self.assertGreater(corrected, levels[92 - 28] + 2.0)

    def test_residual_rejects_wrong_key_count(self):
        with self.assertRaises(ValueError):
            calibration.optimize_residual([0.0] * 72, iterations=10)

    def test_emitted_header_contains_residual_sum(self):
        base = [0.0] * calibration.CONTROL_POINTS
        residual = [0.0] * calibration.RESIDUAL_POINTS
        header = calibration._emit_header(base, residual)
        self.assertIn("kMarkIVoiceResidualDb", header)
        self.assertIn("return base + kMarkIVoiceResidualDb", header)
        self.assertNotIn("kMarkIVoiceResidualDb", calibration._emit_header(base))

    def test_velocity_trim_shape(self):
        parameters = [8.0, 0.6, 0.75, 1.0]
        self.assertAlmostEqual(calibration.velocity_trim_db(parameters, 100, 1.0), 0.0)
        self.assertLess(calibration.velocity_trim_db(parameters, 28, 0.3), 0.0)
        self.assertGreater(calibration.velocity_trim_db(parameters, 100, 0.3), 0.0)
        self.assertGreater(calibration.velocity_trim_db(parameters, 100, 0.3),
                           calibration.velocity_trim_db(parameters, 100, 0.7))

    def test_velocity_trim_optimizer_improves_synthetic_scan(self):
        velocities = [32, 64, 96, 127]
        rows = []
        for key in range(73):
            levels = {}
            for velocity in velocities:
                treble = max(0, key - 40) * 0.35
                soft = (127 - velocity) / 127.0
                levels[str(velocity)] = -30.0 - treble * soft
            rows.append({"midi": 28 + key, "levels_db": levels})
        result = calibration.optimize_velocity_trim(rows, velocities, iterations=600, seed=5)
        self.assertLess(result["best_score"], result["initial_score"])
        self.assertGreater(result["parameters"]["lift_db"], 0.0)
        self.assertLessEqual(result["parameters"]["lift_db"], calibration.VELOCITY_TRIM_BOUNDS[0][1])

    def test_emitted_header_contains_velocity_trim(self):
        trim = {"lift_db": 8.0, "register_start": 0.6, "velocity_pivot": 0.8, "velocity_power": 1.0}
        header = calibration._emit_header([0.0] * calibration.CONTROL_POINTS,
                                          [0.0] * calibration.RESIDUAL_POINTS, trim)
        self.assertIn("mark_i_velocity_trim_db", header)
        self.assertIn("kMarkIVelocityTrimLiftDb", header)

    def test_optimizer_rejects_empty_input(self):
        with self.assertRaises(ValueError):
            calibration.optimize([], iterations=10)


if __name__ == "__main__":
    unittest.main()
