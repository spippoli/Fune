#!/bin/sh
# SPDX-License-Identifier: MPL-2.0
# Builds the browser module into platforms/web/dist/kreisel.js (WebAssembly inside it). Needs emcc and the baked fonts
# (build/gen, from the native CMake build: cmake --build build --target kreisel_fonts). What it builds: platforms/targets/web.toml, web_audio.toml.
set -e
cd "$(dirname "$0")/../.."
[ -f build/gen/ui_fonts.h ] && [ -f build/gen/pd_tables.h ] || { echo "no build/gen/ui_fonts.h or pd_tables.h: run cmake -S . -B build && cmake --build build --target kreisel_fonts kreisel_fx_tables" >&2; exit 1; }
mkdir -p platforms/web/dist
# what it builds (platforms/targets/): taken first, so a failure (no Python 3.11 tomllib) stops here, said
WEB_SRC=$(python3 -I tools/kbuild.py web sources); WEB_DEF=$(python3 -I tools/kbuild.py web defines)
AUD_SRC=$(python3 -I tools/kbuild.py web_audio sources); AUD_DEF=$(python3 -I tools/kbuild.py web_audio defines)
# the official plugins (extern/fune-plugins, a submodule): each compiled on its own, its kreisel_plugin renamed kplug_<name>, and
# linked into both modules (web_plugins.c registers them). Each keeps its folder's licence (MPL-2.0 or MIT).
[ -f extern/fune-plugins/epiano/epiano.c ] || { echo "no extern/fune-plugins: git submodule update --init" >&2; exit 1; }
mkdir -p platforms/web/dist/obj
PLUG_OBJ=""
for p in epiano acid macro ensemble vector; do   # (not MINI: GPL-3.0, it would make the whole module GPL)
  emcc -O2 -std=gnu11 -c -Isdk -Isrc -Iextern/fune-plugins/$p -Dkreisel_plugin=kplug_$p extern/fune-plugins/$p/$p.c -o platforms/web/dist/obj/$p.o
  PLUG_OBJ="$PLUG_OBJ platforms/web/dist/obj/$p.o"
done
EXPORTS=$(grep -o 'EMSCRIPTEN_KEEPALIVE [a-z0-9_ *]*kw_[a-z0-9_]*' platforms/web/kreisel_web.c | sed 's/.* \**//' | sed 's/^/_/' | paste -sd, -),_malloc,_free   # (malloc: the page hands bytes in, plugins.html)
emcc -O2 -std=gnu11 -Isrc -Isrc/ui -Ibuild/gen -Ithird_party/pendel-dsp \
  $WEB_DEF $WEB_SRC $PLUG_OBJ \
  -sMODULARIZE=1 -sEXPORT_NAME=KreiselModule -sSINGLE_FILE=1 -sENVIRONMENT=web,node -sALLOW_MEMORY_GROWTH=1 \
  -sEXPORTED_FUNCTIONS="$EXPORTS" -sEXPORTED_RUNTIME_METHODS=cwrap,UTF8ToString,HEAPU8 \
  -o platforms/web/dist/kreisel.js
echo "built platforms/web/dist/kreisel.js"
# the sound: the audio host alone, as a standalone WebAssembly module (no glue, no threads) for the AudioWorklet
emcc -O2 -std=gnu11 -Isrc -Ibuild/gen -Ithird_party/pendel-dsp $AUD_DEF $AUD_SRC $PLUG_OBJ \
  -sSTANDALONE_WASM=1 --no-entry -sALLOW_MEMORY_GROWTH=0 -sINITIAL_MEMORY=4194304 -sSTACK_SIZE=262144 -sERROR_ON_UNDEFINED_SYMBOLS=0  \
  -o platforms/web/dist/kreisel_audio.wasm
python3 - <<'PY'
import base64, json
w = open('platforms/web/dist/kreisel_audio.wasm', 'rb').read()
open('platforms/web/dist/kreisel_audio.js', 'w').write('window.KREISEL_AUDIO_WASM = "' + base64.b64encode(w).decode() + '";\nwindow.KREISEL_WORKLET = ' + json.dumps(open('platforms/web/worklet.js').read()) + ';\n')
PY
echo "built platforms/web/dist/kreisel_audio.wasm (+ .js: the base64 + worklet.js source, for the page)"
# one file with the module inside, for a viewer that cannot load the script next to the page
python3 - <<'PY'
import os, re
js = open('platforms/web/dist/kreisel.js').read().replace('</script>', '<\\/script>')
au = open('platforms/web/dist/kreisel_audio.js').read()
for src, out in (('index.html', 'standalone.html'), ('plugins.html', 'plugins.html')):
    if not os.path.exists('platforms/web/' + src): continue   # (the public tree has the app alone)
    html = open('platforms/web/' + src).read()
    html = html.replace('<script src="dist/kreisel.js"></script>', '<script>' + js + '</script>')
    html = html.replace('<script src="dist/kreisel_audio.js"></script>', '<script>' + au + '</script>')
    open('platforms/web/dist/' + out, 'w').write(html)
PY
echo "built platforms/web/dist/standalone.html, platforms/web/dist/plugins.html"
# the version an installed app updates by: a hash of every file that is served (sw.js imports this, so a changed build changes the
# service worker's bytes and the browser fetches it; the cache is named by it, the old one dropped)
python3 - <<'PY'
import hashlib
h = hashlib.sha256()
for f in ('app.html', 'manifest.webmanifest', 'icon.svg', 'icon-180.png', 'icon-192.png', 'icon-512.png', 'sw.js', 'dist/kreisel.js', 'dist/kreisel_audio.js', 'fm1_plugins_sheet.js', 'fm1_plugins.js', 'fune_library.js', 'transfer/transfer.js'):
    h.update(open('platforms/web/' + f, 'rb').read())
open('platforms/web/dist/version.js', 'w').write("self.FUNE_VERSION = '" + h.hexdigest()[:12] + "';\n")
PY
echo "built platforms/web/dist/version.js ($(cat platforms/web/dist/version.js | tr -d '\n'))"
