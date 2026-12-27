#!/usr/bin/env bash
# Is the sound still the FM-1's? The engine and the app as this app compiles them against upstream's own, built from a
# checkout of FartyPants/fm1-nachtfahrt at the port's pin the way upstream builds it (C99). Bit for bit. The reference
# gets one line of ours, the fix of a read one past the end of a buffer (docs/PROVENANCE.md, patch 5): without the line
# in both they are identical too, with it in one only a few samples of piece 2 are not.
#   tools/null-tests.sh -s SERIAL [--abi x86_64|arm64-v8a] [--secs 60] [--upstream DIR]
set -eu
cd "$(dirname "$0")/.."; . tools/env.sh
PIN=f2de0d6f884d02ef29be58c010056224ef5dd98d
S=(); ABI=x86_64; SECS=60; UP=""
while [ $# -gt 0 ]; do case "$1" in -s) S=(-s "$2"); shift;; --abi) ABI=$2; shift;; --secs) SECS=$2; shift;; --upstream) UP=$2; shift;; esac; shift; done
R=build/upstream
if [ ! -f $R/PIN ] || [ "$(cat $R/PIN)" != $PIN ]; then
  rm -rf $R; mkdir -p $R
  if [ -n "$UP" ]; then git -C "$UP" -c core.autocrlf=false archive $PIN | tar -x -C $R
  else git clone -q -c core.autocrlf=false https://github.com/FartyPants/fm1-nachtfahrt $R && git -C $R checkout -q $PIN; fi
  echo $PIN > $R/PIN
fi
P=native/third-planet; B=build/null/$ABI; mkdir -p $B $R/build/gen build/null/scen
[ -f $R/build/gen/ann_words.h ] || "$PY" -I $R/tools/gen_words.py $R/firmware/words.tsv $R/web/words $R/build/gen/ann_words.h >/dev/null
cp $P/src/felucca_font.h $R/build/gen/felucca_font.h     # the blank font: the screen never reaches the sound
FIX=$R/firmware/src/dsp/amb.c
grep -q 'if (i0 >= WD_N)' $FIX || sed -i 's/^    i0 = (int)r;$/&\n    if (i0 >= WD_N) i0 = 0;/' $FIX
[ "$(grep -c 'if (i0 >= WD_N)' $FIX)" = 1 ] || { echo "the reference could not be given patch 5"; exit 1; }
T="$(target $ABI)"
C=("$TC/bin/clang" --target=$T -std=c99 -O2 -ffp-contract=off -D_GNU_SOURCE -DEN_HOST -DBIONIC_IOCTL_NO_SIGNEDNESS_OVERLOAD -w)
X=("$TC/bin/clang++" --target=$T -std=c++17 -O2 -w -static-libstdc++ -I$P/src)
"${C[@]}" -I$R/firmware/src/dsp -o $B/ref_render $P/tests/ref_render.c $R/firmware/src/dsp/amb.c -lm & a=$!
"${C[@]}" -I$R/firmware/src -I$R/firmware/src/dsp -I$R/build/gen -o $B/amb_host $R/host/amb_host.c $R/firmware/src/dsp/amb.c -lm & b=$!
echo '#include <cstdint>
namespace tp::host { void engineMidi(uint32_t, uint32_t, uint32_t) {} }' > $B/nomidi.cpp
"${X[@]}" -o $B/engine_render $P/tests/engine_render.cpp native/host/engine_android.cpp $B/nomidi.cpp & c=$!
"${X[@]}" -o $B/app_render $P/tests/app_render.cpp $P/src/app_unit.cpp $P/src/power.cpp native/host/engine_android.cpp $B/nomidi.cpp & d=$!
"${C[@]}" -o $B/compare_f32 $P/tests/compare_f32.c -lm & e=$!
for p in $a $b $c $d $e; do wait $p; done
rm -f build/null/scen/*
cp $P/tests/app_scenarios/*.amb build/null/scen/
for u in $R/tests/*.amb $P/tests/upstream/scenarios/*.amb; do
  [ -f "$u" ] || continue
  grep -qE '^(listen|reboot|storefile|orphans|bar|at|splash|splashrun|film|where|wav)( |$)' "$u" && continue
  { echo "wav out.wav"; cat "$u"; } > "build/null/scen/up-$(basename "$u")"
done
cat > $B/run.sh <<'R'
cd "$(dirname "$0")"; chmod 755 ref_render amb_host engine_render app_render compare_f32; bad=0
one() { ./ref_render r$1.f32 $SECS $1 && ./engine_render e$1.f32 $SECS $1 && echo "piece $1: $(./compare_f32 r$1.f32 e$1.f32)" && ./compare_f32 r$1.f32 e$1.f32 >/dev/null || echo "FAIL piece $1"; rm -f r$1.f32 e$1.f32; }
for p in 0 1 2 3 4; do one $p & done; wait; for p in 5 6 7 8 9; do one $p & done; wait
app() { n=$(basename $1 .amb); mkdir -p $n/r $n/p; ./amb_host $1 $n/r >/dev/null 2>&1; ./app_render $1 $n/p >/dev/null
  if [ -s $n/r/out.wav ] && [ "$(tail -c +45 $n/r/out.wav | md5sum)" = "$(tail -c +45 $n/p/out.wav | md5sum)" ]; then echo "app $n: identical ($(( ($(stat -c %s $n/r/out.wav) - 44) / 4 )) frames)"; else echo "FAIL app $n"; fi; rm -rf $n; }
i=0; for s in scen/*.amb; do app $s & i=$((i+1)); [ $((i % 6)) = 0 ] && wait; done; wait
R
export MSYS_NO_PATHCONV=1
D=/data/local/tmp/tpnull-$ABI; A() { "$ADB" "${S[@]}" "$@"; }
A shell "rm -rf $D; mkdir -p $D"
for f in ref_render amb_host engine_render app_render compare_f32 run.sh; do A push "$(native "$PWD/$B/$f")" $D/ >/dev/null; done
A push "$(native "$PWD/build/null/scen")" $D/ >/dev/null
A shell "SECS=$SECS sh $D/run.sh 2>&1" | tee $B/out.txt; A shell rm -rf $D
W=$(ls build/null/scen | wc -l)
[ "$(grep -c '^piece .*' $B/out.txt)" = 10 ] && [ "$(grep -c '^app .*identical' $B/out.txt)" = "$W" ] && ! grep -q FAIL $B/out.txt && echo "NULL TESTS PASSED ($ABI: 10 pieces, $W app scripts)" || { echo "NULL TESTS FAILED"; exit 1; }
