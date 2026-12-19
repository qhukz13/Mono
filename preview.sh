#!/bin/sh
# MONO 2.0 design preview — isolated from the installed desktop.
#
#   ./preview.sh A | B | C     open the isolated fullscreen preview window for a concept (Q quits)
#   ./preview.sh A --live      same, but project/agent actions really launch zed / kitty / agents
#   ./preview.sh A --window 1280   scaled window instead of fullscreen
#   ./preview.sh shots         render every concept × state to design-review/shots/ (no window)
#   ./preview.sh test          keyboard / mouse / hit-test self-test on an off-screen render
#   ./preview.sh bench         provider and render costs on this machine
#
# Nothing here touches ~/.config/monodesk, the running monodesk, the panel, shortcuts or agent configs.
# Only one preview process runs at a time; it runs in the foreground, so closing it leaves nothing behind.
set -e
here=$(cd "$(dirname "$0")" && pwd)
make -s -C "$here/preview" -j2 >/dev/null
bin="$here/preview/build/mono2-preview"
pkill -x mono2-preview 2>/dev/null || true          # never leave several preview windows around
export MONO2_DIR="$here/preview"
case "${1:-B}" in
  shots)
    rm -f "$here"/design-review/shots/[ABC]-*.png
    "$bin" --shots "$here/design-review/shots" 2>/dev/null
    cp "$here/docs/screenshots/10-desktop-redesigned.png" "$here/design-review/shots/current-desktop.png"
    ;;
  test)  exec "$bin" --selftest 2>/dev/null ;;
  bench) exec "$bin" --bench 2>/dev/null ;;
  a|A|b|B|c|C) c=$1; shift; exec "$bin" "$c" "$@" ;;
  *) sed -n '2,11p' "$0"; exit 2 ;;
esac
