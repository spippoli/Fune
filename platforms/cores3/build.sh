#!/bin/sh
# SPDX-License-Identifier: MPL-2.0
# Copyright (C) 2026 Leo Kuroshita (@kurogedelic), Hügelton Instruments
# Kreisel for the M5Stack CoreS3: build/cores3/kreisel_cores3.bin (the app) and the images to flash it whole.
#
#   platforms/cores3/build.sh             build (ESP-IDF 5.5 in Docker: the image espressif/idf:v5.5)
#   platforms/cores3/build.sh flash PORT  build, then flash over USB from the Mac (esptool from pip: pip install esptool)
#   IDF_DOCKER_IMAGE   default espressif/idf:v5.5
#
# What it builds and how comes from platforms/platforms.toml ([platform.cores3]) through tools/kbuild.py, read here on the host
# (it needs Python 3.11) into build/cores3/gen/kbuild.cmake, with the generated fonts, icons and tables. The IDF build itself
# lives in a Docker volume (kreisel-cores3-build), not in the repository; the images come back to build/cores3.
# The flash: the app at 0x10000; the "storage" partition (SAVE's songs, presets, settings) is not written by a flash of the app.
set -e
cd "$(dirname "$0")/../.."
ROOT=$(pwd)
OUT=build/cores3
GEN=$OUT/gen
IMG=${IDF_DOCKER_IMAGE:-espressif/idf:v5.5}
PY=${PYTHON:-python3}
mkdir -p "$GEN"

# 1. generated UI data and the effects' tables (the same generators as the CMake build)
"$PY" tools/gen_aa_font.py "$GEN/ui_fonts.h" --preset inter-tight >/dev/null
"$PY" tools/gen_vec_font.py "$GEN/ui_vfonts.h" >/dev/null
"$PY" tools/gen_icons.py "$GEN/ui_icons.h" >/dev/null
"$PY" third_party/pendel-dsp/gen_tables.py "$GEN/pd_tables.h" --fs 44100 >/dev/null
"$PY" -I -c "import sys; d=open(sys.argv[1],'rb').read(); open(sys.argv[2],'w').write('/* examples/coldwire.krs (written by platforms/cores3/build.sh) */\nstatic const unsigned char COLDWIRE_KRS[%d] = {%s};\n' % (len(d), ','.join(str(b) for b in d)))" examples/coldwire.krs "$GEN/coldwire_krs.h"   # the demo song, built in

# 2. the list (platforms/platforms.toml), for the IDF's CMake
{
    echo "# written by platforms/cores3/build.sh from platforms/platforms.toml"
    echo "set(KREISEL_ROOT /work)"
    echo "set(KREISEL_SOURCES $("$PY" -I tools/kbuild.py cores3 sources))"
    echo "set(KREISEL_DEFINES $("$PY" -I tools/kbuild.py cores3 defines | sed 's/-D//g'))"
} > "$GEN/kbuild.cmake.new"
cmp -s "$GEN/kbuild.cmake.new" "$GEN/kbuild.cmake" 2>/dev/null && rm "$GEN/kbuild.cmake.new" || mv "$GEN/kbuild.cmake.new" "$GEN/kbuild.cmake"

# 3. the IDF build, in Docker
docker info >/dev/null 2>&1 || { echo "build.sh: Docker is not running (colima start)"; exit 1; }
docker volume create kreisel-cores3-build >/dev/null
docker run --rm -v "$ROOT:/work" -v kreisel-cores3-build:/idfbuild -e KREISEL_GEN=/work/$GEN -w /work/platforms/cores3 "$IMG" sh -c "
  set -e
  idf.py -B /idfbuild -D SDKCONFIG=/idfbuild/sdkconfig build
  cp /idfbuild/kreisel_cores3.bin /idfbuild/kreisel_cores3.elf /idfbuild/kreisel_cores3.map /work/$OUT/
  cp /idfbuild/bootloader/bootloader.bin /idfbuild/partition_table/partition-table.bin /work/$OUT/
  python -m esp_idf_size /idfbuild/kreisel_cores3.map > /work/$OUT/size.txt 2>/dev/null || true"
echo "cores3: $OUT/kreisel_cores3.bin (+ bootloader.bin, partition-table.bin; sizes in $OUT/size.txt)"

if [ "$1" = flash ]; then
    [ -n "$2" ] || { echo "build.sh flash PORT (ls /dev/cu.usbmodem*)"; exit 1; }
    "$PY" -m esptool --chip esp32s3 -p "$2" -b 921600 write_flash 0x0 "$OUT/bootloader.bin" 0x8000 "$OUT/partition-table.bin" \
        0x10000 "$OUT/kreisel_cores3.bin"
fi
