"""Tests for the listening-pack generator."""

import os
import struct
import tempfile
import unittest

from tools import listening_pack as pack


class ListeningPackTests(unittest.TestCase):
    def test_variable_length(self):
        self.assertEqual(pack._variable_length(0), b"\x00")
        self.assertEqual(pack._variable_length(127), b"\x7f")
        self.assertEqual(pack._variable_length(128), b"\x81\x00")
        self.assertEqual(pack._variable_length(0x0FFFFFFF), b"\xff\xff\xff\x7f")

    def test_midi_file_is_a_valid_one_note_track(self):
        with tempfile.TemporaryDirectory() as work:
            path = os.path.join(work, "note.mid")
            pack.write_midi(path, 60, 100, pack.NOTE_OFF_FRAME)
            data = open(path, "rb").read()
        self.assertEqual(data[:4], b"MThd")
        self.assertEqual(struct.unpack(">I", data[4:8])[0], 6)
        fmt, tracks, division = struct.unpack(">HHH", data[8:14])
        self.assertEqual((fmt, tracks, division), (0, 1, 480))
        self.assertEqual(data[14:18], b"MTrk")
        self.assertIn(bytes((0x90, 60, 100)), data)
        self.assertIn(bytes((0x80, 60, 0)), data)
        self.assertTrue(data.endswith(b"\xff\x2f\x00"))

    def test_harness_embeds_manifest_and_survives_percent_signs(self):
        manifest = {
            "sample_rate": 48000,
            "entries": [{"id": "E1-pp-mark-i-dry", "kind": "note", "wav": "notes/x.wav"}],
            "pairs": pack.PAIRS,
        }
        text = pack.render_harness(manifest)
        self.assertIn("const MANIFEST =", text)
        self.assertIn('"id": "E1-pp-mark-i-dry"', text)
        self.assertIn("width:100%", text)
        self.assertNotIn("__MANIFEST__", text)

    def test_readme_states_that_the_pack_is_not_evidence_by_itself(self):
        text = pack.render_readme([
            {"id": "x", "kind": "note", "register": "E1", "velocity": "pp", "preset": "dry"}
        ])
        self.assertIn("does not establish realism by itself", text)


if __name__ == "__main__":
    unittest.main()
