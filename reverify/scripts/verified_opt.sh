#!/bin/bash
# Apply single optimisation steps one at a time; keep a step only if the result is
# simulation-equivalent to the ORIGINAL network and does not increase the AND count.
# usage: verified_opt.sh <xag_opt_mc> <in.v> <out.v> <rounds>
OPT=$1; IN=$2; OUT=$3; ROUNDS=${4:-2}; HERE=$(cd "$(dirname "$0")" && pwd)
T=$(mktemp -d); cp $IN $T/cur.v
ands(){ grep -c "&" $1; }
for r in $(seq $ROUNDS); do for m in 1 2 16 8 4; do
  timeout 900 $OPT $T/cur.v $T/try.v 1 $m >/dev/null 2>&1 || continue
  if python3 -I $HERE/vsim.py $IN $T/try.v 3000 | grep -q '^EQUIV' && [ $(ands $T/try.v) -le $(ands $T/cur.v) ]; then
     echo "round $r step $m: $(ands $T/cur.v) -> $(ands $T/try.v) ANDs (kept)"; cp $T/try.v $T/cur.v
  else echo "round $r step $m: rejected"; fi
done; done
cp $T/cur.v $OUT; rm -rf $T
