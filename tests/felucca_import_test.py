#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
# Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments
"""FUN10 projects through tools/felucca_import.py.

tests/fixtures/felucca_*.funa were written by Felucca 1.8.5's own code (project_capture + proj_pack, in a host program
around its tests/ui_test.c), so the importer is held to the real layout, not to its own idea of it. The synthetic
projects below are only for single cases."""
import base64
import importlib.util
import struct
import sys
import tempfile
import unittest
import zlib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]
sys.path.insert(0, str(ROOT / "tools"))
SPEC = importlib.util.spec_from_file_location("felucca_import", ROOT / "tools" / "felucca_import.py")
FI = importlib.util.module_from_spec(SPEC)
SPEC.loader.exec_module(FI)


def fnv1a(data):
    h = 2166136261
    for b in data:
        h ^= b
        h = (h * 16777619) & 0xFFFFFFFF
    return h


def blank_project(np=114):
    buf = bytearray(3840)
    buf[0:4] = b"ANUF"   # PROJ_MAGIC 0x46554E41, little-endian
    struct.pack_into("<I", buf, 4, 3840)
    struct.pack_into("<h", buf, 8, 120)  # bpm
    buf[66] = np
    stride = np + 2 + 576
    for t in range(4):
        base = 68 + t * stride
        for i in range(np):
            buf[base + i] = 64
        buf[base + 0] = 64 + 127  # level
        buf[base + 29] = 64 + 16  # LEN
        buf[base + 30] = 64 + 2   # DIV 1/16
        buf[base + 94] = 64 + 1   # QNTZ on
        buf[base + np] = 0  # Analog
    return buf, stride


def seal(buf):
    struct.pack_into("<I", buf, 3836, fnv1a(buf[:-4]))
    return bytes(buf)


def put_step(buf, at, notes=(), vel=100, time=0, hit=0, prob=0, accent=False):
    """A step's 9 bytes: four notes, n | time << 3 | flags << 5, velocity, hits, accents, chance."""
    buf[at:at + 9] = bytes(9)
    buf[at:at + len(notes)] = bytes(notes)
    buf[at + 4] = len(notes) | time << 3 | (1 if accent else 0) << 5
    buf[at + 5] = vel
    buf[at + 6] = hit
    buf[at + 8] = prob


def chunks(data):
    assert data[:4] == b"KRSG"
    body = data[8:8 + struct.unpack_from("<H", data, 6)[0]]
    out = []
    i = 0
    while i + 6 <= len(body):
        tag = body[i:i + 4]
        n = struct.unpack_from("<H", body, i + 4)[0]
        out.append((tag, body[i + 6:i + 6 + n]))
        i += 6 + n
    return out


class FeluccaImportTest(unittest.TestCase):
    def test_analog_note(self):
        buf, stride = blank_project()
        base = 68
        st = base + 114 + 2
        put_step(buf, st, (60,))
        buf[3824:3828] = b"TEST"
        song = FI.read_project(seal(buf))
        self.assertEqual(song.bpm, 120)
        self.assertEqual(song.name, "TEST")
        self.assertEqual(song.tracks[0]["uid"], b"KANL")
        self.assertEqual(song.tracks[0]["notes"][0][2], 60)
        out = FI.write_song(song)
        self.assertEqual(out[:4], b"KRSG")
        self.assertIn(b"TRAK", out)

    def test_voice_maps_to_formant(self):
        buf, stride = blank_project()
        base = 68
        np = 114
        buf[base + np] = 5  # Voice
        e0 = base + np - 8
        buf[e0 + 0] = 64 + 32   # VOWL ~ E
        buf[e0 + 1] = 64 + 96   # VOWL2 ~ O
        buf[e0 + 2] = 64 + 40   # TALK → MOVE
        buf[e0 + 3] = 64 + 2    # SHIFT
        buf[e0 + 5] = 64 + 20   # BRTH
        song = FI.read_project(seal(buf))
        self.assertEqual(song.tracks[0]["uid"], b"KFMT")
        self.assertEqual(song.tracks[0]["params"]["VOWL"], 32)
        self.assertEqual(song.tracks[0]["params"]["VOW2"], 96)
        self.assertEqual(song.tracks[0]["params"]["MOVE"], 40)
        self.assertEqual(song.tracks[0]["params"]["SHFT"], 2)
        self.assertEqual(song.tracks[0]["params"]["BRTH"], 20)
        traks = [p for tag, p in chunks(FI.write_song(song)) if tag == b"TRAK"]
        self.assertEqual(traks[0][1:5], b"TMFK")  # little-endian K_UID for KFMT

    def test_sample_warns_retro(self):
        buf, stride = blank_project()
        buf[68 + 114] = 4
        song = FI.read_project(seal(buf))
        self.assertEqual(song.tracks[0]["uid"], b"KANL")
        self.assertTrue(any("Sample" in w for w in song.warn))

    def test_level_lock_and_motion(self):
        buf, stride = blank_project()
        np = 114
        chain_off = 68 + 4 * stride
        motion_off = chain_off + 84
        buf[motion_off] = 2
        buf[motion_off + 1] = 0x0F
        # lock on track 0 step 0 level 100
        buf[motion_off + 4] = 0 << 6 | 0
        buf[motion_off + 5] = FI.P_LEVEL | FI.MOTION_LOCK
        buf[motion_off + 6] = 100
        # automation on track 0 step 8 pan 64
        buf[motion_off + 7] = 0 << 6 | 8
        buf[motion_off + 8] = FI.P_PAN
        buf[motion_off + 9] = 40
        song = FI.read_project(seal(buf))
        self.assertEqual(len(song.locks), 1)
        self.assertEqual(song.locks[0][0], 0)
        self.assertEqual(song.locks[0][3], FI.LOCK_FILE_LEVEL)
        self.assertEqual(song.locks[0][4], 100 * 88 // 127)
        self.assertEqual(len(song.motion), 1)
        self.assertEqual(song.motion[0][0], 8)
        self.assertEqual(song.motion[0][3], FI.LOCK_FILE_PAN)
        self.assertEqual(song.motion[0][4], FI.pan_of(40))
        tags = dict(chunks(FI.write_song(song)))
        self.assertIn(b"LOCK", tags)
        self.assertIn(b"MOTN", tags)
        self.assertEqual(tags[b"LOCK"][2], FI.LOCK_FILE_LEVEL)
        self.assertEqual(tags[b"MOTN"][0], 0x0F)

    def test_too_many_points_warn(self):
        buf, stride = blank_project()
        motion_off = 68 + 4 * stride + 84
        n = FI.POINTS_MAX + 6
        for t in range(4):
            buf[68 + t * stride + 29] = 64 + 64   # LEN 64: every point's step is played
        buf[motion_off] = n
        buf[motion_off + 1] = 0x0F
        for i in range(n):
            buf[motion_off + 4 + i * 3] = i % 64
            buf[motion_off + 5 + i * 3] = FI.P_PAN
            buf[motion_off + 6 + i * 3] = 64
        song = FI.read_project(seal(buf))
        self.assertEqual(len(song.motion), n)
        tags = dict(chunks(FI.write_song(song)))
        self.assertEqual(len(tags[b"MOTN"]), 1 + FI.POINTS_MAX * 4)
        self.assertTrue(any("motion points" in w for w in song.warn))

    def test_chain_warns(self):
        buf, stride = blank_project()
        chain_off = 68 + 4 * stride
        buf[chain_off] = 1  # one section
        song = FI.read_project(seal(buf))
        self.assertTrue(any("song chain" in w for w in song.warn))

    def test_backup_json(self):
        buf, _ = blank_project()
        raw = seal(buf)
        doc = {
            "format": "felucca-backup",
            "version": 1,
            "objects": [{
                "id": 0,
                "size": len(raw),
                "crc": zlib.crc32(raw) & 0xFFFFFFFF,
                "data": base64.b64encode(raw).decode("ascii"),
            }],
        }
        with tempfile.TemporaryDirectory() as td:
            src = Path(td) / "b.json"
            out = Path(td) / "out"
            src.write_text(__import__("json").dumps(doc))
            self.assertEqual(FI.main(["felucca_import.py", str(src), str(out)]), 0)
            files = list(out.glob("*.fune"))
            self.assertEqual(len(files), 1)
            self.assertEqual(files[0].read_bytes()[:4], b"KRSG")

    def test_refuses_what_is_not_fun10(self):
        buf, _ = blank_project()
        buf[0:4] = b"9NUF"
        with self.assertRaisesRegex(ValueError, "FUN9"):
            FI.read_project(seal(buf))


def fixture(name):
    return FI.read_project((ROOT / "tests" / "fixtures" / name).read_bytes())


class RealProjectTest(unittest.TestCase):
    """What Felucca itself wrote."""

    def test_steps(self):
        song = fixture("felucca_song.funa")
        self.assertEqual((song.bpm, song.swing, song.name), (137, 30, "COMPAT"))
        t = song.tracks[0]
        # [at, length, note, velocity, nudge, hits]: a chord held by a tie, a rest, an accent, a nudge that does not
        # play (QNTZ on), a ratchet, a step of chance 0 left out, the seventeenth step in pattern B
        self.assertEqual(t["notes"], [
            [0, 1, 60, 100, 0, 1], [1, 2, 64, 100, 0, 1], [1, 2, 67, 100, 0, 1], [1, 2, 71, 100, 0, 1],
            [4, 1, 62, 127, 0, 1], [5, 1, 65, 100, 0, 1], [6, 1, 67, 100, 0, 1], [7, 1, 69, 100, 0, 3],
            [8, 1, 70, 100, 0, 1], [16, 1, 72, 100, 0, 1]])
        self.assertEqual(t["chance"], [2 << 32, 0, 0, 0])   # 50 % on step 9
        self.assertEqual(t["pan"], 34)                      # PAN -20 of -64..63
        self.assertEqual(song.total, 32)
        tags = dict(chunks(FI.write_song(song)))
        self.assertEqual(tags[b"CHAN"], bytes([2, 0, 1, 1, 1, 1]))

    def test_drum_and_points(self):
        song = fixture("felucca_song.funa")
        drum = song.tracks[2]
        self.assertEqual(drum["uid"], b"DRUM")
        self.assertEqual(drum["lanes"][0][:2], [0x1111, 0x0010])
        self.assertEqual(drum["strong"][0][:2], [0, 0x0010])
        self.assertEqual(song.locks, [(4, 0, 0, 12, 30)])                  # CUT
        self.assertEqual(song.motion, [(8, 0, 0, FI.LOCK_FILE_PAN, 81)])   # PAN 40

    def test_engine_values(self):
        song = fixture("felucca_engines.funa")
        lofi, trio, phase, organ = (t["params"] for t in song.tracks)
        self.assertEqual([lofi[k] for k in ("WAVE", "NOISE", "DUTY", "CRSH", "SRATE", "SWP", "VIB", "ARP", "TONE")],
                         [3, 1, 2, 4, 40, -10, 15, 1, 100])
        self.assertEqual([trio[k] for k in ("W1", "LVL1", "LVL2", "LVL3", "MOD", "INT2", "INT3", "DTN", "MODE", "CUT")],
                         [0, 100, 0, 0, 1, 7, -12, 9, 1, 70])
        self.assertEqual([phase[k] for k in ("WAVE1", "WAVE2", "DCW1", "DTN", "LINE", "SUB", "FOLD")],
                         [1, 2, 90, 8, 1, 20, 10])
        self.assertEqual([organ[k] for k in ("16'", "5.3'", "8'", "4'", "2.7'", "1'", "PERC", "PVOL", "CLICK", "ROTR")],
                         [8, 8, 7, 0, 3, 8, 2, 1, 55, 2])

    def test_loops_of_their_own(self):
        song = fixture("felucca_engines.funa")
        self.assertEqual((song.loop, song.factor, song.total), ([12, 8, 16, 16], [1, 2, 1, 1], 48))
        self.assertEqual([n[0] for n in song.tracks[0]["notes"]], [0, 11, 12, 23, 24, 35, 36, 47])   # 12 steps, four times
        self.assertEqual(song.tracks[1]["notes"][:2], [[0, 2, 52, 100, 0, 1], [2, 2, 55, 100, 3, 1]])   # 1/8, nudged
        self.assertEqual([p[0] for p in song.motion if p[1] == 0], [4, 16, 28, 40])


if __name__ == "__main__":
    unittest.main()
