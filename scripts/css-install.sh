#!/bin/sh
# Insert/replace the managed block in ~/.config/gtk-3.0/gtk.css (user content outside the markers is kept).
f="$HOME/.config/gtk-3.0/gtk.css"; src="$(dirname "$0")/../themes/gtk-panel.css"
mkdir -p "$(dirname "$f")"; touch "$f"
tmp="$f.tmp.$$"
sed '/>>> monochrome-desktop >>>/,/<<< monochrome-desktop <<</d' "$f" > "$tmp"
[ "$1" = "--remove" ] || cat "$src" >> "$tmp"
mv -f "$tmp" "$f"
