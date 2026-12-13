"""Build a human audition/listening pack for the Mark I engine.

Renders short notes across registers, velocities and factory presets, writes
matching MIDI and TSV event files, and produces a self-contained A/B HTML
harness. The audio is generated into a build directory and is intentionally
not committed; the harness and this generator are.

This tool cannot judge realism. It prepares the material for a human listener.

Usage:
    python3 tools/listening_pack.py \
        --capture build/rhodes_mark_i_capture \
        --standalone build/rhodes_mark_i_standalone \
        --out build/listening-pack
"""

from __future__ import annotations

import argparse
import csv
import hashlib
import html
import json
import os
import struct
import subprocess

SAMPLE_RATE = 48000
NOTE_FRAMES = 57600  # 1.2 s
NOTE_OFF_FRAME = 43200  # 0.9 s

REGISTERS = [("E1", 28), ("C4", 60), ("C6", 84), ("E7", 100)]
VELOCITIES = [("pp", 32), ("mf", 80), ("ff", 120)]
PRESETS = [("mark-i-dry", 0, True), ("suitcase", 0, False), ("ballad", 3, False)]
PHRASES = [("mark-i-dry", 0, True), ("suitcase", 0, False), ("ballad", 3, False)]

PAIRS = [
    ("velocity", "Same key, soft vs hard: does the timbre open up naturally?"),
    ("register", "Same velocity, bass vs treble: is the character consistent?"),
    ("preset", "Same note, dry vs Suitcase: does the rig sound like a Rhodes?"),
]


def _variable_length(value: int) -> bytes:
    if value < 0:
        raise ValueError("negative delta")
    buffer = [value & 0x7F]
    value >>= 7
    while value:
        buffer.append((value & 0x7F) | 0x80)
        value >>= 7
    return bytes(reversed(buffer))


def write_midi(path: str, note: int, velocity: int, duration_frames: int,
               ticks_per_second: int = 960) -> None:
    """Write a one-note standard MIDI file (format 0, 480 PPQ at 120 BPM)."""
    onset = max(1, int(round(NOTE_OFF_FRAME / SAMPLE_RATE * ticks_per_second)))
    length = max(1, int(round(duration_frames / SAMPLE_RATE * ticks_per_second)))
    track = bytearray()
    track += _variable_length(0) + b"\xff\x51\x03" + (500000).to_bytes(3, "big")
    track += _variable_length(0) + bytes((0x90, note, velocity))
    track += _variable_length(onset) + bytes((0x80, note, 0))
    track += _variable_length(length) + b"\xff\x2f\x00"
    with open(path, "wb") as handle:
        handle.write(b"MThd" + struct.pack(">IHHH", 6, 0, 1, 480))
        handle.write(b"MTrk" + struct.pack(">I", len(track)) + bytes(track))


def write_events(path: str, note: int, velocity: int) -> None:
    with open(path, "w", encoding="ascii") as handle:
        handle.write(f"0\t144\t{note}\t{velocity}\n")
        handle.write(f"{NOTE_OFF_FRAME}\t128\t{note}\t0\n")


def sha256(path: str) -> str:
    digest = hashlib.sha256()
    with open(path, "rb") as handle:
        for chunk in iter(lambda: handle.read(1 << 20), b""):
            digest.update(chunk)
    return digest.hexdigest()


def render_note(capture: str, out: str, note: int, velocity: int, preset: int, dry: bool) -> None:
    events = out + ".tsv"
    write_events(events, note, velocity)
    command = [capture, events, str(NOTE_FRAMES), out, "--preset", str(preset)]
    if dry:
        command.append("--dry")
    subprocess.run(command, check=True, capture_output=True)
    os.unlink(events)


def render_phrase(standalone: str, out: str, preset: int) -> None:
    subprocess.run([standalone, "--render-demo", out, "--preset", str(preset)],
                   check=True, capture_output=True)


def build_pack(capture: str, standalone: str | None, out: str) -> dict:
    os.makedirs(os.path.join(out, "notes"), exist_ok=True)
    os.makedirs(os.path.join(out, "midi"), exist_ok=True)
    entries = []
    for register_name, note in REGISTERS:
        for velocity_name, velocity in VELOCITIES:
            for preset_name, preset, dry in PRESETS:
                stem = f"{register_name}-{velocity_name}-{preset_name}"
                wav = os.path.join(out, "notes", stem + ".wav")
                render_note(capture, wav, note, velocity, preset, dry)
                midi = os.path.join(out, "midi", stem + ".mid")
                write_midi(midi, note, velocity, NOTE_OFF_FRAME)
                entries.append({
                    "id": stem,
                    "kind": "note",
                    "register": register_name,
                    "velocity": velocity_name,
                    "preset": preset_name,
                    "note": note,
                    "midi_velocity": velocity,
                    "wav": os.path.relpath(wav, out),
                    "midi": os.path.relpath(midi, out),
                    "sha256": sha256(wav),
                })
    if standalone:
        os.makedirs(os.path.join(out, "phrases"), exist_ok=True)
        for preset_name, preset, _dry in PHRASES:
            wav = os.path.join(out, "phrases", f"demo-{preset_name}.wav")
            render_phrase(standalone, wav, preset)
            entries.append({
                "id": f"demo-{preset_name}",
                "kind": "phrase",
                "register": "full",
                "velocity": "performance",
                "preset": preset_name,
                "note": 0,
                "midi_velocity": 0,
                "wav": os.path.relpath(wav, out),
                "midi": "",
                "sha256": sha256(wav),
            })
    with open(os.path.join(out, "manifest.csv"), "w", newline="", encoding="utf-8") as handle:
        writer = csv.DictWriter(handle, fieldnames=list(entries[0]))
        writer.writeheader()
        writer.writerows(entries)
    manifest = {"sample_rate": SAMPLE_RATE, "entries": entries, "pairs": PAIRS}
    with open(os.path.join(out, "manifest.json"), "w", encoding="utf-8") as handle:
        json.dump(manifest, handle, indent=1)
        handle.write("\n")
    with open(os.path.join(out, "index.html"), "w", encoding="utf-8") as handle:
        handle.write(render_harness(manifest))
    with open(os.path.join(out, "README.md"), "w", encoding="utf-8") as handle:
        handle.write(render_readme(entries))
    return manifest


def render_harness(manifest: dict) -> str:
    data = json.dumps(manifest).replace("</", "<\\/")
    return """<!doctype html>
<html lang="en"><head><meta charset="utf-8">
<title>Rhodes Mark I listening test</title>
<style>
body{font:15px/1.45 system-ui,sans-serif;background:#141210;color:#ece5d8;margin:0;padding:24px}
main{max-width:980px;margin:auto}h1{font-weight:600;color:#e8c987}h2{font-weight:500;color:#cbbfa9;margin-top:28px}
select,input,button,textarea{font:inherit;background:#211d19;color:#ece5d8;border:1px solid #4a4136;border-radius:6px;padding:7px 10px}
button{cursor:pointer}button:hover{border-color:#b99a62}
.row{display:flex;gap:12px;align-items:center;flex-wrap:wrap;margin:10px 0}
table{border-collapse:collapse;width:100%;margin-top:8px}td,th{border-bottom:1px solid #332c25;padding:6px;text-align:left;font-size:13px}
.small{color:#a99d8b;font-size:13px}.pair{background:#1c1916;border:1px solid #3a322a;border-radius:10px;padding:14px;margin:12px 0}
.a{color:#9fd08a}.b{color:#8fb9dc}
</style></head><body><main>
<h1>Rhodes Mark I &mdash; listening test</h1>
<p class="small">Generated from the current engine. Listen with good headphones or monitors at a comfortable level.
Vote blind if you can: labels are hidden until you choose.</p>
<div class="pair">
  <h2>Free audition</h2>
  <div class="row">
    <label>A <select id="pick-a"></select></label>
    <label>B <select id="pick-b"></select></label>
  </div>
  <div class="row">
    <button onclick="play('a')">Play A</button>
    <button onclick="play('b')">Play B</button>
    <button onclick="play('both')">A then B</button>
  </div>
  <audio id="audio" controls></audio>
</div>
<div class="pair">
  <h2>Blind preference</h2>
  <p class="small" id="prompt"></p>
  <div class="row">
    <button onclick="vote('a')">A sounds more realistic</button>
    <button onclick="vote('b')">B sounds more realistic</button>
    <button onclick="vote('tie')">Tie / unsure</button>
    <button onclick="nextPair()">Next pair</button>
  </div>
  <p id="reveal" class="small"></p>
  <textarea id="comment" rows="2" placeholder="What stood out? (optional)" style="width:100%"></textarea>
</div>
<div class="pair">
  <h2>Export</h2>
  <div class="row"><button onclick="exportCsv()">Download ratings CSV</button>
  <button onclick="localStorage.clear();location.reload()">Clear session</button></div>
  <table id="results"><thead><tr><th>Pair</th><th>Choice</th><th>Comment</th></tr></thead><tbody></tbody></table>
</div>
</main><script>
const MANIFEST = __MANIFEST__;
const entries = MANIFEST.entries;
const storageKey = 'rhodes-listening-votes';
const votes = JSON.parse(localStorage.getItem(storageKey) || '[]');
const audio = document.getElementById('audio');
let current = null;
let pair = null;
function fill(select, list) {
  for (const e of list) {
    const option = document.createElement('option');
    option.value = e.id; option.textContent = e.id;
    select.appendChild(option);
  }
}
const pickA = document.getElementById('pick-a'), pickB = document.getElementById('pick-b');
fill(pickA, entries); fill(pickB, entries);
pickA.value = entries[0].id; pickB.value = entries[Math.min(1, entries.length - 1)].id;
function byId(id) { return entries.find(e => e.id === id); }
function play(which) {
  const a = byId(pickA.value), b = byId(pickB.value);
  if (which === 'a') { audio.src = a.wav; audio.play(); }
  else if (which === 'b') { audio.src = b.wav; audio.play(); }
  else { audio.src = a.wav; audio.play(); audio.onended = () => { audio.onended = null; audio.src = b.wav; audio.play(); }; }
}
function nextPair() {
  const kind = MANIFEST.pairs[Math.floor(Math.random() * MANIFEST.pairs.length)];
  let pool = entries.filter(e => e.kind === 'note');
  let a, b, prompt;
  if (kind[0] === 'velocity') {
    const key = pool[Math.floor(Math.random() * pool.length)];
    a = key; b = pool.find(e => e.register === key.register && e.preset === key.preset && e.velocity !== key.velocity) || key;
    prompt = kind[1];
  } else if (kind[0] === 'register') {
    const key = pool[Math.floor(Math.random() * pool.length)];
    a = key; b = pool.find(e => e.velocity === key.velocity && e.preset === key.preset && e.register !== key.register) || key;
    prompt = kind[1];
  } else {
    const key = pool[Math.floor(Math.random() * pool.length)];
    a = key; b = pool.find(e => e.register === key.register && e.velocity === key.velocity && e.preset !== key.preset) || key;
    prompt = kind[1];
  }
  const flip = Math.random() < 0.5;
  pair = {kind: kind[0], a: flip ? b : a, b: flip ? a : b};
  pickA.value = pair.a.id; pickB.value = pair.b.id;
  document.getElementById('prompt').textContent = prompt + ' (listen blind, then vote)';
  document.getElementById('reveal').textContent = '';
}
function vote(choice) {
  if (!pair) { nextPair(); return; }
  const record = {kind: pair.kind, a: pair.a.id, b: pair.b.id, choice,
                  comment: document.getElementById('comment').value};
  votes.push(record); localStorage.setItem(storageKey, JSON.stringify(votes));
  document.getElementById('reveal').textContent =
    'A = ' + pair.a.id + '   B = ' + pair.b.id;
  document.getElementById('comment').value = '';
  renderResults();
}
function renderResults() {
  const body = document.querySelector('#results tbody');
  body.innerHTML = '';
  for (const v of votes) {
    const tr = document.createElement('tr');
    for (const value of [v.kind + ': ' + v.a + ' vs ' + v.b, v.choice, v.comment]) {
      const td = document.createElement('td'); td.textContent = value; tr.appendChild(td);
    }
    body.appendChild(tr);
  }
}
function exportCsv() {
  const lines = ['kind,a,b,choice,comment'];
  for (const v of votes) {
    lines.push([v.kind, v.a, v.b, v.choice, (v.comment || '').replaceAll('"', '""')].map(x => '"' + x + '"').join(','));
  }
  const blob = new Blob([lines.join('\\n')], {type: 'text/csv'});
  const link = document.createElement('a');
  link.href = URL.createObjectURL(blob); link.download = 'rhodes-listening-votes.csv'; link.click();
}
nextPair(); renderResults();
</script></body></html>
""".replace("__MANIFEST__", data)


def render_readme(entries: list[dict]) -> str:
    lines = [
        "# Mark I listening pack",
        "",
        "Generated by `tools/listening_pack.py`. The WAVs are build artifacts and are not committed.",
        "",
        "## How to listen",
        "",
        "1. Open `index.html` in a browser and use good headphones or monitors at a moderate level.",
        "2. Use **Free audition** to compare any two renders (same note at different velocities, registers or presets).",
        "3. Use **Blind preference**: it hides the labels, plays a pair and records your vote in the browser.",
        "4. Export the ratings CSV when done. That CSV is the actual human evidence.",
        "",
        "The MIDI files in `midi/` match the rendered notes and can be dropped into a DAW to drive the VST3 instead.",
        "",
        "## Contents",
        "",
        f"- {len(entries)} renders, listed with SHA-256 hashes in `manifest.csv`.",
        "- Registers: E1, C4, C6, E7; velocities: pp, mf, ff; presets: dry Mark I, Suitcase, Ballad.",
        "- Phrases are full-performance demos from the standalone renderer.",
        "",
        "This pack prepares a listening test; it does not establish realism by itself.",
        "",
    ]
    return "\n".join(lines)


def main(argv: list[str] | None = None) -> int:
    parser = argparse.ArgumentParser(description=__doc__.splitlines()[0])
    parser.add_argument("--capture", default="build/rhodes_mark_i_capture")
    parser.add_argument("--standalone", default="build/rhodes_mark_i_standalone")
    parser.add_argument("--out", default="build/listening-pack")
    args = parser.parse_args(argv)
    manifest = build_pack(args.capture, args.standalone, args.out)
    print(f"wrote {len(manifest['entries'])} renders and index.html -> {args.out}")
    return 0


if __name__ == "__main__":
    raise SystemExit(main())
