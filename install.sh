#!/bin/sh
# install.sh — build and install the monochrome desktop customisation (idempotent, user-level only).
set -e
cd "$(dirname "$0")"; ROOT=$(pwd)
BIN="$HOME/.local/bin"; DATA="$HOME/.local/share/monodesk"; CONF="$HOME/.config/monodesk"
say() { printf '\033[1m::\033[0m %s\n' "$*"; }

avail=$(awk '/MemAvailable/{print int($2/1024)}' /proc/meminfo)
[ "$avail" -lt 500 ] && { echo "only ${avail} MiB RAM available — try again later"; exit 1; }

# the very first install keeps the pristine state as ORIGINAL; every run adds a timestamped backup
say "backup → $(sh scripts/backup.sh)"

say "build (make -j2)"
nice make -j2 >/dev/null

# MONO 1.0 rollback snapshot — taken once, before the first MONO 2 install (never overwritten)
M1="$DATA/mono1"
if [ ! -d "$M1" ] && [ -x "$BIN/monodesk" ] && ! strings "$BIN/monodesk" | grep -q monodesk-command-center; then
  say "MONO 1.0 snapshot → $M1"
  mkdir -p "$M1/bin"
  for f in monodesk monodesk-ctl monodesk-claude-capture monodesk-launcher; do [ -f "$BIN/$f" ] && cp "$BIN/$f" "$M1/bin/"; done
  cp "$CONF/monodesk.toml" "$M1/" 2>/dev/null || true
  for ch in xfce4-panel xfce4-keyboard-shortcuts; do cp "$HOME/.config/xfce4/xfconf/xfce-perchannel-xml/$ch.xml" "$M1/" 2>/dev/null || true; done
  cp "$HOME/.claude/settings.json" "$M1/claude-settings.json" 2>/dev/null || true
fi

say "install files"
mkdir -p "$BIN" "$DATA/logos" "$DATA/rofi" "$DATA/icons" "$CONF" "$HOME/.themes" "$HOME/.config/autostart"
install -m755 build/monodesk build/monodesk-hook scripts/monodesk-ctl scripts/monodesk-claude-capture scripts/monodesk-launcher "$BIN/"
cp assets/icons/*.svg "$DATA/icons/"
cp config/monodesk.toml "$DATA/monodesk.default.toml"
cp assets/logos/*.svg "$DATA/logos/"
cp themes/rofi/mono.rasi "$DATA/rofi/"
[ -f "$CONF/monodesk.toml" ] || cp config/monodesk.toml "$CONF/monodesk.toml"
grep -q '^\[clipboard\]' "$CONF/monodesk.toml" || sed -n '/^\[clipboard\]/,$p' config/monodesk.toml >> "$CONF/monodesk.toml"
say "config: add MONO 2 sections (existing values kept)"
python3 scripts/config-migrate.py config/monodesk.toml "$CONF/monodesk.toml" preview

say "Claude status-line capture hook (rate_limits only)"
SL="$HOME/.claude/statusline.sh"
if [ -f "$SL" ] && ! grep -q monodesk-claude-capture "$SL"; then
  line=$(grep -n '^input=$(cat)' "$SL" | head -1 | cut -d: -f1)
  [ -n "$line" ] && sed -i "${line}a\\
# monodesk: persist only rate_limits for the desktop quota widget (added by monochrome-desktop)\\
printf \"%s\" \"\$input\" | \"\$HOME/.local/bin/monodesk-claude-capture\" >/dev/null 2>\&1 \&" "$SL"
fi

say "Claude Code hooks → agent states (only {state, ts} per session; rollback: scripts/claude-hooks.py remove)"
[ -d "$HOME/.claude" ] && python3 scripts/claude-hooks.py install

say "GTK CSS (panel islands, menus, calendar, whisker menu)"
sh scripts/css-install.sh

say "notifications: Mono-Notify theme"
rm -rf "$HOME/.themes/Mono-Notify"; cp -r themes/Mono-Notify "$HOME/.themes/"
xfconf-query -c xfce4-notifyd -p /theme -s Mono-Notify
xfconf-query -c xfce4-notifyd -p /notify-location -r 2>/dev/null; xfconf-query -c xfce4-notifyd -p /notify-location -n -t string -s bottom-right  # clear of artwork and widgets
xfconf-query -c xfce4-notifyd -p /initial-opacity -s 1.0

say "grayscale font antialiasing (subpixel AA paints coloured fringes)"
xfconf-query -c xsettings -p /Xft/RGBA -s none

say "desktop: no icons"
xfconf-query -c xfce4-desktop -p /desktop-icons/style -n -t int -s 0 2>/dev/null || xfconf-query -c xfce4-desktop -p /desktop-icons/style -s 0

say "keyboard shortcuts"
sc() { xfconf-query -c xfce4-keyboard-shortcuts -p "/commands/custom/$1" -n -t string -s "$2" 2>/dev/null ||
       xfconf-query -c xfce4-keyboard-shortcuts -p "/commands/custom/$1" -s "$2"; }
sc "<Super>n" "monodesk-ctl notes"
sc "<Super>a" "monodesk-ctl cc"
sc "<Super>v" "monodesk-ctl clipboard"
sc "<Shift><Super>f" "monodesk-ctl focus"
sc "<Super>space" "monodesk-launcher"
sc "<Super>Escape" "xfce4-session-logout"

say "panel"
sh scripts/panel.sh

say "autostart"
cat > "$HOME/.config/autostart/monodesk.desktop" <<EOD
[Desktop Entry]
Type=Application
Name=monodesk
Comment=MONO desktop: agents, repositories, commits, notes, system, music, Command Center
Exec=$BIN/monodesk
OnlyShowIn=XFCE;
X-XFCE-Autostart-Override=true
NoDisplay=true
EOD

say "start"
sh "$ROOT/restart.sh"
say "done — status: ./status.sh"
