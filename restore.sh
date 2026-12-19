#!/bin/sh
# restore.sh [BACKUP_DIR] — put Xfce back exactly as it was in a backup (default: the ORIGINAL pre-install one).
# Restores panel, shortcuts, workspaces, desktop and notification settings, GTK CSS and the Claude status line.
set -e
cd "$(dirname "$0")"
B=${1:-$(cat "$HOME/.local/share/monodesk/backups/ORIGINAL" 2>/dev/null)}
[ -d "$B" ] || { echo "backup not found: $B"; exit 1; }
echo ":: restoring from $B"
for ch in xfce4-panel xfce4-keyboard-shortcuts xfwm4 xfce4-desktop xfce4-notifyd xsettings; do
  [ -f "$B/$ch.xml" ] && python3 scripts/xfconf-restore.py "$ch" "$B/$ch.xml"
done
[ -f "$B/gtk.css" ] && cp "$B/gtk.css" "$HOME/.config/gtk-3.0/gtk.css"
[ -f "$B/statusline.sh" ] && cp "$B/statusline.sh" "$HOME/.claude/statusline.sh"
xfce4-panel -r
echo ":: done"
