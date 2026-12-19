#!/bin/sh
# backup.sh — timestamped snapshot of everything monochrome-desktop touches. Prints the directory.
set -e
TS=$(date +%Y%m%d-%H%M%S)
B="$HOME/.local/share/monodesk/backups/$TS"
mkdir -p "$B"
for ch in xfce4-panel xfce4-desktop xfce4-keyboard-shortcuts xfwm4 xsettings xfce4-notifyd xfce4-screensaver xfce4-power-manager; do
  xfconf-query -c $ch -l -v > "$B/$ch.xfconf.txt" 2>/dev/null || true
  cp "$HOME/.config/xfce4/xfconf/xfce-perchannel-xml/$ch.xml" "$B/" 2>/dev/null || true
done
cp -r "$HOME/.config/xfce4/panel" "$B/panel-dir" 2>/dev/null || true
cp -r "$HOME/.config/autostart" "$B/autostart" 2>/dev/null || true
cp "$HOME/.config/gtk-3.0/gtk.css" "$B/gtk.css" 2>/dev/null || true
cp "$HOME/.claude/statusline.sh" "$B/statusline.sh" 2>/dev/null || true
xbps-query -l > "$B/packages.txt" 2>/dev/null || true
echo "$B" > "$HOME/.local/share/monodesk/backups/LATEST"
[ -f "$HOME/.local/share/monodesk/backups/ORIGINAL" ] || echo "$B" > "$HOME/.local/share/monodesk/backups/ORIGINAL"
echo "$B"
