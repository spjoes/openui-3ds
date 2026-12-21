#!/usr/bin/env bash
# Assembles the browser demo in web/dist: this folder's page, the GAEMBOY 3DS Web emulator files
# (Azahar compiled to WebAssembly, GPLv3) at a pinned build, and an openui3ds.3dsx.
# usage: web/build.sh [path/to/openui3ds.3dsx]     (default: ./openui3ds.3dsx)
set -euo pipefail
HERE="$(cd "$(dirname "$0")" && pwd)"
DIST="$HERE/dist"
APP="${1:-openui3ds.3dsx}"
EMU_REPO="https://raw.githubusercontent.com/DomenicoGonnelli/gaemboy-3ds-web"
EMU_BUILD="0441d8f3e350160fc8487b6c9205eb61bc64765e"   # gh-pages commit of the deployed build
EMU_FILES="gaemboy3ds.js gaemboy3ds.wasm gaemboy3ds-worker.js gaemboy3ds-archive.js
           gaemboy3ds-rommirror.js gaemboy3ds-audio.js coi-sw.js SOURCE.txt"

rm -rf "$DIST" && mkdir -p "$DIST"
for f in $EMU_FILES; do
  curl -fsSL --retry 3 -o "$DIST/$f" "$EMU_REPO/$EMU_BUILD/$f"
done
cp "$HERE/index.html" "$HERE/app.js" "$HERE/style.css" "$DIST/"
# Pages lets browsers cache for 10 minutes: stamp the page's own files so a new index.html
# never runs a stale app.js.
VER="$(git -C "$HERE" rev-parse --short HEAD 2>/dev/null || date +%s)"
sed -i.bak -e "s|href=\"style.css\"|href=\"style.css?v=$VER\"|" -e "s|src=\"app.js\"|src=\"app.js?v=$VER\"|" "$DIST/index.html"
rm "$DIST/index.html.bak"
cp -R "$HERE/assets" "$HERE/vendor" "$DIST/"
cp "$APP" "$DIST/openui3ds.3dsx"

# The emulator has no network, so the images the built-in demos link to go on its virtual SD card.
# The app reads an offline copy of an image URL before it downloads it. The copy's name is the URL
# without the scheme, with each character other than a letter, digit, '.' or '-' replaced by '_'
# (offlinePath in src/openui3ds/image_cache.cpp). A link that isn't an image is skipped.
mkdir -p "$DIST/offline"
names=()
for url in $(grep -o 'https://[^"\\ )]*' "$HERE/../app/demos.hpp" | sort -u); do
  name="$(printf '%s' "${url#*://}" | sed 's/[^A-Za-z0-9.-]/_/g')"
  type="$(curl -fsSL --retry 3 -o "$DIST/offline/$name" -w '%{content_type}' "$url" || true)"
  if [[ "$type" == image/* ]]; then
    names+=("$name")
  else
    rm -f "$DIST/offline/$name"
    echo "skipped $url (${type:-download failed})" >&2
  fi
done
{
  printf '['
  sep=''
  for n in ${names[@]+"${names[@]}"}; do printf '%s"%s"' "$sep" "$n"; sep=','; done
  printf ']\n'
} > "$DIST/offline/index.json"

# GAEMBOY's worker puts only the game on the SD card. Teach it to also write the files the page
# passes as `sdFiles` ({ path under sdmc:/, data }) before the emulator starts.
python3 - "$DIST/gaemboy3ds-worker.js" <<'PY'
import sys
p = sys.argv[1]
s = open(p).read()
anchor = "          m.removeRunDependency('gb3ds-idbfs');"
if s.count(anchor) != 1:
    sys.exit("gaemboy3ds-worker.js changed: can't add sdFiles")
s = s.replace(anchor, """          for (const f of data.sdFiles || []) {
            try {
              const path = `${SAVES}/Azahar/sdmc/${f.path}`;
              ensurePath(FS, path.slice(0, path.lastIndexOf('/')));
              FS.writeFile(path, f.data);
            } catch (err) {
              logLine(`[openui3ds] could not write sdmc:/${f.path}: ${err}`);
            }
          }
""" + anchor)
open(p, 'w').write(s)
PY
touch "$DIST/.nojekyll"
echo "web/dist ready: serve it with python3 web/serve.py"
