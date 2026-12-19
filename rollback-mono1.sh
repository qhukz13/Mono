#!/bin/sh
# rollback-mono1.sh — return to the MONO 1.0 desktop exactly as it was installed before MONO 2.0.
# Restores the MONO 1 binaries, config, panel and shortcuts from ~/.local/share/monodesk/mono1/ and removes the
# MONO 2 Claude hooks. Notes are never touched. The MONO 2 config is kept as monodesk.toml.mono2.
set -e
cd "$(dirname "$0")"
S="$HOME/.local/share/monodesk/mono1"
[ -d "$S" ] || { echo "no MONO 1 snapshot in $S"; exit 1; }
monodesk-ctl quit 2>/dev/null || true; sleep 1; pkill -x monodesk 2>/dev/null || true
cp "$HOME/.config/monodesk/monodesk.toml" "$HOME/.config/monodesk/monodesk.toml.mono2" 2>/dev/null || true
cp "$S/monodesk.toml" "$HOME/.config/monodesk/monodesk.toml"
for f in "$S"/bin/*; do install -m755 "$f" "$HOME/.local/bin/"; done
for ch in xfce4-panel xfce4-keyboard-shortcuts; do [ -f "$S/$ch.xml" ] && python3 scripts/xfconf-restore.py "$ch" "$S/$ch.xml"; done
python3 scripts/claude-hooks.py remove || true
rm -f "$HOME/.local/bin/monodesk-hook"
xfce4-panel -r
cd "$HOME" && setsid "$HOME/.local/bin/monodesk" >/dev/null 2>&1 < /dev/null &
sleep 1; echo ":: MONO 1.0 restored (git: tag mono-1.0). Reinstall MONO 2 with ./install.sh"
