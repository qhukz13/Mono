#!/bin/sh
# status.sh — health and resource summary.
pid=$(pgrep -x monodesk)
if [ -n "$pid" ]; then
  pss=$(awk '/^Pss:/{print $2}' /proc/$pid/smaps_rollup)
  thr=$(ls /proc/$pid/task | wc -l)
  printf 'monodesk   running  pid %s  PSS %s MiB  threads %s  uptime %ss\n' "$pid" "$((pss/1024))" "$thr" "$(ps -o etimes= -p $pid | tr -d ' ')"
  pgrep -P "$pid" >/dev/null && echo "helpers    $(pgrep -P "$pid" -a | cut -c1-80)"
else echo "monodesk   NOT running"; fi
echo "autostart  $( [ -f ~/.config/autostart/monodesk.desktop ] && echo yes || echo no )"
echo "panels     $(xfconf-query -c xfce4-panel -p /panels | tail -n +3 | tr '\n' ' ')"
echo "notify     theme=$(xfconf-query -c xfce4-notifyd -p /theme)"
c=~/.cache/monodesk/claude-rate-limits.json; [ -f $c ] && echo "claude     capture $(( $(date +%s) - $(stat -c %Y $c) ))s old" || echo "claude     no capture yet"
q=~/.cache/monodesk/quota.json; [ -f $q ] && echo "quota      cache $(( $(date +%s) - $(stat -c %Y $q) ))s old"
echo "log        $(tail -n 3 ~/.local/state/monodesk/monodesk.log 2>/dev/null | tr '\n' '|')"
