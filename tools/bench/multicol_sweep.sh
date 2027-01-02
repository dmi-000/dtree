#!/bin/zsh
# seeds 1..5 x modes 0..4: total visited / evaluated / leaves, checksums compared with mode 0
for mode in 0 1 2 3 4; do
  tv=0; te=0; tl=0; ok=1
  for seed in 1 2 3 4 5; do
    out=$(RANKED=$mode ./build/multicol 10000 20 $seed 2>&1)
    if [ $mode = 0 ]; then echo "$out" | grep "^K" | awk '{print $NF}' > build/cs_$seed.txt; fi
    echo "$out" | grep "^K" | awk '{print $NF}' | cmp -s - build/cs_$seed.txt || ok=0
    line=$(echo "$out" | grep "^TOTAL"); v=$(echo $line | awk '{print $3}'); e=$(echo $line | awk '{print $5}'); l=$(echo $line | awk '{print $7}')
    tv=$((tv+v)); te=$((te+e)); tl=$((tl+l))
  done
  echo "mode $mode: visited $tv evaluated $te leaves $tl checksums-equal-to-mode0 $ok"
done
