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
touch "$DIST/.nojekyll"
echo "web/dist ready: serve it with python3 web/serve.py"
