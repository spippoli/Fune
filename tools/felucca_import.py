#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
# Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments
"""Turn a Felucca FUN10 project, or a felucca-backup file, into a Fune .fune song.

The layout is the one published in Felucca's editor protocol (projects FUN10, song
sections, FM6 packed voices, the backup JSON). This writes Fune's own KRSG file.
The notes of an engine Fune does not have are kept (on Retro). Whatever Fune cannot hold or play is said on stderr.

  felucca_import.py IN OUT.fune
  felucca_import.py BACKUP.json OUTDIR
"""
import base64
import json
import math
import struct
import sys
import zlib
from pathlib import Path

# Fune engine uids and the built-in versions a song must not exceed.
# Felucca indices: 0 ANALOG, 1 DIGITAL (retired → FM6), 2 PHASE, 3 LOFI, 4 SAMPLE,
# 5 VOICE, 6 TRIO, 7 WHEEL, 8 GRAIN, 9 PHYS, 10 DRUM, 11 NOISE, 12 FM6, 13 SLICE.
ENG = {
    0: (b"KANL", 2, 20),
    1: (b"KFM6", 1, 8),    # DIGITAL was replaced by FM6 in Felucca 1.0; firmware loads it as FM6
    2: (b"KPHS", 2, 19),
    3: (b"KLOF", 2, 15),
    5: (b"KFMT", 1, 12),   # VOICE → Formant
    6: (b"KTRI", 2, 19),
    7: (b"KOGN", 1, 18),
    10: (b"DRUM", 1, 14),
    11: (b"KLOF", 2, 15),  # NOISE folded into Lofi
    12: (b"KFM6", 1, 8),
}
ENG_NAME = {
    0: "Analog", 1: "Digital", 2: "Phase", 3: "Lofi", 4: "Sample", 5: "Voice",
    6: "Trio", 7: "Wheel", 8: "Grain", 9: "Phys", 10: "Drum", 11: "Noise",
    12: "FM6", 13: "Slice",
}
FUNE_EDIT = {
    b"KANL": [("PITCH", -24, 24), ("GLIDE", 0, 127), ("DTN", 0, 127), ("SYNC", 0, 1),
              ("WAVE1", 0, 6), ("LVL1", 0, 127), ("WAVE2", 0, 6), ("LVL2", 0, 127),
              ("SUB", 0, 127), ("SUBP", 0, 2), ("NOIS", 0, 127), ("COLOR", 0, 127),
              ("CUT", 0, 127), ("RES", 0, 127), ("DRV", 0, 127), ("KTR", 0, 127),
              ("TYPE", 0, 2), ("ENV", 0, 100), ("LEVEL", 0, 127), ("VEL", 0, 127)],
    b"KPHS": [("PITCH", -24, 24), ("GLIDE", 0, 127), ("DTN", 0, 50), ("LINE", 0, 1),
              ("WAVE1", 0, 7), ("DCO1", -24, 24), ("DCW1", 0, 127), ("DCA1", 0, 127),
              ("WAVE2", 0, 7), ("DCO2", -24, 24), ("DCW2", 0, 127), ("DCA2", 0, 127),
              ("SUB", 0, 127), ("FOLD", 0, 127), ("NOIS", 0, 127), ("DRV", 0, 127),
              ("KTR", 0, 127), ("LEVEL", 0, 127), ("VEL", 0, 127)],
    b"KTRI": [("INT2", -24, 24), ("INT3", -24, 24), ("DTN", 0, 50), ("MOD", 0, 3),
              ("W1", 0, 5), ("W2", 0, 5), ("W3", 0, 5), ("PW", 0, 127),
              ("LVL1", 0, 127), ("LVL2", 0, 127), ("LVL3", 0, 127), ("MODE", 0, 3),
              ("CUT", 0, 127), ("RES", 0, 127), ("KTR", 0, 127), ("DRV", 0, 127),
              ("ENV", 0, 100), ("LEVEL", 0, 127), ("VEL", 0, 127)],
    b"KLOF": [("WAVE", 0, 3), ("DUTY", 0, 3), ("CRSH", 0, 7), ("SRATE", 0, 127),
              ("SWP", -64, 63), ("VIB", 0, 15), ("ARP", 0, 4), ("RATE", 1, 8),
              ("NOISE", 0, 4), ("NLVL", 0, 127), ("COLOR", 0, 127), ("TONE", 0, 127),
              ("STEP", 0, 1), ("LEVEL", 0, 127), ("VEL", 0, 127)],
    b"KOGN": [("ROTR", 0, 2), ("VIB", 0, 6), ("PERC", 0, 2),
              ("16'", 0, 8), ("5.3'", 0, 8), ("8'", 0, 8), ("4'", 0, 8), ("2.7'", 0, 8),
              ("2'", 0, 8), ("1.6'", 0, 8), ("1.3'", 0, 8), ("1'", 0, 8),
              ("PVOL", 0, 1), ("PDCY", 0, 1), ("CLICK", 0, 127), ("DRV", 0, 127),
              ("LEVEL", 0, 127), ("VEL", 0, 127)],
    b"KFM6": [("PITCH", -24, 24), ("ALG", 1, 32), ("FB", 0, 7), ("OP", 1, 6),
              ("RATIO", 0, 16), ("LEVL", 0, 99), ("ATK", 0, 99), ("REL", 0, 99)],
    b"KFMT": [("VOWL", 0, 127), ("SHFT", -12, 12), ("RES", 0, 127), ("BRTH", 0, 127),
              ("TONE", 0, 127), ("VIB", 0, 127), ("VRAT", 0, 127), ("LEVEL", 0, 127),
              ("VOW2", 0, 127), ("MOVE", 0, 127), ("VEL", 0, 127), ("FADE", 0, 127)],
    b"DRUM": [("PIECE", 0, 34), ("LVL", 0, 127), ("PAN", 0, 100), ("TUNE", 0, 127),
              ("TONE", 0, 127), ("DCAY", 0, 127), ("CLIK", 0, 100), ("ATK", 0, 100),
              ("PDEP", 0, 100), ("PTIM", 0, 100), ("KTUN", 0, 127), ("KDCY", 0, 127),
              ("CRSH", 0, 127), ("HUMN", 0, 127)],
}
DRUM_PIECE = (0, 3, 21, 22, 15, 6, 6, 10)
DRUM_TUNE = (64, 64, 64, 64, 64, 40, 90, 64)

# Felucca host parameter indices used for motion (P_COUNT 114 layout; E0..E7 are always last 8).
P_LEVEL, P_PAN = 0, 39
MOTION_LOCK = 0x80
LOCK_FILE_LEVEL, LOCK_FILE_PAN = 250, 251
CHAIN_BYTES, MOTION_BYTES = 84, 388
POINTS_MAX = 64   # Fune keeps this many of each kind of automation point (K_MOTIONS; the locks as many, for the FM-1 slot)
NOTES_MAX = 64    # a synth track's notes, its four patterns together (K_ROLL_NOTES)
MAGIC = b"ANUF"   # PROJ_MAGIC 0x46554E41 ("FUNA"), as the FM-1 stores it: little-endian
# Felucca's host parameter indices (firmware/src/core.h); the engine's eight are the last
P_REV, P_DLY, P_DIST, P_CHOR, P_SLEN, P_SDIV = 36, 35, 33, 34, 29, 30
P_MUTE, P_SLCR, P_LSYNC, P_SQNT, P_ITYPE, P_FTYPE = 40, 45, 91, 94, 96, 101
ST_NOTE, ST_TIE, ST_REST = 0, 1, 2
SDIV_STEPS = {0: 4, 1: 2, 2: 1, 6: 8, 7: 16}   # DIV (1/4 1/8 1/16 .. 1/2 1/1) as 1/16 steps; others do not fit
TRACK_COLOURS = (7, 1, 4, 6)                   # as a new Fune song (k_init)


def param_id(label):
    h = 2166136261
    for ch in label.encode("ascii"):
        h ^= ch
        h = (h * 16777619) & 0xFFFFFFFF
    h = (h >> 16) ^ (h & 0xFFFF)
    return h if h else 1


def crc16(data):
    c = 0xFFFF
    for b in data:
        c ^= b << 8
        for _ in range(8):
            c = ((c << 1) ^ 0x1021) & 0xFFFF if c & 0x8000 else (c << 1) & 0xFFFF
    return c


def fnv1a(data):
    h = 2166136261
    for b in data:
        h ^= b
        h = (h * 16777619) & 0xFFFFFFFF
    return h


def clamp(v, lo, hi):
    return lo if v < lo else hi if v > hi else v


def pct100(v):
    return clamp((v * 100 + 63) // 127, 0, 100)


class Song:
    def __init__(self):
        self.bpm, self.swing, self.clock = 120, 0, 0
        self.mute = 0
        self.name = ""
        self.tracks = []
        self.locks = []       # (at, track, lane, code, value)
        self.motion = []      # same shape; MOTN holds until the next event
        self.motion_on = 0x0F
        self.warn = []
        self.total = 16       # 1/16 steps of the whole song
        self.loop = []        # each track's LEN
        self.factor = []      # 1/16 steps in one of its steps


def read_project(buf):
    if len(buf) < 8 or buf[:4] != MAGIC:
        magic = buf[3::-1].decode("latin1", "replace") if len(buf) >= 4 else "?"
        raise ValueError("not a FUN10 project (%s); Felucca 1.2 and later save FUN10" % magic)
    size = struct.unpack_from("<I", buf, 4)[0]
    if size != len(buf) or len(buf) != 3840:
        raise ValueError("FUN10 project is 3840 bytes")
    if fnv1a(buf[:-4]) != struct.unpack_from("<I", buf, len(buf) - 4)[0]:
        raise ValueError("project hash does not match")
    np = buf[66]
    if np < 8 or np > 114:
        raise ValueError("parameter count %d is outside 8..114" % np)
    song = Song()
    g = struct.unpack_from("<27h", buf, 8)
    song.bpm = clamp(g[0], 40, 240)
    song.swing = clamp(g[1], 0, 100)
    song.clock = clamp(g[2], 0, 2)
    raw_name = buf[3824:3836].split(b"\0", 1)[0]
    song.name = "".join(chr(c) for c in raw_name if chr(c) in "ABCDEFGHIJKLMNOPQRSTUVWXYZ0123456789 -.")[:10]
    stride = np + 2 + 576
    raw = []
    for t in range(4):
        base = 68 + t * stride
        if base + stride > 3312:
            raise ValueError("track data runs into the FM6 patches")
        vals = [b - 64 for b in buf[base:base + np]]
        engine = buf[base + np]
        blob = buf[base + np + 2:base + np + 2 + 576]
        steps = [unpack_step(blob[s * 9:(s + 1) * 9]) for s in range(64)]
        raw.append((vals, engine, steps, buf[3312 + t * 128:3312 + (t + 1) * 128]))
        if host(vals, P_MUTE):
            song.mute |= 1 << t
    chain_off = 68 + 4 * stride
    motion_off = chain_off + CHAIN_BYTES
    moved = set()   # tracks with a lock or a motion point: their length counts too
    if motion_off + MOTION_BYTES <= 3312 and buf[motion_off] <= 128:
        moved = {buf[motion_off + 4 + i * 3] >> 6 for i in range(buf[motion_off])}
    lay_out(song, raw, moved)
    for t, (vals, engine, steps, patch) in enumerate(raw):
        song.tracks.append(read_track(t, vals, engine, steps, patch, np, song))
    if chain_off + CHAIN_BYTES <= 3312 and buf[chain_off]:
        song.warn.append(
            "song chain points at Felucca project slots A-D; import each project on its own "
            "(this file's patterns stay)"
        )
    if motion_off + MOTION_BYTES <= 3312:
        read_motion(song, buf[motion_off:motion_off + MOTION_BYTES], np)
    return song


def host(vals, i, default=0):
    return vals[i] if i < len(vals) - 8 else default


def unpack_step(b):
    """A step's 9 bytes (project.c proj_pack)."""
    nudge = sum((b[j] >> 7) << j for j in range(4))
    return {
        "note": [b[j] & 127 for j in range(4)],
        "nudge": nudge - 16 if nudge & 8 else nudge,
        "n": min(b[4] & 7, 4),
        "time": (b[4] >> 3) & 3,
        "accent": bool(b[4] & 0x20),
        "slide": bool(b[4] & 0x40),
        "vel": b[5] & 127,
        "ratch": 1 + (b[5] >> 7) + 2 * (b[8] >> 7),
        "hit": b[6],
        "acc": b[7],
        "prob": b[8] & 127,
    }


def sounds(st):
    return st["time"] == ST_NOTE and (st["n"] or st["hit"])


def lay_out(song, raw, moved):
    """Felucca's tracks loop their own LEN (1..64) at their own DIV; Fune's patterns are 16 steps of 1/16, one to four
    of them in the chain. Say how long the song is (song.total) and each track's loop (song.loop) and stretch (song.factor)."""
    for t, (vals, engine, steps, patch) in enumerate(raw):
        div = host(vals, P_SDIV, 2)
        factor = SDIV_STEPS.get(div)
        length = clamp(host(vals, P_SLEN, 16), 1, 64)
        if factor is None:
            song.warn.append("track %d: its step length is not one Fune has; it plays in 1/16" % (t + 1))
            factor = 1
        if length * factor > 64:
            song.warn.append("track %d: %d steps do not fit 64 at 1/16; it is cut" % (t + 1, length * factor))
        song.loop.append(length)
        song.factor.append(factor)
    used = [min(n * f, 64) for t, (n, f, r) in enumerate(zip(song.loop, song.factor, raw))
            if t in moved or any(sounds(s) for s in r[2][:n])]
    total = 16
    for n in used:
        total = total * n // math.gcd(total, n)
    if total > 64:
        total = (max(used) + 15) // 16 * 16
        for t in range(4):
            if total % min(song.loop[t] * song.factor[t], 64):
                song.warn.append("track %d: its loop does not divide %d steps; it restarts with the others" % (t + 1, total))
    song.total = total
    if total > 16:
        song.warn.append("%d steps: patterns A to %s in the chain; press PLAY on SONG to hear them in turn"
                         % (total, "ABCD"[total // 16 - 1]))


def cells(steps, loop, factor, total, drum):
    """The track unrolled over `total` 1/16 steps: each entry is (step or None, what it does: ST_*)."""
    span = min(loop * factor, 64)
    out = []
    for at in range(total):
        i = at % span
        st = steps[i // factor]
        if i % factor == 0:
            out.append((st, st["time"]))
        else:   # the rest of a longer step: the note holds on
            out.append((None, ST_REST if drum or st["time"] == ST_REST else ST_TIE))
    return out


def chance_of(prob):
    """Felucca's chance byte -> Fune's K_COND_* (always, 75, 50, 25, 1:2 2:2 1:4 2:4 3:4 4:4, Fill 12, not 13); None: never."""
    if prob == 101:
        return None
    if 102 <= prob <= 112:   # 1:2 2:2 1:3 2:3 3:3 1:4 2:4 3:4 4:4 FILL !FILL
        return {1: 4, 2: 5, 6: 6, 7: 7, 8: 8, 9: 9, 10: 12, 11: 13}.get(prob - 101, 0)
    if prob == 0 or prob >= 88:
        return 0
    if prob >= 63:
        return 1
    if prob >= 38:
        return 2
    return 3


def engine_sound(engine, ev, ftype=0):
    """Felucca's eight engine values -> (Fune's values by label, what is lost). Felucca-Engines' and src/eng_*.c's tables."""
    out, lost = {}, []
    if engine == 0:   # WAVE DTN MIX NOIS CUT RES DRV KTR
        wave, dtn, mix = ev[0], ev[1], ev[2]
        out = {"DTN": dtn, "NOIS": ev[3], "CUT": ev[4], "RES": ev[5], "DRV": ev[6], "KTR": ev[7], "TYPE": ftype}
        if wave == 6:   # SUB: a saw, a square an octave below (MIX its level)
            out.update({"WAVE1": 0, "LVL1": 127, "LVL2": 0, "SUB": mix, "SUBP": 1})
        else:
            w = wave if 0 <= wave <= 3 else 1 if wave == 4 else 0
            out.update({"WAVE1": w, "WAVE2": w, "LVL1": 127 - mix, "LVL2": mix, "SYNC": 1 if wave == 5 else 0})
            if wave == 4:
                lost.append("PWM is a square")
    elif engine == 2:   # WAVE WAVE2 DCW ENV DTN LINE SUB FOLD
        w2 = ev[1] - 1 if ev[1] > 0 else ev[0]
        out = {"WAVE1": ev[0], "WAVE2": w2, "DCW1": ev[2], "DCW2": ev[2], "DTN": ev[4], "LINE": ev[5], "SUB": ev[6], "FOLD": ev[7]}
        if ev[1] > 0:
            lost.append("the alternating wave is the second line's")
    elif engine == 3:   # CHIP WAVE DUTY CRSH SWP VIB ARP TONE
        chip, wave = ev[0], ev[1]
        out = {"DUTY": ev[2] * 4 // 128, "SRATE": ev[3], "CRSH": {0: 6, 1: 6, 2: 4, 3: 7, 4: 6}.get(chip, 0),
               "STEP": 1 if chip == 4 else 0, "SWP": -(ev[4] // 2), "VIB": ev[5] * 15 // 127, "ARP": ev[6], "TONE": ev[7]}
        out["WAVE"] = 3 if wave == 3 else wave if wave < 3 else 0
        if wave == 3:
            out.update({"NOISE": 1, "NLVL": 127})
        if wave == 4:
            lost.append("the wave RAM is a pulse")
    elif engine == 5:   # VOWL VOWL2 TALK SHIFT BUZZ BRTH Q RAND
        out = {"VOWL": ev[0], "VOW2": ev[1], "MOVE": ev[2], "SHFT": ev[3], "TONE": ev[4], "BRTH": ev[5], "RES": ev[6]}
    elif engine == 6:   # WAVE INT2 INT3 DTN MODE CUT RES PW
        out = {"INT2": ev[1], "INT3": ev[2], "DTN": ev[3], "MODE": ev[4], "CUT": ev[5], "RES": ev[6], "PW": ev[7]}
        out.update(trio_waves(ev[0]))
    elif engine == 7:   # REG SUB BODY TOP PERC CLICK DRV ROTR
        reg = [int(c) for c in WHEEL_REG[clamp(ev[0], 0, 15)]]
        for i, name in enumerate(("16'", "5.3'", "8'", "4'", "2.7'", "2'", "1.6'", "1.3'", "1'")):
            out[name] = clamp(reg[i] + ev[1 if i < 2 else 2 if i < 4 else 3], 0, 8)
        perc, soft, slow = ((0, 0, 0), (1, 0, 0), (2, 0, 0), (1, 1, 0), (2, 1, 0), (1, 0, 1), (2, 0, 1))[clamp(ev[4], 0, 6)]
        out.update({"PERC": perc, "PVOL": soft, "PDCY": slow, "CLICK": ev[5], "DRV": ev[6], "ROTR": ev[7]})
    elif engine == 11:   # MODE COLR ...: the noise alone, on Lofi
        out = {"WAVE": 3, "NOISE": (1, 4, 2, 3)[clamp(ev[0], 0, 3)], "NLVL": 127, "COLOR": ev[1], "STEP": 0}
    return out, lost


WHEEL_REG = ("008000000", "008400000", "800800000", "838000000", "888000000", "888800000", "888600006", "888000888",
             "800000888", "008080800", "008765432", "006876540", "004432000", "008888000", "858000000", "888888888")
# TRIO's 16 wave sets: the three waves (None: off) as Fune's W1..W3 (TRI SAW PLS NOI S&T P&S), then MOD (OFF RING SYNC BOTH)
_T, _S, _P, _N, _ST, _PS = 0, 1, 2, 3, 4, 5
TRIO_SETS = (((_S, _S, _S), 0), ((_P, _P, _P), 0), ((_P, _P, _T), 0), ((_S, _S, _T), 0), ((_T, _T, _T), 0),
             ((_ST, _ST, _T), 0), ((_PS, _PS, _T), 0), ((_P, None, _N), 0), ((_N, None, None), 0), ((_S, _S, None), 2),
             ((_P, _P, None), 2), ((_S, _S, _T), 2), ((_T, None, None), 1), ((_T, None, _T), 1), ((_T, _S, None), 3),
             ((_T, _P, None), 3))


def trio_waves(wave):
    waves, mod = TRIO_SETS[clamp(wave, 0, 15)]
    out = {"MOD": mod}
    for i, w in enumerate(waves):
        out["W%d" % (i + 1)] = w if w is not None else 0
        out["LVL%d" % (i + 1)] = 100 if w is not None else 0
    return out


def fit(uid, chosen):
    labels = {name: (lo, hi) for name, lo, hi in FUNE_EDIT[uid]}
    return {k: clamp(v, *labels[k]) for k, v in chosen.items() if k in labels}


def read_track(t, vals, engine, steps, patch, np, song):
    def warn(text):
        song.warn.append("track %d: %s" % (t + 1, text))
    mapped = ENG.get(engine)
    if mapped is None:
        warn("Felucca %s is not in Fune; the notes stay, the sound is Retro" % ENG_NAME.get(engine, "engine %d" % engine))
        mapped = ENG[0]
    uid, ver, nparam = mapped
    ev = vals[-8:]
    if engine == 1:
        warn("Felucca Digital loads as FM6 (as Felucca 1.0 does)")
    if uid == b"KFM6":
        params = fm6_sound(patch, ev)
    elif uid == b"DRUM":
        params = {}
        if ev[0]:
            warn("the drum kit %d is the standard kit" % ev[0])
    else:
        chosen, lost = engine_sound(engine, ev, host(vals, P_FTYPE))
        for text in lost:
            warn(text)
        params = fit(uid, chosen)
    gone = [name for name, i in (("DIST", P_DIST), ("CHORUS", P_CHOR), ("INSERT", P_ITYPE), ("SLICER", P_SLCR),
                                 ("LFO SYNC", P_LSYNC)) if host(vals, i)]
    if gone:
        warn("not carried: %s" % ", ".join(gone))

    drum = uid == b"DRUM"
    loop, factor = song.loop[t], song.factor[t]
    line = cells(steps, loop, factor, song.total, drum)
    played = steps[:min(loop, 64)]
    if any(sounds(s) and s["slide"] for s in played):
        warn("slides are not carried")
    if any(sounds(s) and s["prob"] == 101 for s in played):
        warn("steps with chance 0 are left out")
    if drum and any(s["time"] == ST_NOTE and s["n"] for s in played):
        warn("notes on the drum track are not carried (its hits are)")
    if not drum and any(s["time"] == ST_NOTE and s["hit"] for s in played):
        warn("drum hits on a synth track are not carried")

    lanes = [[0] * 8 for _ in range(4)]
    strong = [[0] * 8 for _ in range(4)]
    chance = [0, 0, 0, 0]
    for at, (st, time) in enumerate(line):
        if st is None or time != ST_NOTE:
            continue
        pat, step = at >> 4, at & 15
        cond = chance_of(st["prob"])
        if cond is None:
            continue
        if cond and sounds(st):
            chance[pat] |= cond << (step * 4)
        if drum:
            for lane in range(8):
                if st["hit"] >> lane & 1:
                    lanes[pat][lane] |= 1 << step
                    if st["accent"] or st["acc"] >> lane & 1:
                        strong[pat][lane] |= 1 << step
    notes = [] if drum else rebuild_notes(line, host(vals, P_SQNT, 1) == 0, warn)
    kit = None
    if drum:
        kit = []
        for lane in range(8):
            lvl = host(vals, 83 + lane, 127)
            kit.append([DRUM_PIECE[lane], ev[1] if engine == 10 else DRUM_TUNE[lane],
                        ev[2] if engine == 10 else 64, ev[3] if engine == 10 else 64,
                        clamp(lvl * 100 // 127, 0, 127), 0, 50, 50, 0, 50])
    return {
        "uid": uid, "ver": ver, "nparam": nparam, "params": params, "notes": notes,
        "lanes": lanes, "strong": strong, "kit": kit, "chance": chance, "vals": vals, "np": np,
        "felucca_engine": engine,
        "fm6": fm6_ops(patch) if uid == b"KFM6" else None,
        "level": clamp(host(vals, 0, 127) * 88 // 127, 0, 100), "pan": pan_of(host(vals, 39, 0)),
    }


def pan_of(v):
    """Felucca's PAN (-64..63, 0 the centre) -> Fune's (0..100, 50 the centre)."""
    return clamp(50 + (v * 100 + 63) // 127 if v else 50, 0, 100)


def fm6_ops(patch):
    ops = []
    for i in range(6):
        o = patch[i * 17:(i + 1) * 17]
        coarse = (o[15] >> 1) & 31
        level = o[14] & 127
        r1, r4 = o[0] & 127, o[3] & 127
        ratio = 0 if coarse == 0 else clamp(coarse, 1, 16)
        ops.append([ratio, clamp(level * 99 // 99, 0, 99), clamp(r1 * 99 // 99, 0, 99), clamp((99 - r4) if r4 < 99 else 0, 0, 99)])
        ops[-1][1] = clamp(level, 0, 99)
        ops[-1][2] = clamp(r1, 0, 99)
        ops[-1][3] = clamp(99 - min(r4, 99), 0, 99)
    return ops


def fm6_sound(patch, ev):
    alg = ev[0] if 1 <= ev[0] <= 32 else (patch[110] & 31) + 1   # (0: the patch's own)
    fb = clamp((patch[111] & 7) + ev[1], 0, 7)                   # (FB is an offset on the patch's)
    return {"ALG": alg, "FB": fb, "OP": 1, "PITCH": 0}


def rebuild_notes(line, nudged, warn):
    """Steps and ties -> notes: [at, length, note, velocity, nudge in 1/12 step, hits]. Nudges play in Felucca only
    with QNTZ off (`nudged`)."""
    notes, cut = [], False
    for pat in range(len(line) // 16):
        open_notes = []   # [start, pitch, vel, nudge, ratch]
        for step in range(16):
            st, time = line[pat * 16 + step]
            if time == ST_TIE:
                if step == 0 and pat:
                    cut = True
                continue
            for item in open_notes:
                notes.append([pat << 4 | item[0], step - item[0], item[1], item[2], item[3], item[4]])
            open_notes = []
            if time != ST_NOTE or st is None or chance_of(st["prob"]) is None:
                continue
            nudge = clamp(int(round(st["nudge"] * 12 / 16.0)), -5, 6) if nudged else 0
            vel = 127 if st["accent"] else st["vel"] or 96
            for j in range(st["n"]):
                if st["note"][j]:
                    open_notes.append([step, st["note"][j], vel, nudge, st["ratch"]])
        for item in open_notes:
            notes.append([pat << 4 | item[0], 16 - item[0], item[1], item[2], item[3], item[4]])
    if cut:
        warn("a note tied over 16 steps ends at the pattern's end")
    if len(notes) > NOTES_MAX:
        warn("%d notes; the first %d kept" % (len(notes), NOTES_MAX))
    return notes[:NOTES_MAX]


def read_motion(song, blob, np):
    count = blob[0]
    song.motion_on = blob[1] & 0x0F
    if count > 128:
        song.warn.append("motion count %d is outside 0..128; motion skipped" % count)
        return
    e0 = np - 8
    lost = 0
    for i in range(count):
        place, param, value = blob[4 + i * 3], blob[5 + i * 3], struct.unpack_from("<b", blob, 6 + i * 3)[0]
        track, step = place >> 6, place & 63
        if track >= 4 or step >= song.loop[track]:   # (past the track's LEN: never played)
            continue
        is_lock = bool(param & MOTION_LOCK)
        mapped = map_motion_param(song.tracks[track], param & 0x7F, e0, value)
        if not mapped:
            lost += 1
            continue
        factor = song.factor[track]
        span = min(song.loop[track] * factor, 64)
        for at in range(step * factor, song.total, span):
            for code, val in mapped:
                (song.locks if is_lock else song.motion).append((at, track, 0, code, val))
    if lost:
        song.warn.append("%d locks and motion points are on values Fune cannot automate; left out" % lost)


# the engine values a motion point can follow: Felucca's value (its place in the eight) -> Fune's labels
E_LABELS = {
    0: {1: ("DTN",), 2: ("LVL1", "LVL2"), 3: ("NOIS",), 4: ("CUT",), 5: ("RES",), 6: ("DRV",), 7: ("KTR",)},
    2: {0: ("WAVE1",), 2: ("DCW1", "DCW2"), 4: ("DTN",), 6: ("SUB",), 7: ("FOLD",)},
    3: {2: ("DUTY",), 3: ("SRATE",), 4: ("SWP",), 5: ("VIB",), 6: ("ARP",), 7: ("TONE",)},
    5: {0: ("VOWL",), 1: ("VOW2",), 2: ("MOVE",), 3: ("SHFT",), 4: ("TONE",), 5: ("BRTH",), 6: ("RES",)},
    6: {1: ("INT2",), 2: ("INT3",), 3: ("DTN",), 4: ("MODE",), 5: ("CUT",), 6: ("RES",), 7: ("PW",)},
    7: {5: ("CLICK",), 6: ("DRV",), 7: ("ROTR",)},
    11: {1: ("COLOR",)},
}


def map_motion_param(tr, pid, e0, value):
    """-> [(value code in the file, value)], empty when Fune has nothing to move."""
    if pid == P_LEVEL:
        return [(LOCK_FILE_LEVEL, clamp(max(value, 0) * 88 // 127, 0, 100))]
    if pid == P_PAN:
        return [(LOCK_FILE_PAN, pan_of(value))]
    if not e0 <= pid < e0 + 8:
        return []
    uid, engine, e_i = tr["uid"], tr["felucca_engine"], pid - e0
    ev = tr["vals"][-8:]
    names = E_LABELS.get(engine, {}).get(e_i, ())
    if engine == 0 and e_i == 2 and ev[0] == 6:
        names = ("SUB",)
    if not names:
        return []
    ev = list(ev)
    ev[e_i] = value
    sound = fit(uid, engine_sound(engine, ev)[0])
    return [(idx, sound[name]) for idx, (name, _, _) in enumerate(FUNE_EDIT[uid]) if name in names and name in sound]


def w8(out, v):
    out.append(v & 255)


def w16(out, v):
    w8(out, v)
    w8(out, v >> 8)


def w32(out, v):
    w16(out, v)
    w16(out, v >> 16)


def chunk(out, tag, payload):
    out.extend(tag)
    w16(out, len(payload))
    out.extend(payload)


def bias(v):
    return clamp(v, -128, 127) + 128


def write_song(song):
    body = bytearray()
    glob = bytearray()
    w8(glob, song.bpm); w8(glob, song.swing); w8(glob, song.clock); w8(glob, song.mute); w8(glob, 0); w8(glob, 4)
    chunk(body, b"GLOB", glob)
    pats = song.total // 16
    if pats > 1:   # scene i plays every track's pattern i; the chain goes through them and loops
        scenes = bytearray()
        for i in range(pats):
            scenes.extend((i, 4, i | i << 4, i | i << 4))
        chunk(body, b"SCN2", scenes)
        chain = bytearray([pats])
        for i in range(pats):
            chain.extend((i, 1))
        chain.append(1)
        chunk(body, b"CHAN", chain)
    if song.name:
        chunk(body, b"NAME", song.name.encode("ascii"))
    play = bytearray([4])
    play_any = False
    for t, tr in enumerate(song.tracks):
        trak = bytearray()
        w8(trak, t)
        trak.extend(tr["uid"][::-1])   # K_UID stores the first character in the high byte; the file is little-endian
        w8(trak, tr["ver"])
        w8(trak, TRACK_COLOURS[t])
        w8(trak, 0)
        labels = FUNE_EDIT[tr["uid"]]
        w8(trak, len(labels))
        chosen = tr["params"]
        for name, lo, hi in labels:
            w16(trak, param_id(name))
            w8(trak, bias(chosen[name] if name in chosen else default_of(tr["uid"], name)))
        chunk(body, b"TRAK", trak)
        if tr["fm6"]:
            fm = bytearray([t])
            for op in tr["fm6"]:
                for v in op:
                    w8(fm, bias(v))
            chunk(body, b"FM6P", fm)
        if tr["kit"] is not None:
            accented = any(any(p) for p in tr["strong"])
            drm = bytearray([t, 3 if accented else 1])
            for pat in range(4):
                for lane in range(8):
                    w16(drm, tr["lanes"][pat][lane])
            for lane in tr["kit"]:
                drm.extend(lane)
            if accented:
                for pat in range(4):
                    for lane in range(8):
                        w16(drm, 0)                     # weak
                        w16(drm, tr["strong"][pat][lane])
            chunk(body, b"DRM2", drm)
        else:
            notes = tr["notes"]
            rol = bytearray([t, len(notes)])
            for at, ln, note, vel, nudge, ratch in notes:
                fx = (nudge & 15) | (((ratch - 1) & 3) << 4)
                w8(rol, at); w8(rol, ln); w8(rol, (note & 127) | (0x80 if fx else 0)); w8(rol, vel & 127)
                if fx:
                    w8(rol, fx & 0x3F)
            chunk(body, b"ROL2", rol)
        pr = prms(t, tr)
        if pr:
            chunk(body, b"PRMS", pr)
        if any(tr["chance"]):
            cond = bytearray([t])
            for pat in range(4):
                w32(cond, tr["chance"][pat] & 0xFFFFFFFF)
                w32(cond, (tr["chance"][pat] >> 32) & 0xFFFFFFFF)
            chunk(body, b"COND", cond)
        play.extend(play_track(tr))
        play_any = True
    if len(song.locks) > POINTS_MAX:
        song.warn.append("%d step points (locks); the first %d kept" % (len(song.locks), POINTS_MAX))
    if len(song.motion) > POINTS_MAX:
        song.warn.append("%d motion points; the first %d kept" % (len(song.motion), POINTS_MAX))
    if song.locks:
        locks = bytearray()
        for at, track, lane, code, value in song.locks[:POINTS_MAX]:
            w8(locks, at); w8(locks, (track << 4) | (lane & 7)); w8(locks, code); w8(locks, bias(value))
        chunk(body, b"LOCK", locks)
    if play_any:
        chunk(body, b"PLAY", play)
    if song.motion or song.motion_on != 0x0F:
        mot = bytearray([song.motion_on & 0x0F])
        for at, track, lane, code, value in song.motion[:POINTS_MAX]:
            w8(mot, at); w8(mot, (track << 4) | (lane & 7)); w8(mot, code); w8(mot, bias(value))
        chunk(body, b"MOTN", mot)
    out = bytearray(b"KRSG")
    w16(out, 2)
    w16(out, len(body))
    out.extend(body)
    c = crc16(out)
    w16(out, c)
    return bytes(out)


def default_of(uid, name):
    # Only used when the import did not set the label. These are Fune's engine defaults.
    d = {
        b"KANL": {"GLIDE": 0, "DTN": 8, "LVL1": 110, "LVL2": 90, "SUBP": 1, "CUT": 90, "RES": 30, "KTR": 27, "ENV": 50, "LEVEL": 127, "VEL": 64},
        b"KPHS": {"DTN": 6, "DCW1": 27, "DCA1": 127, "WAVE2": 1, "DCW2": 19, "DCA2": 80, "KTR": 32, "LEVEL": 127, "VEL": 64},
        b"KTRI": {"INT2": 7, "INT3": -12, "DTN": 6, "W1": 1, "W3": 2, "PW": 64, "LVL1": 127, "LVL2": 90, "LVL3": 50, "CUT": 80, "RES": 40, "KTR": 27, "ENV": 50, "LEVEL": 127, "VEL": 64},
        b"KLOF": {"DUTY": 2, "RATE": 2, "NLVL": 80, "COLOR": 80, "TONE": 127, "STEP": 1, "LEVEL": 127, "VEL": 64},
        b"KOGN": {"ROTR": 1, "PERC": 2, "16'": 8, "5.3'": 8, "8'": 8, "CLICK": 10, "LEVEL": 127},
        b"KFM6": {"ALG": 5, "OP": 1, "RATIO": 1, "LEVL": 90, "ATK": 80, "REL": 40},
        b"KFMT": {"RES": 64, "BRTH": 12, "TONE": 80, "VIB": 24, "VRAT": 64, "LEVEL": 110, "VOW2": 64, "VEL": 64, "FADE": 13},
        b"DRUM": {"LVL": 100, "PAN": 50, "TUNE": 64, "TONE": 64, "DCAY": 64, "PDEP": 50, "PTIM": 50, "KTUN": 64, "KDCY": 64},
    }
    return d.get(uid, {}).get(name, 0)


def prms(t, tr):
    v = tr["vals"]
    entries = []
    def add(page, idx, value, default):
        if value != default:
            entries.append((page, idx, value))
    add(1, 0, tr["level"], 88)
    add(1, 1, tr["pan"], 50)
    add(1, 2, pct100(host(v, P_REV, 0)), 0)   # the first bus is the reverb, the second the delay
    add(1, 3, pct100(host(v, P_DLY, 0)), 0)
    for i, src in enumerate((1, 2, 3, 4)):
        add(3, i, pct100(host(v, src, 0)), 50)
    add(5, 0, clamp(50 + host(v, 6, 0), 0, 100), 50)
    add(5, 1, clamp(50 + host(v, 5, 0), 0, 100), 50)
    add(5, 2, clamp(50 + host(v, 7, 0), 0, 100), 50)
    add(5, 3, clamp(50 + host(v, 8, 0), 0, 100), 50)
    lfo_def = (60, 0, 0, 0, 0, 0, 0, 0)
    lfo_src = (9, 10, 11, 12, 13, 14, 15, 16)
    for i, src in enumerate(lfo_src):
        add(8, i, host(v, src, lfo_def[i]), lfo_def[i])
    arp_def = (0, 2, 1, 64, 0)
    for i, src in enumerate((17, 18, 19, 20)):
        add(9, i, host(v, src, arp_def[i]), arp_def[i])
    add(9, 4, 1 if host(v, 23, 0) else 0, 0)
    for i, src in enumerate((25, 26, 27, 28)):
        add(10, i, host(v, src, 0), 0)
    if not entries:
        return b""
    out = bytearray([t])
    for page, idx, value in entries:
        w8(out, page); w8(out, idx); w8(out, bias(value))
    return bytes(out)


def play_track(tr):
    v = tr["vals"]
    out = bytearray()
    lfo2 = [60, 0, host(v, 91, 0), 0, 0, 0, 0, 0]
    for x in lfo2:
        w8(out, bias(x))
    # Fune matrix sources: Off LFO LFO2 ENV VEL KEY RAND. Felucca has more; unmapped sources become Off.
    src_map = {0: 0, 1: 1, 2: 3, 3: 4, 4: 5, 5: 6}
    dst_map = {0: 0, 1: 1, 2: 2, 3: 3, 4: 4}
    for slot in range(4):
        src = host(v, 49 + slot * 3, 0)
        dst = host(v, 50 + slot * 3, 0)
        amt = host(v, 51 + slot * 3, 0)
        w8(out, bias(src_map.get(src, 0)))
        w8(out, bias(dst_map.get(dst, 0)))
        w8(out, bias(amt))
    w8(out, clamp(host(v, 37, 0), 0, 3))
    w8(out, clamp(host(v, 38, 0), 0, 127))
    w8(out, clamp(host(v, 81, 0), 0, 9))
    w8(out, clamp(host(v, 82, 0), 0, 4))
    return out


def load_input(path):
    raw = Path(path).read_bytes()
    if raw[:1] == b"{":
        doc = json.loads(raw)
        if doc.get("format") != "felucca-backup" or doc.get("version") != 1:
            raise ValueError("not a felucca-backup file")
        projects = []
        for obj in doc.get("objects", []):
            if obj.get("id") not in (0, 2, 3, 4, 5) or not obj.get("size"):
                continue
            data = base64.b64decode(obj["data"])
            if len(data) != obj["size"] or (zlib.crc32(data) & 0xFFFFFFFF) != obj["crc"]:
                raise ValueError("backup object %s failed its checksum" % obj.get("id"))
            projects.append((obj["id"], data))
        if not projects:
            raise ValueError("backup has no project")
        return projects
    return [(0, raw)]


def main(argv):
    if len(argv) != 3:
        sys.stderr.write("usage: felucca_import.py IN OUT.fune|OUTDIR\n")
        return 2
    projects = load_input(argv[1])
    out = Path(argv[2])
    if len(projects) == 1 and out.suffix == ".fune":
        song = read_project(projects[0][1])
        out.write_bytes(write_song(song))
        for w in song.warn:
            sys.stderr.write(w + "\n")
        print("%s: %d bytes" % (out, out.stat().st_size))
        return 0
    out.mkdir(parents=True, exist_ok=True)
    made = set()
    for ident, data in projects:
        where = "the music in hand" if ident == 0 else "project slot %d" % (ident - 1)
        try:
            song = read_project(data)
        except ValueError as e:   # an older slot does not stop the others
            sys.stderr.write("%s: %s; skipped\n" % (where, e))
            continue
        name = song.name or ("song" if ident == 0 else "slot%d" % (ident - 1))
        while name in made:
            name += "-%d" % ident
        made.add(name)
        path = out / ("%s.fune" % name)
        path.write_bytes(write_song(song))
        for w in song.warn:
            sys.stderr.write("%s: %s\n" % (path.name, w))
        print("%s: %d bytes" % (path, path.stat().st_size))
    return 0 if made else 1


if __name__ == "__main__":
    sys.exit(main(sys.argv))
