#!/usr/bin/env python3
# SPDX-License-Identifier: AGPL-3.0-only
"""Behaviour tests for juce-oracle, one function per ctest test (named b<N>_...).

usage: oracle_tests.py <test-name> <path-to-juce-oracle> <work-dir> [scenarios-dir]
Exit 0 pass, 1 fail, 77 skipped."""
import hashlib
import json
import math
import os
import shutil
import struct
import subprocess
import sys
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parent.parent
FIXTURES = ROOT / "tests" / "fixtures"
sys.path.insert(0, str(ROOT / "scripts"))
import publish_release  # noqa: E402
import scenario_set_hash  # noqa: E402
import verify_output  # noqa: E402

SKIP = 77


class Failure(Exception):
    pass


def check(condition, message):
    if not condition:
        raise Failure(message)


class Ctx:
    def __init__(self, exe: Path, work: Path, scenarios: Path | None):
        self.exe, self.work, self.scenarios = exe, work, scenarios

    def run(self, *args, expect_code=0, env=None):
        p = subprocess.run([str(self.exe), *map(str, args)], capture_output=True, text=True, encoding="utf-8",
                           env={**os.environ, **(env or {})})
        check(p.returncode == expect_code,
              f"{args}: exit {p.returncode}, expected {expect_code}\nstdout:{p.stdout}\nstderr:{p.stderr}")
        return p

    def fresh(self, name) -> Path:
        d = self.work / name
        shutil.rmtree(d, ignore_errors=True)
        return d

    def run_fixtures(self, name, *extra, expect_code=0) -> tuple[Path, dict]:
        out = self.fresh(name)
        self.run("run-all", FIXTURES / "scenarios", "--out", out, *extra, expect_code=expect_code)
        return out, json.loads((out / "manifest.json").read_text(encoding="utf-8"))


def by_id(manifest):
    return {e["id"]: e for e in manifest["scenarios"]}


# --- B1: the runner builds against JUCE 9.0.4 ---------------------------------------------------

def b1_runner_reports_juce_9_0_4(c: Ctx):
    info = json.loads(c.run("version").stdout)
    check(info["juce"]["version"] == "JUCE v9.0.4", f"linked JUCE reports {info['juce']['version']}")
    check(info["juce"]["commit"] == "3fb5cbc0340758596dac39f7c8de47d562b4896e", "wrong pinned commit")


def b1_lists_supported_kinds(c: Ctx):
    kinds = {k["prefix"]: k for k in json.loads(c.run("kinds").stdout)}
    check("state/value_tree/listener" in kinds, f"kinds: {sorted(kinds)}")
    check(kinds["state/value_tree/listener"]["outputs"] == ["result.json"], "listener kind outputs")
    for prefix in ("maths/big_integer", "formats/wav", "formats/aiff", "formats/flac", "crypto/blow_fish",
                   "crypto/rsa_key", "unlock/key_file", "formats/mp3", "midi/midi_file", "midi/ump",
                   "gfx/colours", "formats/opus",
                   "formats/ogg", "formats/manager", "formats/sampler", "gfx/images", "gfx/paths"):
        check(prefix in kinds, f"{prefix} missing from {sorted(kinds)}")


def b1_cli_usage_errors_exit_2(c: Ctx):
    c.run(expect_code=2)
    c.run("bogus", expect_code=2)
    c.run("run-all", FIXTURES / "scenarios", expect_code=2)  # no --out
    c.run("run", c.work / "missing.json", "--out", c.work / "x", expect_code=2)


# --- B2: scenarios in, outputs and a hashed manifest out ----------------------------------------

def b2_value_tree_listener_fixtures_run(c: Ctx):
    out, manifest = c.run_fixtures("b2_listener")
    entries = by_id(manifest)
    ok = entries["state/value_tree/listener/fixture_ancestors_hear_property_changes"]
    check(ok["status"] == "pass", f"fixture should pass: {ok}")
    result = json.loads((out / ok["outputs"][0]["path"]).read_text(encoding="utf-8"))
    heard = {(o["listener"], o["callback"], o["tree"], o["property"]) for o in result["observed"]}
    check(("onTop", "valueTreePropertyChanged", "kid", "gain") in heard, f"observed {result['observed']}")
    check(result["check"]["status"] == "pass", "check block")

    bad = entries["state/value_tree/listener/fixture_expectation_mismatch"]
    check(bad["status"] == "fail", f"mismatch fixture should be fail: {bad}")
    result = json.loads((out / bad["outputs"][0]["path"]).read_text(encoding="utf-8"))
    check(result["observed"] == [] and result["check"]["unmatched_expected"] == [0], f"{result}")


def observed(out: Path, entry: dict) -> list:
    check(entry["status"] == "pass", f"{entry}")
    return json.loads((out / next(o["path"] for o in entry["outputs"] if o["path"].endswith("/result.json"))).read_text(encoding="utf-8"))["observed"]


def write_scenario(root: Path, scenario: dict) -> Path:
    path = root / (scenario["id"] + ".json")
    path.parent.mkdir(parents=True, exist_ok=True)
    path.write_text(json.dumps(scenario), encoding="utf-8")
    return path


def b2_big_integer_records_every_step(c: Ctx):
    out, manifest = c.run_fixtures("b2_big_integer")
    steps = observed(out, by_id(manifest)["maths/big_integer/fixture_operations"])
    results = [s["result"] for s in steps]
    # Negative operands are the numbers written in the scenario: 5 + -255, -255 / 7 and so on.
    check(results == ["-fa", ["-24", "-3"], -1, True, -255, False, "7", "ff5", "-000255", "ff", "ff", "102", "3", "1"],
          f"{results}")


def b2_big_integer_steps_that_never_return_time_out(c: Ctx):
    scenario = {"id": "maths/big_integer/endless", "values": {"a": {"base": 10, "text": "12"},
                                                                "b": {"base": 10, "text": "-9"}},
                "steps": [{"op": "findGreatestCommonDivisor", "args": ["a", "b"]},
                          {"op": "findGreatestCommonDivisor", "args": ["a", "a"]}]}
    src = write_scenario(c.fresh("b2_endless_src"), scenario)
    out = c.fresh("b2_endless")
    c.run("run", src, "--out", out, env={"JUCE_ORACLE_TEST_STEP_LIMIT_MS": "3000"})
    steps = observed(out, json.loads((out / "manifest.json").read_text())["scenarios"][0])
    check(steps[0].get("timed_out") is True and "result" not in steps[0], f"{steps[0]}")
    check(steps[1]["result"] == "c", f"{steps[1]}")


def b2_wav_reads_built_files_and_writes(c: Ctx):
    out, manifest = c.run_fixtures("b2_wav_format")
    pcm16, cut, written = observed(out, by_id(manifest)["formats/wav/fixture_read_and_write"])
    check(pcm16["read"]["samples_f32"] == [[0.5, -0.5]] and pcm16["read"]["sample_rate"] == 8000, f"{pcm16}")
    check(cut["read"] == {"opened": False}, f"{cut}")
    file = bytes.fromhex(written["file_hex"])
    check(file[:4] == b"RIFF" and struct.unpack_from("<I", file, 4)[0] == len(file) - 8, "written RIFF header")
    check(written["read"]["samples_f32"] == [[0.5, -0.5], [0.25, -1.0]], f"{written['read']}")
    check(written["read"]["metadata_values"]["INAM"] == "Title", f"{written['read']['metadata_values']}")


def b2_aiff_writes_and_records_requested_fields(c: Ctx):
    out, manifest = c.run_fixtures("b2_aiff")
    (step,) = observed(out, by_id(manifest)["formats/aiff/fixture_write"])
    check(step["read"]["samples_f32"] == [[0.5, -0.5, 0.25, -1.0]] and "channel_layout" not in step["read"], f"{step}")
    meta = step["read"]["metadata_values"]
    check(meta["CueLabel0Text"] == "start" and meta["CueNote0Text"] == "c", f"{meta}")
    # The loop ends at a position without a cue, so it gets a marker of its own.
    check((meta["Loop0EndIdentifier"], meta["Cue1Identifier"], meta["Cue1Offset"]) == ("2", "2", "3"), f"{meta}")
    check(step["text_without_a_key"] == ["title"], f"{step}")


def b2_truncated_audio_is_reproducible(c: Ctx):
    # Four 16-bit samples are declared, but the file ends inside the third.
    comm = b"COMM" + struct.pack(">IhIh", 18, 1, 4, 16) + bytes.fromhex("400eac44000000000000")
    body = b"AIFF" + comm + b"SSND" + struct.pack(">III", 16, 0, 0) + bytes.fromhex("4000c0007f")
    sid = "formats/aiff/truncated"
    src = write_scenario(c.fresh("b2_truncated_src"), {
        "id": sid, "op": "read", "input_hex": (b"FORM" + struct.pack(">I", len(body)) + body).hex(),
        "record": ["opened", "samples_f32"]})
    others = sorted((FIXTURES / "scenarios" / "formats").rglob("*.json"))
    results = []
    # MALLOC_PERTURB_ changes what fresh memory holds with glibc, and does nothing elsewhere.
    for name, files, perturb in (("alone", [src], "0"), ("after", [*others, src], "0"), ("perturbed", [src], "170")):
        out = c.fresh("b2_truncated_" + name)
        c.run("run", *files, "--out", out, env={"MALLOC_PERTURB_": perturb})
        results.append((out / "scenarios" / sid / "result.json").read_bytes())
    check(len(set(results)) == 1, f"{results}")
    read = json.loads(results[0])["observed"][0]["read"]
    # What JUCE made from uninitialised memory is null, and counted.
    check(0 < read["samples_f32"][0].count(None) == read["undetermined_samples"], f"{read}")


def constant_flac(value: int, frames: int) -> bytes:
    """A one-frame mono 16-bit 44.1 kHz FLAC file holding one constant subframe."""
    def crc(data, poly, bits):
        reg = 0
        for byte in data:
            reg ^= byte << (bits - 8)
            for _ in range(8):
                reg = ((reg << 1) ^ (poly if reg >> (bits - 1) else 0)) & ((1 << bits) - 1)
        return reg.to_bytes(bits // 8, "big")

    info = struct.pack(">HH", frames, frames) + bytes(6)
    info += ((44100 << 44) | (0 << 41) | (15 << 36) | frames).to_bytes(8, "big") + bytes(16)
    header = bytes([0xFF, 0xF8, 0x69, 0x08, 0x00, frames - 1])
    frame = header + crc(header, 0x07, 8) + b"\x00" + struct.pack(">h", value)
    return b"fLaC" + bytes([0x80, 0, 0, 34]) + info + frame + crc(frame, 0x8005, 16)


def b2_flac_reads_files_beside_the_scenario(c: Ctx):
    src = c.fresh("b2_flac_src")
    step = {"op": "read", "file": "inputs/constant.flac", "ranges": [[0, 4], [-2, 4], [30, 4]]}
    write_scenario(src, {"id": "formats/flac/constant", "steps": [step]})
    write_scenario(src, {"id": "formats/flac/missing", "steps": [{**step, "file": "inputs/missing.flac"}]})
    write_scenario(src, {"id": "formats/flac/outside", "steps": [{**step, "file": "inputs/../../secret.flac"}]})
    data = constant_flac(8192, 32)
    (src / "formats/flac/inputs").mkdir()
    (src / "formats/flac/inputs/constant.flac").write_bytes(data)
    out = c.fresh("b2_flac")
    c.run("run-all", src, "--out", out, expect_code=1)
    entries = by_id(json.loads((out / "manifest.json").read_text()))
    (read,) = observed(out, entries["formats/flac/constant"])
    check(read["file_sha256"] == hashlib.sha256(data).hexdigest(), f"{read}")
    check([r["samples_f32"] for r in read["read"]["ranges"]] ==
          [[[0.25] * 4], [[0, 0, 0.25, 0.25]], [[0.25, 0.25, 0, 0]]], f"{read}")
    check(entries["formats/flac/missing"]["status"] == entries["formats/flac/outside"]["status"] == "error", f"{entries}")


def b2_mp3_reads_files_beside_the_scenario(c: Ctx):
    root = c.fresh("b2_mp3_src")
    src = write_scenario(root, {"id": "formats/mp3/silence", "steps": [
        {"op": "read", "file": "inputs/silence.mp3", "ranges": [[100, 3]]}]})
    (src.parent / "inputs").mkdir()
    # Frames of 128 kb/s mono at 44.1 kHz with nothing in them: 417 bytes, 1152 samples each.
    (src.parent / "inputs" / "silence.mp3").write_bytes((bytes.fromhex("fffb90c0") + bytes(413)) * 10)
    out = c.fresh("b2_mp3")
    c.run("run", src, "--out", out)
    (step,) = observed(out, json.loads((out / "manifest.json").read_text())["scenarios"][0])
    read = step["read"]
    check((read["sample_rate"], read["num_channels"], read["length_in_samples"]) == (44100, 1, 11520), f"{read}")
    check(read["ranges"][0]["samples_f32"] == [[0.0, 0.0, 0.0]], f"{read}")


def b2_midi_files_are_read_and_written(c: Ctx):
    out, manifest = c.run_fixtures("b2_midi_file")
    note, bad, written = observed(out, by_id(manifest)["midi/midi_file/fixture_read_and_write"])
    read = note["with_note_offs"]
    check(read["tracks"] == [[[0.0, "903c64", 1], [96.0, "903c00"], [96.0, "ff2f00"]]], f"{read}")
    check((read["type"], read["time_format"], read["seconds"]) == (0, 96, [[0.0, 0.5, 0.5]]), f"{read}")
    check(not bad["with_note_offs"]["ok"] and bad["with_note_offs"]["type"] is None, f"{bad}")
    check(bytes.fromhex(written["hex"])[8:14] == bytes.fromhex("00010001e728"), f"{written}")


def b2_ump_conversions_are_recorded(c: Ctx):
    out, manifest = c.run_fixtures("b2_ump")
    cases = observed(out, by_id(manifest)["midi/ump/fixture_conversions"])
    check([s.get("packets") for s in cases[:3]] == [[["40903c00", "ffff0000"]], [["20903c40"]], [["22903c64"]]], f"{cases}")
    check(cases[3]["bytes_by_group"] == {"0": "f00102f7", "5": "f009f7"}, f"{cases}")


def b2_opus_writes_the_tone(c: Ctx):
    step = {"op": "write", "sample_rate": 48000, "channels": 1, "frames": 9600, "quality": 5}
    src = write_scenario(c.fresh("b2_opus_src"), {"id": "formats/opus/tone", "steps": [step, {**step, "quality": 999}]})
    out = c.fresh("b2_opus")
    c.run("run", src, "--out", out)
    written, unlisted = observed(out, json.loads((out / "manifest.json").read_text())["scenarios"][0])
    read = written["read"]
    check(read["sample_rate"] == 48000 and read["num_channels"] == 1, f"{ {k: v for k, v in read.items() if k != 'samples_f32'} }")
    # Lossy, so only roughly the tone: 0.5 * sin at 300 Hz, away from the ends.
    worst = max(abs(s - 0.5 * math.sin(2 * math.pi * 300 * i / 48000))
                for i, s in enumerate(read["samples_f32"][0]) if 2000 <= i < 7600)
    check(worst < 0.05, f"off by {worst}")
    check(unlisted["quality_supported"] is False and "read" not in unlisted, f"{unlisted}")


def run_one(c: Ctx, name: str, scenario: dict, inputs: dict = {}, env=None):
    """Runs one scenario with files beside it; returns its output directory, manifest entry and observations."""
    src = write_scenario(c.fresh(f"{name}_src"), scenario)
    for file, data in inputs.items():
        (src.parent / "inputs").mkdir(exist_ok=True)
        (src.parent / "inputs" / file).write_bytes(data)
    out = c.fresh(name)
    c.run("run", src, "--out", out, env=env)
    entry = json.loads((out / "manifest.json").read_text())["scenarios"][0]
    return out / "scenarios" / scenario["id"], entry, observed(out, entry)


def wav16(channels: list, rate: int) -> bytes:
    frames = b"".join(struct.pack(f"<{len(channels)}h", *f) for f in zip(*channels))
    n = len(channels)
    return (b"RIFF" + struct.pack("<I", 36 + len(frames)) + b"WAVEfmt " + struct.pack("<IHHIIHH", 16, 1, n, rate, rate * n * 2, n * 2, 16)
            + b"data" + struct.pack("<I", len(frames)) + frames)


def b2_ogg_keeps_the_file_it_wrote(c: Ctx):
    step = {"op": "write", "sample_rate": 44100, "channels": 1, "frames": 6000, "quality": 8}
    out, entry, (written,) = run_one(c, "b2_ogg", {"id": "formats/ogg/tone", "steps": [step]})
    check(written["read"]["length_in_samples"] == 6000, f"{written['read']['length_in_samples']}")
    worst = max(abs(s - 0.5 * math.sin(2 * math.pi * 1000 * i / 44100)) for i, s in enumerate(written["read"]["samples_f32"][0]))
    check(worst < 0.05, f"off by {worst}")
    # The file is there for SYRP to decode, but has a random number in it, so only its presence is compared.
    check((out / written["written_file"]).read_bytes()[:4] == b"OggS", "not an Ogg file")
    varies = {o["path"].rsplit("/", 1)[1]: o.get("varies_by_run", False) for o in entry["outputs"]}
    check(varies == {"written_0.ogg": True, "result.json": False}, f"{varies}")


def b2_format_manager_opens_by_path_and_stream(c: Ctx):
    data = wav16([[0, 8192, 16384, -16384]], 48000)
    steps = [{"op": "open", "file": "inputs/a.wav", "via": "path"}, {"op": "open", "file": "inputs/a.aiff", "via": "path"},
             {"op": "open", "file": "inputs/a.aiff", "via": "stream"},
             {"op": "subsection", "file": "inputs/a.wav", "start": 1, "length": 2, "ranges": [[-1, 4]]}]
    _, _, seen = run_one(c, "b2_manager", {"id": "formats/manager/open", "steps": steps}, {"a.wav": data, "a.aiff": data})
    # A path is matched by its extension, so no format takes this one, except on macOS: JUCE registers its Core Audio
    # format there too, and that opens AIFF names by content.
    by_wrong_name = "CoreAudio supported file" if sys.platform == "darwin" else None
    check([s.get("format_name") for s in seen[:3]] == ["WAV file", by_wrong_name, "WAV file"], f"{seen[:3]}")
    check([s["read"]["opened"] for s in seen[:3]] == [True, by_wrong_name is not None, True], f"{seen[:3]}")
    section = seen[3]["read"]
    check(section["length_in_samples"] == 2 and section["ranges"][0]["samples_f32"] == [[0, 0.25, 0.5, 0]], f"{section}")


def b2_sampler_renders_notes(c: Ctx):
    sound = {"file": "inputs/a.wav", "notes": [60, 60], "root": 60, "attack": 0, "release": 0, "max_seconds": 1}
    step = {"op": "render", "sounds": [sound], "voices": 1, "sample_rate": 48000, "outputs": 2, "frames": 8, "block": 5}
    _, _, seen = run_one(c, "b2_sampler", {"id": "formats/sampler/notes", "steps": [
        {**step, "events": [[2, "on", 60, 0.75]]}, {**step, "events": [[0, "on", 61, 1]]}]}, {"a.wav": wav16([[16384] * 64], 48000)})
    # Exactly at its frame and at its velocity, on both outputs; a note no sound has is silent.
    check(seen[0]["samples_f32"] == [[0, 0] + [0.375] * 6] * 2, f"{seen[0]['samples_f32']}")
    check(seen[1]["samples_f32"] == [[0] * 8] * 2, f"{seen[1]['samples_f32']}")


def b2_images_are_decoded_and_filtered(c: Ctx):
    def chunk(kind: bytes, body: bytes) -> bytes:
        return struct.pack(">I", len(body)) + kind + body + struct.pack(">I", zlib.crc32(kind + body))
    png = (b"\x89PNG\r\n\x1a\n" + chunk(b"IHDR", struct.pack(">IIBBBBB", 2, 1, 8, 2, 0, 0, 0))
           + chunk(b"IDAT", zlib.compress(bytes([0, 255, 0, 0, 0, 0, 0]))) + chunk(b"IEND", b""))
    source = {"width": 3, "height": 2, "format": "argb", "fill": [{"rect": [0, 0, 1, 1], "argb": "ff102030"}]}
    _, _, seen = run_one(c, "b2_images", {"id": "gfx/images/all", "steps": [
        {"op": "decode", "file": "inputs/a.png"}, {"op": "decode", "file": "inputs/b.png"},
        {"op": "convolve", "size": 3, "values": [[0, 0, 0], [0, 1, 0], [0, 0, 0]], "source": source},
        {"op": "effect", "effect": "drop_shadow", "colour": "ff000000", "radius": 0, "offset": [1, 1], "source": source}]},
        {"a.png": png, "b.png": b"not an image"})
    check(seen[0]["rows"] == ["ffff0000 ff000000"], f"{seen[0]}")
    check(seen[1]["loaded"] is False and "rows" not in seen[1], f"{seen[1]}")
    check(seen[2]["rows"] == ["ff102030 00000000 00000000", "00000000 00000000 00000000"], f"{seen[2]}")
    check(seen[3]["rows"] == ["ff102030 00000000 00000000", "00000000 ff000000 00000000"], f"{seen[3]}")


def b2_paths_are_flattened_and_stroked(c: Ctx):
    line = [{"call": "startNewSubPath", "args": [10, 20]}, {"call": "lineTo", "args": [40, 20]}]
    stroke = {"path": "line", "thickness": 4, "joint": "mitered", "cap": "butt"}
    _, _, seen = run_one(c, "b2_paths", {"id": "gfx/paths/all", "scales": [1, 2], "paths": {"line": line},
                                         "shapes": [{"name": "triangle", "calls": [{"call": "addTriangle", "args": [0, 0, 8, 0, 0, 8]}]}],
                                         "strokes": [{**stroke, "name": "plain"}, {**stroke, "name": "endless", "dashes": [0, 0]}]},
                         env={"JUCE_ORACLE_TEST_STEP_LIMIT_MS": "1000"})
    check([(s["path"], s.get("stroke"), s["scale"]) for s in seen] == [
        ("triangle", None, 1), ("triangle", None, 2), ("line", "plain", 1), ("line", "plain", 2),
        ("line", "endless", 1), ("line", "endless", 2)], f"{seen}")
    check(seen[1]["lines"] == [[0, 0, 16, 0, 0], [16, 0, 0, 16, 0], [0, 16, 0, 0, 1]], f"{seen[1]}")
    corners = {(x, y) for l in seen[2]["lines"] for x, y in (l[:2], l[2:4])}
    check(corners == {(10, 18), (40, 18), (40, 22), (10, 22)}, f"{seen[2]}")
    # JUCE does not come back from dashes that have no length.
    check(all(s.get("timed_out") is True and "lines" not in s for s in seen[4:]), f"{seen[4:]}")


def b2_state_formats_are_written_and_read(c: Ctx):
    values = [["i", {"int": -5}], ["l", {"int64": "9007199254740993"}], ["d", {"double": "3fb999999999999a"}],
              ["s", {"string": "\u00e9\U0001f39b"}], ["b", {"binary": "00ff"}], ["a", {"array": [{"bool": True}, {"void": True}]}]]
    write = {"op": "write_tree", "name": "tree", "nodes": [{"type": "T", "sets": [["gone", {"int": 1}], *values, ["gone"]]},
                                                          {"type": "C", "parent": 0}]}
    steps = [write,
             {"op": "write_tree", "name": "object", "nodes": [{"type": "T", "sets": [["o", {"object": []}]]}]},
             {"op": "read_tree", "name": "xml", "xml": "<T a='1'><C/></T>"},
             {"op": "read_tree", "name": "cut", "tree": "tree", "form": "binary", "every_prefix": True},
             {"op": "read_tree", "name": "more", "tree": "tree", "form": "gzip", "read_as": "gzip", "append": "00"},
             {"op": "write_properties", "name": "file", "sets": [["k", {"string": "v"}], ["x", {"int": 2}], ["x"]]},
             {"op": "load_properties", "name": "text", "text": "hello"},
             {"op": "load_properties", "name": "again", "from": "file", "form": "compressed_binary"}]
    _, _, seen = run_one(c, "b2_state", {"id": "state/formats/all", "steps": steps})
    tree, obj, xml, cut, more, file, text, again = seen
    dump = [{"type": "T", "properties": values}, {"type": "C", "parent": 0, "properties": []}]
    check(tree["from_binary"] == dump and tree["from_gzip"] == dump and more["read"] == dump, f"{tree}")
    check(zlib.decompress(bytes.fromhex(tree["gzip"])).hex() == tree["binary"], f"{tree}")
    check([n["type"] for n in tree["from_xml"]] == ["T", "C"], f"{tree['from_xml']}")
    # The address JUCE writes for an object is not kept, but its assertion is noted.
    check(obj["xml_line"] == '<T o="Object 0x(address)"/>' and "xml_line" in obj["asserted"], f"{obj}")
    check(xml["read"] == [{"type": "T", "properties": [["a", {"string": "1"}]]}, {"type": "C", "parent": 0, "properties": []}], f"{xml}")
    check(len(cut["prefixes"]) == len(tree["binary"]) // 2 and cut["prefixes"][0] == [], f"{len(cut['prefixes'])}")
    # Bytes given in the scenario are read like the ones JUCE wrote, and text that is not UTF-8 keeps its bytes.
    _, _, (given, bad, large, undone) = run_one(c, "b2_state_bytes", {"id": "state/formats/bytes", "steps": [
        {"op": "read_tree", "name": "given", "bytes": tree["binary"], "form": "binary"},
        {"op": "read_tree", "name": "bad", "bytes": tree["binary"].replace("c3a9", "c328"), "form": "binary"},
        {"op": "read_tree", "name": "large", "xml": '<T base64:b="1048577.VrC"/>'},
        {"op": "write_tree", "name": "undone", "undo_last": True, "nodes": [{"type": "T", "sets": [["m", {"int": 1}], ["m", {"int": 2}]]}]}]})
    check(given["read"] == dump, f"{given}")
    check(dict(map(tuple, bad["read"][0]["properties"]))["s"] == {"string": {"utf8": "c328f09f8e9b"}}, f"{bad}")
    check(large["read"][0]["properties"] == [["b", {"large_binary": {
        "size": 1048577, "first_bytes": "163b" + "00" * 62, "others_are_zero": True}}]], f"{large}")
    check(undone["from_binary"][0]["properties"] == [["m", {"int": 1}]], f"{undone}")
    for form in ("xml", "binary", "compressed_binary"):
        check(file[form]["save_returned"] and all(o == {"is_valid_file": True, "properties": [["k", "v"]]}
                                                  for o in file[form]["opened_as"].values()), f"{file[form]}")
    check(text["read"] == {"is_valid_file": False, "properties": []}, f"{text}")
    check(again["read"] == {"is_valid_file": True, "properties": [["k", "v"]]}, f"{again}")


def b2_state_formats_survive_a_crash(c: Ctx):
    depth = 400000  # JUCE's XML reader calls itself for each level, and runs out of stack
    _, _, (deep, after) = run_one(c, "b2_state_crash", {"id": "state/formats/deep", "steps": [
        {"op": "read_tree", "name": "deep", "xml": "<a>" * depth + "</a>" * depth},
        {"op": "read_tree", "name": "after", "xml": "<T/>"}]})
    check(deep["read"].get("crashed") is True, f"{str(deep)[:500]}")
    check(after["read"] == [{"type": "T", "properties": []}], f"{after}")


def b2_render_draws_clips_and_gradients(c: Ctx):
    def case(name, *calls):
        return {"name": name, "width": 4, "height": 2, "calls": [{"call": k, "args": a} for k, *a in calls]}
    _, _, seen = run_one(c, "b2_render", {"id": "gfx/render/all", "cases": [
        case("clip", ("addTransform", 1, 0, 1, 0, 1, 0), ("reduceClipRegion", 0, 1, 2, 1), ("setColour", "80ff0000"), ("fillAll",)),
        case("gradient", ("setGradientFill", "ff000000", 0, 0, "ffffffff", 4, 0, False), ("fillAll",))]})
    # Only the clipped pixels, moved by one; stored premultiplied.
    top, bottom = (r.split() for r in seen[0]["premultiplied_rows"])
    clear = "00000000"
    check(top == [clear] * 4 and bottom[0] == bottom[3] == clear and bottom[1] == bottom[2], f"{seen[0]}")
    red = [int(seen[0][rows][1].split()[1][2:4], 16) for rows in ("premultiplied_rows", "rows")]
    check(bottom[1][:2] == "80" and bottom[1][4:] == "0000" and red[0] in (127, 128) and red[1] >= 250, f"{seen[0]}")
    greys = [int(p[2:4], 16) for p in seen[1]["rows"][0].split()]
    check(greys == sorted(greys) and greys[0] < 64 < 192 < greys[3], f"{greys}")


def b2_plugin_descriptions_are_written_and_loaded(c: Ctx):
    step = {"op": "describe", "name": "a", "plugin_name": "A & B", "descriptive_name": "D", "format_name": "VST3", "category": "Fx",
            "manufacturer": "M", "version": "1", "file_or_identifier": "/a", "file_mod_time_ms": 1700000000123,
            "info_update_time_ms": 5, "deprecated_uid": 1, "uid": -2, "is_instrument": True, "num_input_channels": 1,
            "num_output_channels": 2, "has_shared_container": True, "has_ara_extension": False}
    _, _, (seen,) = run_one(c, "b2_plugin_list", {"id": "processors/plugin-list/all", "steps": [step]})
    attributes = dict(map(tuple, seen["attributes"]))
    check(attributes["name"] == "A & B" and "A &amp; B" in seen["text"] and seen["text"].count("<") == 2, f"{seen}")
    check(seen["load_from_xml"] is True and seen["loaded_fields_equal"] is True and "changed_fields" not in seen, f"{seen}")


def b2_midi_collector_places_messages(c: Ctx):
    _, entry, seen = run_one(c, "b2_collector", {"id": "devices/midi_collector/all", "steps": [
        {"op": "reset", "at": 0, "rate": 48000}, {"op": "block", "at": 100, "frames": 4800},
        {"op": "add", "at": 110, "note": 60, "stamp": 150}, {"op": "block", "at": 200, "frames": 4800}]})
    check(all(o["varies_by_run"] is True for o in entry["outputs"]), f"{entry}")
    check(all(s["called_at"] >= s["at"] for s in seen) and seen[1]["events"] == [["b00764", 5]], f"{seen}")
    # A busy machine may be late, and the offset moves with it, so only the block and the event are certain.
    check(sorted(e[0] for e in seen[3]["events"]) == ["903c64", "b00764"], f"{seen}")
    check(all(0 <= e[1] < 4800 for e in seen[3]["events"]), f"{seen}")


def b2_playback_records_blocks_and_state(c: Ctx):
    source = {"op": "source", "frames": 6, "correct_for": 0, "looping": False}
    steps = [source, {"op": "prepare", "block": 4, "rate": 1000}, {"op": "start"}, {"op": "render", "frames": 4, "blocks": 2}]
    _, _, seen = run_one(c, "b2_playback", {"id": "devices/playback/all", "steps": steps})
    check(seen[2]["is_playing"] is True and seen[2]["change_messages"] == 1 and seen[2]["length_in_seconds"] == 0.006, f"{seen[2]}")
    first, second = seen[3]["blocks"]
    check([x * 65536 for x in first["samples_f32"] + second["samples_f32"]] == [1, 2, 3, 4, 5, 6, 0, 0], f"{seen[3]}")
    check(first["next_read_position"] == 4 and first["is_playing"] and second["has_stream_finished"], f"{seen[3]}")
    # The player gets the gain when there is one.
    _, _, played = run_one(c, "b2_player", {"id": "devices/playback/player", "steps": [
        {"op": "player"}, source, {"op": "set_gain", "gain": 0}, *steps[1:]]})
    check(played[-1]["blocks"][1]["samples_f32"] == [0] * 4 and played[-1]["blocks"][0]["next_read_position"] == 4, f"{played[-1]}")


def b2_device_state_is_written_and_restored(c: Ctx):
    def devices(announced, *names):
        return {"op": "devices", "announced": announced, "list": [{"name": n, "inputs": 2, "outputs": 4} for n in names]}
    start = {"op": "initialise", "inputs": 2, "outputs": 2, "saved": False, "select_default": True}
    _, _, seen = run_one(c, "b2_device_state", {"id": "devices/state_xml/all", "steps": [
        devices(True, "One", "Two"), start,
        {"op": "setup", "device": "Two", "rate": 48000, "buffer": 128, "inputs": "01", "outputs": "1100", "chosen": True},
        start, {**start, "saved": True}, devices(False, "One"), devices(True, "One")]})
    chosen = {"name": "Two", "sample_rate": 48000, "buffer_size": 128, "active_inputs": "01", "active_outputs": "1100"}
    check(seen[0]["device"] is None and seen[1]["device"]["name"] == seen[3]["device"]["name"] == "One", f"{seen}")
    check(seen[2]["device"] == seen[4]["device"] == chosen and 'audioOutputDeviceName="Two"' in seen[2]["state_xml"], f"{seen}")
    # A device that is gone stays current until the manager is told.
    check(seen[5]["device"] == chosen and seen[6]["device"]["name"] == "One", f"{seen[5:]}")


def b2_colour_names_are_looked_up(c: Ctx):
    src = write_scenario(c.fresh("b2_colours_src"), {"id": "gfx/colours/names", "names": ["lime", "black"], "steps": [
        {"op": "colour_for_name", "each": "names"}, {"op": "colour_for_name", "args": ["not a colour"]}]})
    out = c.fresh("b2_colours")
    c.run("run", src, "--out", out)
    seen = observed(out, json.loads((out / "manifest.json").read_text())["scenarios"][0])
    check(seen[0] == {"name": "lime", "argb": "ff00ff00", "found": True}, f"{seen}")
    check([(s["argb"], s["found"]) for s in seen[1:]] == [("ff000000", True), ("00000000", False)], f"{seen}")


def b2_flac_writes_the_ramp(c: Ctx):
    out, manifest = c.run_fixtures("b2_flac_write")
    written, unlisted = observed(out, by_id(manifest)["formats/flac/fixture_write"])
    half = 1 << 23
    ramp = [[((i * (37 + 6 * ch) + 1000 * ch) % (2 * half) - half) / half for i in range(300)] for ch in range(2)]
    check(written["read"]["samples_f32"] == ramp, "decoded samples are not the ramp")
    check(unlisted["quality_supported"] is False and "read" not in unlisted, f"{unlisted}")


def b2_crypto_records_layouts(c: Ctx):
    out, manifest = c.run_fixtures("b2_crypto")
    fish = observed(out, by_id(manifest)["crypto/blow_fish/buffer_layout"])
    check(fish[0]["result"] == [0x4EF99745, 0x6198DD78], "published all-zero Blowfish vector")
    check(all(len(s["result"]) // 2 == len(s["data"]) // 2 // 8 * 8 + 8 for s in fish if s["op"] == "encrypt"), f"{fish}")
    rsa = observed(out, by_id(manifest)["crypto/rsa_key/text_form"])
    applied = {(s["key"], s["value"]): int(s["result"], 16) for s in rsa if s["op"] == "apply"}
    check(applied["11,ca1", "41"] == pow(0x41, 17, 3233) and applied["19d,ca1", "ae6"] == 0x41, f"{applied}")
    check(all(s["round_trips"] for s in rsa if s["op"] == "create_key_pair"), f"{rsa}")


def b2_key_files_are_generated_and_applied(c: Ctx):
    out, manifest = c.run_fixtures("b2_key_file")
    entry = by_id(manifest)["unlock/key_file/fixture_generate_and_apply"]
    applied = {s["name"]: s for s in observed(out, entry) if s["op"] == "apply"}
    accepted = {name for name, s in applied.items() if s["ok"]}
    check(accepted == {"matching", "still_in_date", "line_feeds"}, f"{applied}")
    check(applied["matching"]["is_unlocked"] and applied["matching"]["user_email"] == "ann@example.com", f"{applied}")
    check(applied["other_product"]["product_ids_checked"] == ["TestApp"], f"{applied}")
    check(applied["still_in_date"]["expiry_time_ms"] == 4102444800000, f"{applied}")

    made = json.loads((out / entry["outputs"][1]["path"]).read_text(encoding="utf-8"))["generated"]
    check([g["name"] for g in made] == ["plain", "expiring"], f"{made}")
    check(all("Ann \u00c5se" in g["text"] and g["clock_before_ms"] <= g["clock_after_ms"] for g in made), f"{made}")


def b2_mistyped_fields_are_errors(c: Ctx):
    values = {"a": {"base": 10, "text": "1"}}
    apply = {"op": "apply", "name": "a", "public_key": "11,ca1", "product_id": "p", "machine_ids": []}
    cases = {
        "maths/big_integer/unknown_op": {"values": values, "steps": [{"op": "cube", "args": ["a"]}]},
        "maths/big_integer/unknown_value": {"values": values, "steps": [{"op": "negate", "args": ["b"]}]},
        "maths/big_integer/too_few_args": {"values": values, "steps": [{"op": "add", "args": ["a"]}]},
        "maths/big_integer/wide_index": {"values": values, "steps": [{"op": "getBit", "args": ["a", 1 << 32]}]},
        "formats/wav/odd_hex": {"files": {"f": {"chunks": [{"id": "data", "hex": "abc"}]}}, "steps": []},
        "formats/wav/unknown_metadata": {"files": {}, "steps": [{"op": "write", "args": [{
            "sample_rate": 48000, "layout": "mono", "bits_per_sample": 16, "float": False,
            "metadata": {"nope": "x"}, "channels": [[0.0]]}]}]},
        "formats/aiff/unknown_field": {"op": "read", "input_hex": "464f524d", "record": ["colour"]},
        "formats/flac/unknown_op": {"steps": [{"op": "transcode"}]},
        "formats/ogg/no_rate": {"steps": [{"op": "write", "channels": 1, "frames": 1, "quality": 0}]},
        "formats/manager/unknown_via": {"steps": [{"op": "open", "file": "inputs/a.wav", "via": "url"}]},
        "formats/sampler/no_sounds": {"steps": [{"op": "render"}]},
        "gfx/images/no_kernel": {"steps": [{"op": "convolve", "size": 3}]},
        "gfx/images/outside": {"steps": [{"op": "decode", "file": "inputs/../secret.png"}]},
        "gfx/render/unknown_call": {"cases": [{"name": "a", "width": 1, "height": 1, "calls": [{"call": "drawBlob", "args": []}]}]},
        "processors/plugin-list/no_fields": {"steps": [{"op": "describe", "name": "a"}]},
        "devices/midi_collector/unknown_op": {"steps": [{"op": "flush", "at": 0}]},
        "devices/playback/late_player": {"steps": [{"op": "start"}, {"op": "player"}]},
        "devices/state_xml/bad_channels": {"steps": [{"op": "setup", "device": "a", "rate": 48000, "buffer": 64, "inputs": "2",
                                                      "outputs": "1", "chosen": True}]},
        "gfx/paths/unknown_call": {"scales": [1], "shapes": [{"name": "a", "calls": [{"call": "addBlob", "args": []}]}]},
        "gfx/paths/too_few_arguments": {"scales": [1], "shapes": [{"name": "a", "calls": [{"call": "lineTo", "args": [1]}]}]},
        "formats/opus/unknown_op": {"steps": [{"op": "transcode"}]},
        "formats/mp3/write": {"steps": [{"op": "write"}]},
        "midi/midi_file/odd_event": {"steps": [{"op": "write", "name": "a", "type": 1, "time_format": 96,
                                                "tracks": [[[0, "903"]]]}]},
        "midi/ump/short_word": {"cases": [{"op": "midi1ToMidi2", "name": "a", "words": [["20903c"]]}]},
        "crypto/blow_fish/long_key": {"steps": [{"op": "encrypt", "key": "00" * 73, "data": ""}]},
        "unlock/key_file/unknown_source": {"steps": [{**apply, "from": "nowhere"}]},
        "unlock/key_file/unknown_edit": {"steps": [{**apply, "text": "x", "edits": [{"cut": ["a", "b"]}]}]},
        "unlock/key_file/no_product": {"steps": [{"op": "apply", "name": "a", "text": "x"}]},
        "gfx/colours/two_names": {"steps": [{"op": "colour_for_name", "args": ["red", "blue"]}]},
        "crypto/rsa_key/bad_value": {"steps": [{"op": "apply", "key": "11,ca1", "value": "xyz"}]},
    }
    src = c.fresh("b2_mistyped_src")
    for sid, body in cases.items():
        write_scenario(src, {"id": sid, **body})
    out = c.fresh("b2_mistyped")
    c.run("run-all", src, "--out", out, expect_code=1)
    statuses = {e["id"]: e["status"] for e in json.loads((out / "manifest.json").read_text())["scenarios"]}
    check(statuses == dict.fromkeys(cases, "error"), f"{statuses}")


def b2_selftest_writes_valid_wav(c: Ctx):
    out, manifest = c.run_fixtures("b2_wav")
    entry = by_id(manifest)["oracle/selftest/triangle_stereo"]
    check(entry["status"] == "pass", f"{entry}")
    wav = (out / "scenarios/oracle/selftest/triangle_stereo/signal.wav").read_bytes()
    check(wav[:4] == b"RIFF" and wav[8:12] == b"WAVE", "RIFF/WAVE header")
    check(struct.unpack_from("<I", wav, 4)[0] == len(wav) - 8, "RIFF size")
    fmt, channels, rate, _, align, bits = struct.unpack_from("<HHIIHH", wav, 20)
    check((fmt, channels, rate, align, bits) == (3, 2, 48000, 8, 32), f"fmt {fmt, channels, rate, align, bits}")
    data_at = wav.index(b"data")
    size = struct.unpack_from("<I", wav, data_at + 4)[0]
    samples = struct.unpack_from(f"<{size // 4}f", wav, data_at + 8)
    check(len(samples) == 128, f"{len(samples)} samples")
    left = samples[0::2]
    check(left[:5] == (-1.0, -0.75, -0.5, -0.25, 0.0), f"left starts {left[:5]}")
    check(max(samples) == 1.0 and min(samples) == -1.0, "triangle range")


def b2_manifest_hashes_match_outputs(c: Ctx):
    out, manifest = c.run_fixtures("b2_manifest")
    problems = verify_output.verify(out, FIXTURES / "scenarios")
    check(not problems, "; ".join(problems))
    check(manifest["scenario_set"]["count"] == 12, "schema files must not count as scenarios")
    check(manifest["summary"] == {"error": 0, "fail": 1, "pass": 11, "unsupported": 0}, f"{manifest['summary']}")


def b2_scenario_set_hash_matches_reference(c: Ctx):
    reported = json.loads(c.run("hash", FIXTURES / "scenarios").stdout)
    check(reported["hash"] == scenario_set_hash.set_hash(FIXTURES / "scenarios"), "C++ and Python hashes differ")

    # A CRLF checkout (Windows autocrlf) must hash the same as an LF one.
    crlf = c.fresh("b2_crlf")
    shutil.copytree(FIXTURES / "scenarios", crlf)
    for f in crlf.rglob("*.json"):
        f.write_bytes(f.read_bytes().replace(b"\r\n", b"\n").replace(b"\n", b"\r\n"))
    check(json.loads(c.run("hash", crlf).stdout)["hash"] == reported["hash"], "CRLF changes the set hash")

    # Any content change does change it.
    victim = next(crlf.rglob("fixture_expectation_mismatch.json"))
    victim.write_bytes(victim.read_bytes() + b" ")
    check(json.loads(c.run("hash", crlf).stdout)["hash"] != reported["hash"], "edit did not change the hash")


def b2_outputs_are_deterministic(c: Ctx):
    _, a = c.run_fixtures("b2_det_a")
    _, b = c.run_fixtures("b2_det_b")
    check(publish_release.fingerprint(a) == publish_release.fingerprint(b), "two runs differ")
    # Only the texts that hold the time JUCE made them may differ.
    varying = [o["path"] for e in a["scenarios"] for o in e["outputs"] if o.get("varies_by_run")]
    check(varying == ["scenarios/unlock/key_file/fixture_generate_and_apply/generated.json"], f"{varying}")


def b2_unsupported_kind_is_reported(c: Ctx):
    out = c.fresh("b2_unsupported")
    c.run("run-all", FIXTURES / "unsupported", "--out", out)
    entry = json.loads((out / "manifest.json").read_text())["scenarios"][0]
    check(entry["status"] == "unsupported" and entry["outputs"] == [], f"{entry}")
    c.run("run-all", FIXTURES / "unsupported", "--out", out, "--replace", "--strict", expect_code=4)


def b2_malformed_scenario_is_an_error(c: Ctx):
    src = c.fresh("b2_malformed_src")
    (src / "state/value_tree/listener").mkdir(parents=True)
    (src / "broken.json").write_text("{ not json")
    (src / "state/value_tree/listener/bad_op.json").write_text(json.dumps({
        "id": "state/value_tree/listener/bad_op", "setup": [{"op": "explode"}], "steps": [],
        "expect": {"compare": "set", "calls": []}}))
    (src / "escape.json").write_text(json.dumps({"id": "../../escape"}))
    out = c.fresh("b2_malformed")
    c.run("run-all", src, "--out", out, expect_code=1)
    manifest = json.loads((out / "manifest.json").read_text())
    check([e["status"] for e in manifest["scenarios"]] == ["error"] * 3, f"{manifest['scenarios']}")
    check(not (c.work / "escape").exists(), "unsafe id escaped the output directory")


def b2_out_of_range_integers_are_errors(c: Ctx):
    src = c.fresh("b2_range_src")
    d = src / "state/value_tree/listener"
    d.mkdir(parents=True)
    wrap = 4294967297  # wraps to 1 if truncated to 32 bits, hiding a real change

    def scenario(name, setup, steps):
        (d / f"{name}.json").write_text(json.dumps({
            "id": f"state/value_tree/listener/{name}", "setup": setup, "steps": steps,
            "expect": {"compare": "set", "calls": []}}))

    base = [{"op": "create", "tree": "a", "type": "A"},
            {"op": "set_property", "tree": "a", "name": "x", "value": 1},
            {"op": "add_listener", "tree": "a", "listener": "l"}]
    scenario("big_value", base, [{"op": "set_property", "tree": "a", "name": "x", "value": wrap}])
    scenario("big_index", [{"op": "create", "tree": "a", "type": "A"}, {"op": "create", "tree": "b", "type": "B"}],
             [{"op": "add_child", "parent": "a", "child": "b", "index": wrap}])
    scenario("edge_ok", base, [{"op": "set_property", "tree": "a", "name": "x", "value": 2147483647},
                               {"op": "set_property", "tree": "a", "name": "x", "value": -2147483648}])
    out = c.fresh("b2_range")
    c.run("run-all", src, "--out", out, expect_code=1)
    entries = by_id(json.loads((out / "manifest.json").read_text()))
    check(entries["state/value_tree/listener/big_value"]["status"] == "error", f"{entries}")
    check(entries["state/value_tree/listener/big_index"]["status"] == "error", f"{entries}")
    check(entries["state/value_tree/listener/edge_ok"]["status"] in ("pass", "fail"), f"{entries}")


def b2_refuses_non_empty_output_dir(c: Ctx):
    out = c.fresh("b2_nonempty")
    out.mkdir()
    (out / "keep.txt").write_text("user data")
    c.run("run-all", FIXTURES / "scenarios", "--out", out, expect_code=3)
    c.run("run-all", FIXTURES / "scenarios", "--out", out, "--replace", expect_code=3)
    check((out / "keep.txt").exists(), "deleted a directory that was not an oracle output")


def b2_syrp_scenarios_run(c: Ctx):
    if c.scenarios is None:
        print("no SYRP scenarios directory configured (JUCE_ORACLE_SCENARIOS_DIR); skipping")
        sys.exit(SKIP)
    out = c.fresh("b2_syrp")
    c.run("run-all", c.scenarios, "--out", out)
    manifest = json.loads((out / "manifest.json").read_text())
    # New scenario families land in SYRP before the oracle has a kind for them: "unsupported" is
    # allowed (and listed so the gap stays visible); "error" is still a failure.
    bad = [e for e in manifest["scenarios"] if e["status"] not in ("pass", "fail", "unsupported")]
    check(not bad, f"scenarios that did not run: {bad}")
    unsupported = sorted(e["id"] for e in manifest["scenarios"] if e["status"] == "unsupported")
    print(f"{len(unsupported)} unsupported scenario(s):")
    for sid in unsupported:
        print(f"  unsupported: {sid}")
    problems = verify_output.verify(out, c.scenarios)
    check(not problems, "; ".join(problems))
    for e in manifest["scenarios"]:
        print(f"{e['status']:5} {e['id']}")


# --- B3: publishing ------------------------------------------------------------------------------

def b3_workflow_lint(c: Ctx):
    try:
        import yaml  # noqa: F401
    except ImportError:
        print("PyYAML not installed; skipping")
        sys.exit(SKIP)
    p = subprocess.run([sys.executable, str(ROOT / "scripts" / "lint_workflow.py")], capture_output=True, text=True)
    check(p.returncode == 0, p.stdout + p.stderr)

    # Each platform looking up a moving branch by itself must be refused.
    text = (ROOT / ".github" / "workflows" / "oracle.yml").read_text(encoding="utf-8")
    pinned = "ref: ${{ needs.resolve.outputs.sha }}"
    check(pinned in text, "SYRP checkout not found")
    unpinned = c.fresh("b3_lint")
    unpinned.mkdir()
    (unpinned / "oracle.yml").write_text(text.replace(pinned, "ref: ${{ env.SYRP_REF }}", 1), encoding="utf-8")
    p = subprocess.run([sys.executable, str(ROOT / "scripts" / "lint_workflow.py"), str(unpinned / "oracle.yml")],
                       capture_output=True, text=True)
    check(p.returncode == 1 and "must be checked out at the commit" in p.stderr, p.stdout + p.stderr)


def b3_release_dry_run(c: Ctx):
    artifacts = c.fresh("b3_artifacts")
    for label in ("linux-x64", "macos-arm64"):
        c.run("run-all", FIXTURES / "scenarios", "--out", artifacts / label, "--label", label,
              "--oracle-commit", "0" * 40, "--scenarios-commit", "1" * 40)
    staging = c.fresh("b3_staging")
    p = subprocess.run([sys.executable, str(ROOT / "scripts" / "publish_release.py"), "--artifacts", str(artifacts),
                        "--staging", str(staging), "--dry-run"], capture_output=True, text=True)
    check(p.returncode == 0, p.stdout + p.stderr)
    set_hash = scenario_set_hash.set_hash(FIXTURES / "scenarios")
    check(f"tag: scenarios-{set_hash}" in p.stdout, p.stdout)
    check("gh release upload" in p.stdout and "--clobber" in p.stdout, p.stdout)
    release = json.loads((staging / "release.json").read_text())
    check(release["assets"] == sorted(["cross-platform.json", "juce-oracle-linux-x64.tar.gz",
                                       "juce-oracle-macos-arm64.tar.gz", "manifest-linux-x64.json",
                                       "manifest-macos-arm64.json", "release.json"]), f"{release['assets']}")
    check(release["scenario_set"]["commit"] == "1" * 40, f"{release['scenario_set']}")
    cross = json.loads((staging / "cross-platform.json").read_text())
    check(cross["identical"] and cross["outputs_compared"] == 14, f"{cross}")

    # An existing release: identical manifests skip the upload; differing ones fail unless --replace.
    existing = c.fresh("b3_existing")
    existing.mkdir()
    for label in ("linux-x64", "macos-arm64"):
        shutil.copy(artifacts / label / "manifest.json", existing / f"manifest-{label}.json")
    base = [sys.executable, str(ROOT / "scripts" / "publish_release.py"), "--artifacts", str(artifacts),
            "--staging", str(staging), "--dry-run", "--existing", str(existing)]
    p = subprocess.run(base, capture_output=True, text=True)
    check(p.returncode == 0 and "nothing to upload" in p.stdout and "dry-run: gh release upload" not in p.stdout,
          p.stdout + p.stderr)
    pristine = c.fresh("b3_pristine")
    shutil.copytree(existing, pristine)
    changed = json.loads((existing / "manifest-linux-x64.json").read_text())
    victim = next(e for e in changed["scenarios"] if e["outputs"])
    victim["outputs"][0]["sha256"] = "f" * 64
    (existing / "manifest-linux-x64.json").write_text(json.dumps(changed))
    p = subprocess.run(base, capture_output=True, text=True)
    check(p.returncode == 1 and "refusing to overwrite" in p.stderr and "differs: linux-x64" in p.stderr,
          p.stdout + p.stderr)

    # A scenario that was unsupported and now has outputs changes nothing already published: allowed.
    grown = json.loads((artifacts / "linux-x64" / "manifest.json").read_text())
    entry = next(e for e in grown["scenarios"] if e["outputs"])
    entry["status"], entry["outputs"] = "unsupported", []
    supported = c.fresh("b3_supported")
    shutil.copytree(pristine, supported)
    (supported / "manifest-linux-x64.json").write_text(json.dumps(grown))
    p = subprocess.run([*base[:-1], str(supported)], capture_output=True, text=True)
    check(p.returncode == 0 and f"newly supported: linux-x64: {entry['id']}" in p.stdout
          and "gh release upload" in p.stdout, p.stdout + p.stderr)
    # The other way round, or together with a changed output, it is still refused.
    grown["scenarios"][-1]["outputs"] = [{"path": "x", "sha256": "0" * 64, "bytes": 1}]
    (supported / "manifest-linux-x64.json").write_text(json.dumps(grown))
    p = subprocess.run([*base[:-1], str(supported)], capture_output=True, text=True)
    check(p.returncode == 1 and "refusing to overwrite" in p.stderr, p.stdout + p.stderr)

    p = subprocess.run(base + ["--replace"], capture_output=True, text=True)
    check(p.returncode == 0 and "gh release upload" in p.stdout and "--clobber" in p.stdout, p.stdout + p.stderr)

    # Different scenario sets must not be published under one tag.
    shutil.rmtree(artifacts / "macos-arm64")
    c.run("run-all", FIXTURES / "unsupported", "--out", artifacts / "macos-arm64", "--label", "macos-arm64")
    p = subprocess.run([sys.executable, str(ROOT / "scripts" / "publish_release.py"), "--artifacts", str(artifacts),
                        "--staging", str(staging), "--dry-run"], capture_output=True, text=True)
    check(p.returncode != 0 and "different scenario sets" in p.stderr, p.stdout + p.stderr)


def main() -> int:
    if len(sys.argv) < 4:
        print(__doc__, file=sys.stderr)
        return 2
    name, exe, work = sys.argv[1], Path(sys.argv[2]), Path(sys.argv[3])
    scenarios = Path(sys.argv[4]) if len(sys.argv) > 4 and sys.argv[4] else None
    test = globals().get(name)
    if not name.startswith("b") or test is None:
        print(f"unknown test {name}", file=sys.stderr)
        return 2
    work.mkdir(parents=True, exist_ok=True)
    try:
        test(Ctx(exe, work, scenarios))
    except Failure as f:
        print(f"FAIL {name}: {f}", file=sys.stderr)
        return 1
    print(f"PASS {name}")
    return 0


if __name__ == "__main__":
    sys.exit(main())
