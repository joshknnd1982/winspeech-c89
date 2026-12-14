#!/bin/sh
# cmpbig.sh MODE FLAGS TEMPO FILE [CHUNK]: chunked comparison
mode=$1; flags=$2; tempo=$3; f=$4; chunk=${5:-1500}
tmp=$(mktemp -d)
split -l $chunk "$f" $tmp/part.
tot=0; bad=0; crash=0
for p in $tmp/part.*; do
  r=$(python3 "$(dirname "$0")/cmp.py" $mode $flags $tempo $p)
  echo "$r" | grep '^REC' | head -3
  m=$(echo "$r" | tail -1 | sed -n 's/.*mismatches \([0-9]*\), original crashed on \([0-9]*\).*/\1 \2/p')
  set -- $m; bad=$((bad+$1)); crash=$((crash+$2)); tot=$((tot+$(wc -l < $p)))
done
rm -rf $tmp
echo "TOTAL $f mode=$mode flags=$flags tempo=$tempo: $tot records, $bad mismatches, $crash original crashes"
