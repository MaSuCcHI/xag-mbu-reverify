#!/bin/bash
# usage: run_qsim_batch.sh <export_circuits binary> <workdir> <out.jsonl> <verilog files...>
EXP=$1; WD=$2; OUT=$3; shift 3
HERE=$(cd "$(dirname "$0")" && pwd)
mkdir -p "$WD"
one() {
  f=$1; tag=$(echo "$f" | md5sum | cut -c1-10)
  "$EXP" "$f" "$WD/$tag" || { echo "{\"file\":\"$f\",\"error\":\"export\"}"; return; }
  r=$(timeout 1200 python3 -I "$HERE/qcount_large.py" "$f" "$WD/$tag" 256) || r='{"error":"qsim"}'
  echo "{\"file\":\"$f\",\"r\":$r}"
}
export -f one; export EXP WD HERE
printf '%s\n' "$@" | xargs -P 8 -I{} bash -c 'one {}' > "$OUT"
