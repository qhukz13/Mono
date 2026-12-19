#!/bin/sh
# measure.sh [seconds] [label] — PSS (shared memory split fairly) + CPU of every monodesk process
# and its children (quota helpers) over an interval. Uses only /proc.
dur=${1:-60}; label=${2:-sample}
hz=$(getconf CLK_TCK)
main() { pgrep -x monodesk; }
pids() { for p in $(main); do echo $p; pgrep -P $p; done | sort -u; }
mticks() { t=0; for p in $(main); do t=$((t + $(awk '{print $14+$15}' /proc/$p/stat))); done; echo $t; }
# helpers: CPU of reaped children lands in the parent's cutime/cstime, plus children still alive
hticks() { t=0; for p in $(main); do t=$((t + $(awk '{print $16+$17}' /proc/$p/stat))); for c in $(pgrep -P $p); do t=$((t + $(awk '{print $14+$15}' /proc/$c/stat 2>/dev/null || echo 0))); done; done; echo $t; }
ticks() { t=0; for p in $(pids); do [ -r /proc/$p/stat ] && t=$((t + $(awk '{print $14+$15+$16+$17}' /proc/$p/stat))); done; echo $t; }
mpss() { k=0; for p in $(main); do v=$(awk '/^Pss:/{print $2}' /proc/$p/smaps_rollup 2>/dev/null); k=$((k + ${v:-0})); done; echo $k; }
pss() { k=0; for p in $(pids); do v=$(awk '/^Pss:/{print $2}' /proc/$p/smaps_rollup 2>/dev/null); k=$((k + ${v:-0})); done; echo $k; }
m0=$(mticks); t0=$(hticks); s0=$(date +%s.%N); maxpss=0; sum=0; n=0
end=$(( $(date +%s) + dur ))
while [ $(date +%s) -lt $end ]; do v=$(mpss); sum=$((sum+v)); n=$((n+1)); [ $v -gt $maxpss ] && maxpss=$v; sleep 5; done
m1=$(mticks); t1=$(hticks); s1=$(date +%s.%N)
awk -v l="$label" -v a=$t0 -v b=$t1 -v hz=$hz -v s0=$s0 -v s1=$s1 -v sum=$sum -v n=$n -v mx=$maxpss -v ma=$m0 -v mb=$m1 \
 'BEGIN{el=s1-s0; printf "%-14s monodesk cpu %.2f%% | helpers cpu %.2f%% (of one core, %.0fs) | monodesk PSS avg %.1f MiB, max %.1f MiB\n", l, 100*(mb-ma)/hz/el, 100*(b-a)/hz/el, el, sum/n/1024, mx/1024}'
