#!/bin/sh
# restart.sh — restart monodesk only (never the session). Single instance is guaranteed by D-Bus.
monodesk-ctl quit 2>/dev/null
for i in 1 2 3 4 5 6 7 8 9 10; do pgrep -x monodesk >/dev/null || break; sleep 0.3; done
pkill -x monodesk 2>/dev/null
cd "$HOME" && setsid "$HOME/.local/bin/monodesk" >/dev/null 2>&1 < /dev/null &
sleep 1; pgrep -x monodesk >/dev/null && echo "monodesk running (pid $(pgrep -x monodesk))" || echo "monodesk failed to start — see ~/.local/state/monodesk/monodesk.log"
