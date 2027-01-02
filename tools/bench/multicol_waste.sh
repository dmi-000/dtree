#!/bin/zsh
# seeds 1..5 x WASTE_FACTOR (and MIN_ROWS): total visited / evaluated / leaves / query time; checksums compared with the first setting (answers must not change)
for cfg in "WASTE_FACTOR=0" "WASTE_FACTOR=0.5" "WASTE_FACTOR=1" "WASTE_FACTOR=2" "WASTE_FACTOR=4" "MIN_ROWS=1000" "MIN_ROWS=2400"; do
  tv=0; te=0; tl=0; tt=0; ok=1
  for seed in 1 2 3 4 5; do
    out=$(env $cfg ./build/multicol 10000 20 $seed 2>&1)
    [ -f build/cw_$seed.txt ] || echo "$out" | grep "^K" | awk '{print $NF}' > build/cw_$seed.txt
    echo "$out" | grep "^K" | awk '{print $NF}' | cmp -s - build/cw_$seed.txt || ok=0
    line=$(echo "$out" | grep "^TOTAL"); tv=$((tv+$(echo $line | awk '{print $3}'))); te=$((te+$(echo $line | awk '{print $5}'))); tl=$((tl+$(echo $line | awk '{print $7}'))); tt=$(echo "$tt + $(echo $line | awk '{print $11}')" | bc -l)
  done
  printf "%-16s visited %9d evaluated %9d leaves %6d time %7.2f s  checksums-equal %d\n" $cfg $tv $te $tl $tt $ok
done
