#!/bin/sh
# uninstall.sh — stop and remove monochrome-desktop, then restore the original Xfce settings.
# Notes (~/Notes), the config (~/.config/monodesk) and backups are kept.
cd "$(dirname "$0")"
monodesk-ctl quit 2>/dev/null; sleep 1; pkill -x monodesk 2>/dev/null
rm -f "$HOME/.config/autostart/monodesk.desktop"
rm -f "$HOME/.local/bin/monodesk" "$HOME/.local/bin/monodesk-ctl" "$HOME/.local/bin/monodesk-launcher" "$HOME/.local/bin/monodesk-hook"
python3 scripts/claude-hooks.py remove 2>/dev/null || true
rm -rf "$HOME/.config/xfce4/panel/launcher-14" "$HOME/.cache/monodesk/agents"
sh restore.sh "$@"
# remove the capture hook only after restore (restore brings back the original status line anyway)
[ -f "$HOME/.claude/statusline.sh" ] && sed -i '/monodesk/d' "$HOME/.claude/statusline.sh"
rm -f "$HOME/.local/bin/monodesk-claude-capture"
rm -rf "$HOME/.themes/Mono-Notify" "$HOME/.local/share/monodesk/logos" "$HOME/.local/share/monodesk/rofi"
echo ":: uninstalled (kept: ~/Notes, ~/.config/monodesk, ~/.local/share/monodesk/backups)"
