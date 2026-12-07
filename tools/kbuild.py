#!/usr/bin/env python3
# SPDX-License-Identifier: MPL-2.0
# Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments
"""Read platforms/platforms.toml: what a platform builds (its sources, defines and flags). See the file's head. Python 3.11+ (tomllib).

    kbuild.py PLATFORM sources|defines|cflags|profile     (space-separated, for a shell)
    kbuild.py --group NAME [--cmake]                       (one group; --cmake: ';'-separated, for CMake)"""
import sys
import tomllib
from pathlib import Path

ROOT = Path(__file__).resolve().parents[1]


def load():
    with open(ROOT / "platforms" / "platforms.toml", "rb") as f:
        return tomllib.load(f)


def main(argv):
    cfg = load()
    groups = cfg["groups"]
    if len(argv) >= 2 and argv[0] == "--group":
        files = groups[argv[1]]
        print((";" if "--cmake" in argv else " ").join(files))
        return 0
    if len(argv) != 2:
        sys.exit(__doc__)
    name, what = argv
    p = cfg["platform"].get(name)
    if p is None:
        sys.exit("kbuild.py: no platform %r (%s)" % (name, ", ".join(cfg["platform"])))
    if what == "sources":
        out = [f for g in p.get("groups", []) for f in groups[g]] + p.get("sources", [])
        for f in out:
            if not (ROOT / f).exists():
                sys.exit("kbuild.py: %s: no %s" % (name, f))
    elif what == "defines":
        out = ["-D%s" % k if v == "" else "-D%s=%s" % (k, v) for k, v in p.get("defines", {}).items()]
    elif what == "cflags":
        out = p.get("cflags", [])
    elif what == "profile":
        out = [p.get("profile", "")]
    else:
        sys.exit(__doc__)
    print(" ".join(out))
    return 0


if __name__ == "__main__":
    sys.exit(main(sys.argv[1:]))
