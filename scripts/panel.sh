#!/bin/sh
# panel.sh — reconfigure the existing xfce4-panel into three monochrome "islands" at the top edge.
# Reuses existing plugin ids (whiskermenu favourites etc. are preserved). Idempotent.
#   left   (panel-1): launcher · workspaces 01-04 · window buttons
#   center (panel-2): date · time  (built-in calendar popup on click)
#   right  (panel-3): tray · [keyboard] · volume · battery · session menu
set -e
q() { xfconf-query -c xfce4-panel "$@"; }
set_() { q -p "$1" -r 2>/dev/null || true; q -p "$1" -n -t "$2" -s "$3"; }   # recreate: types must match the panel's
PLUG=/usr/lib/xfce4/panel/plugins
H=${PANEL_HEIGHT:-28}

# workspaces 01-04 (xfwm4)
xfconf-query -c xfwm4 -p /general/workspace_count -s 4
xfconf-query -c xfwm4 -p /general/workspace_names -n -t string -t string -t string -t string -s 01 -s 02 -s 03 -s 04 2>/dev/null ||
  xfconf-query -c xfwm4 -p /general/workspace_names -t string -t string -t string -t string -s 01 -s 02 -s 03 -s 04

panel() {  # id position
  n=$1; pos=$2
  set_ /panels/panel-$n/position string "$pos"
  set_ /panels/panel-$n/position-locked bool true
  set_ /panels/panel-$n/size uint "$H"
  set_ /panels/panel-$n/icon-size uint 16
  set_ /panels/panel-$n/length double 1
  set_ /panels/panel-$n/length-adjust bool true
  set_ /panels/panel-$n/mode uint 0
  set_ /panels/panel-$n/nrows int 1
  set_ /panels/panel-$n/autohide-behavior int 0
  set_ /panels/panel-$n/background-style uint 0      # drawn by GTK CSS (islands)
  set_ /panels/panel-$n/enter-opacity int 100
  set_ /panels/panel-$n/leave-opacity int 100
  set_ /panels/panel-$n/span-monitors bool false
}
ids() { n=$1; shift; args=""; for i in "$@"; do args="$args -t int -s $i"; done
  q -p /panels/panel-$n/plugin-ids -rR 2>/dev/null || true
  eval q -p /panels/panel-$n/plugin-ids -n -a $args; }
plugin() { set_ /plugins/plugin-$1 string "$2"; }

panel 1 "p=6;x=0;y=0"       # top-left
panel 2 "p=9;x=0;y=0"       # top-centre
panel 3 "p=2;x=0;y=0"       # top-right

# left island ----------------------------------------------------------------
plugin 1 whiskermenu
set_ /plugins/plugin-1/button-icon string view-app-grid-symbolic
set_ /plugins/plugin-1/button-title string ""
set_ /plugins/plugin-1/show-button-title bool false
set_ /plugins/plugin-1/launcher-icon-size int -1    # no (coloured) app icons
set_ /plugins/plugin-1/category-icon-size int -1
set_ /plugins/plugin-1/profile-shape int 2           # hide avatar header
set_ /plugins/plugin-1/menu-height int 440
set_ /plugins/plugin-1/menu-width int 420
for c in settings lockscreen switchuser logoutuser restart shutdown suspend hibernate logout menueditor profile; do
  set_ /plugins/plugin-1/show-command-$c bool false  # session actions live in the panel power menu
done
plugin 4 pager
set_ /plugins/plugin-4/miniature-view bool false
set_ /plugins/plugin-4/rows int 1
set_ /plugins/plugin-4/workspace-scrolling bool true
plugin 2 tasklist
set_ /plugins/plugin-2/show-labels bool true
set_ /plugins/plugin-2/flat-buttons bool true
set_ /plugins/plugin-2/show-handle bool false
set_ /plugins/plugin-2/grouping int 0
set_ /plugins/plugin-2/middle-click int 1
set_ /plugins/plugin-2/include-all-workspaces bool false
ids 1 1 4 2

# centre island --------------------------------------------------------------
plugin 8 clock
set_ /plugins/plugin-8/mode uint 2
set_ /plugins/plugin-8/digital-layout int 3
set_ /plugins/plugin-8/digital-time-format string "%d %b · %H:%M"
set_ /plugins/plugin-8/digital-time-font string "IBM Plex Mono 8.5"
set_ /plugins/plugin-8/tooltip-format string "%A, %d %B %Y"
q -p /plugins/plugin-8/command -r 2>/dev/null || true     # empty command → built-in calendar popup
ids 2 8

# right island ---------------------------------------------------------------
plugin 6 systray
set_ /plugins/plugin-6/icon-size int 16
set_ /plugins/plugin-6/symbolic-icons bool true
set_ /plugins/plugin-6/square-icons bool true
set_ /plugins/plugin-6/show-frame bool false
# coloured third-party icons go to the systray's own overflow (arrow); symbolic ones stay visible
hide_known() {  # property, keep-pattern
  items=$(q -p /plugins/plugin-6/$1 2>/dev/null | tail -n +3 | grep -v '^$' | grep -vE "$2" || true)
  q -p /plugins/plugin-6/hidden-${1#known-} -r 2>/dev/null || true
  [ -n "$items" ] || return 0
  args=""; IFS='
'; for i in $items; do args="$args -t string -s \"$i\""; done; unset IFS
  eval q -p /plugins/plugin-6/hidden-${1#known-} -n -a $args
}
hide_known known-items '^(blueman|nm-applet|network)'
hide_known known-legacy-items '^(nm-applet)$'
right="6"
if [ -f $PLUG/libxkb.so ] || [ -f /usr/lib/xfce4/panel/plugins/libxkb.so ]; then
  plugin 13 xkb
  set_ /plugins/plugin-13/display-type uint 2          # text
  set_ /plugins/plugin-13/display-name uint 0          # "us"/"ru"
  set_ /plugins/plugin-13/group-policy uint 0
  right="$right 13"
fi
if [ -f $PLUG/libpulseaudio-plugin.so ]; then
  plugin 11 pulseaudio
  set_ /plugins/plugin-11/enable-keyboard-shortcuts bool true   # volume keys + OSD via notifyd
  set_ /plugins/plugin-11/show-notifications bool true
  set_ /plugins/plugin-11/enable-mpris bool false
  set_ /plugins/plugin-11/mixer-command string pavucontrol
  set_ /plugins/plugin-11/volume-step uint 5
  right="$right 11"
fi
if [ -f $PLUG/libxfce4powermanager.so ]; then
  plugin 12 power-manager-plugin
  right="$right 12"
fi
# Command Center button (MONO 2.0): a launcher running `monodesk-ctl cc` (Super+A does the same)
plugin 14 launcher
LD="$HOME/.config/xfce4/panel/launcher-14"; mkdir -p "$LD"
cat > "$LD/monodesk-cc.desktop" <<EOD
[Desktop Entry]
Type=Application
Name=Command Center
Comment=MONO Command Center (Super+A)
Exec=monodesk-ctl cc
Icon=$HOME/.local/share/monodesk/icons/monodesk-cc.svg
Terminal=false
StartupNotify=false
EOD
q -p /plugins/plugin-14/items -rR 2>/dev/null || true
q -p /plugins/plugin-14/items -n -a -t string -s monodesk-cc.desktop
set_ /plugins/plugin-14/show-label bool false
set_ /plugins/plugin-14/move-first bool false
right="$right 14"
plugin 10 actions
set_ /plugins/plugin-10/appearance int 1                 # single session menu
q -p /plugins/plugin-10/items -rR 2>/dev/null || true
q -p /plugins/plugin-10/items -n -t string -s +lock-screen -t string -s -switch-user -t string -s +separator \
  -t string -s +suspend -t string -s -hibernate -t string -s -hybrid-sleep -t string -s +separator \
  -t string -s +logout -t string -s +restart -t string -s +shutdown -t string -s -logout-dialog
set_ /plugins/plugin-10/ask-confirmation bool true
set_ /plugins/plugin-10/button-title int 3
set_ /plugins/plugin-10/custom-title string "⏻"
eval ids 3 $right 10

# separators that are no longer used
for i in 3 5 7; do q -p /plugins/plugin-$i -rR 2>/dev/null || true; done
q -p /panels -a -t int -s 1 -t int -s 2 -t int -s 3
q -p /panels/dark-mode -n -t bool -s true 2>/dev/null || q -p /panels/dark-mode -s true
xfce4-panel -r
