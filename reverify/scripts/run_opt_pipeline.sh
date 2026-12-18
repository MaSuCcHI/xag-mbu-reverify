#!/bin/bash
# usage: run_opt_pipeline.sh <xag_opt_mc> <xag_1and_pass> <outdir> <verilog...>
OPT=$1; AND1=$2; OUT=$3; shift 3; HERE=$(cd "$(dirname "$0")" && pwd)
mkdir -p $OUT/{mc,and1,and1mc}
one(){ f=$1; o=$(basename $(dirname $f))__$(basename $f)
  timeout 1500 $OPT $f $OUT/mc/$o 3 > $OUT/mc/$o.log 2>&1; echo "rc=$?" >> $OUT/mc/$o.log
  [ -f $OUT/mc/$o ] && python3 -I $HERE/vsim.py $f $OUT/mc/$o 4000 >> $OUT/mc/$o.log 2>&1
  $AND1 $f $OUT/and1/$o > $OUT/and1/$o.log 2>&1
  python3 -I $HERE/vsim.py $f $OUT/and1/$o 4000 >> $OUT/and1/$o.log 2>&1
  timeout 1500 $OPT $OUT/and1/$o $OUT/and1mc/$o 3 > $OUT/and1mc/$o.log 2>&1; echo "rc=$?" >> $OUT/and1mc/$o.log
  [ -f $OUT/and1mc/$o ] && python3 -I $HERE/vsim.py $f $OUT/and1mc/$o 4000 >> $OUT/and1mc/$o.log 2>&1; }
export -f one; export OPT AND1 OUT HERE
printf '%s\n' "$@" | xargs -P 14 -I{} bash -c 'one {}'
