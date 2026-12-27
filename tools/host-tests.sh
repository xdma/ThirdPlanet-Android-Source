#!/usr/bin/env bash
# The host layer (native/host with the port's app and engine) as a program on a device: native/tests/host_tests.cpp.
#   tools/host-tests.sh -s SERIAL [--asan] [--abi x86_64|arm64-v8a] [group ...]     (the group is named: all of them without)
set -eu
cd "$(dirname "$0")/.."; . tools/env.sh
S=(); ABI=x86_64; SAN=""; G=()
while [ $# -gt 0 ]; do case "$1" in -s) S=(-s "$2"); shift;; --asan) SAN=1;; --abi) ABI=$2; shift;; *) G+=("$1");; esac; shift; done
P=native/third-planet/src; B=build/tests/$ABI${SAN:+-asan}; mkdir -p "$B"
F=(--target="$(target $ABI)" -std=c++17 -O2 -g -fPIC -I$P)
[ -n "$SAN" ] && F+=(-fsanitize=address,undefined -fno-sanitize=shift -fno-sanitize-recover=undefined -fno-omit-frame-pointer)
pids=()
for f in native/host/*.cpp native/tests/host_tests.cpp $P/app_unit.cpp $P/power.cpp $P/sky.cpp $P/progression.cpp; do
  case $f in $P/*|*engine_android*) W=(-w);; *) W=(-Wall -Wextra -Werror -Wno-missing-field-initializers -Wno-unused-parameter);; esac
  # (upstream shifts negative numbers left on purpose: the one check left out)
  "$TC/bin/clang++" "${F[@]}" "${W[@]}" -c "$f" -o "$B/$(basename "$f" .cpp).o" & pids+=($!)
done
for p in "${pids[@]}"; do wait "$p"; done
"$TC/bin/clang++" "${F[@]}" -static-libstdc++ "$B"/*.o -o "$B/host_tests" -llog
export MSYS_NO_PATHCONV=1
D=/data/local/tmp/tp-$ABI${SAN:+-asan}-$$; A() { "$ADB" "${S[@]}" "$@"; }
A shell mkdir -p $D; A push "$(native "$PWD/$B/host_tests")" $D/ >/dev/null; E=""
if [ -n "$SAN" ]; then
  RT="$(ls "$TC"lib/clang/*/lib/linux/libclang_rt.asan-$([ $ABI = x86_64 ] && echo x86_64 || echo aarch64)-android.so | head -1)"
  A push "$(native "$RT")" $D/ >/dev/null
  E="LD_LIBRARY_PATH=$D ASAN_OPTIONS=quarantine_size_mb=0:thread_local_quarantine_size_kb=0"
fi
[ ${#G[@]} = 0 ] && G=(blocks controls pads midiin sync clockout layers session review fuzz feeder threads perf)
# (one engine a process: the groups run side by side as processes of their own, each in its own directory)
A shell "cd $D && chmod 755 host_tests; for g in ${G[*]}; do (mkdir \$g; $E ./host_tests \$g \$g > \$g.txt 2>&1; echo \"exit \$?\" >> \$g.txt) & done; wait; for g in ${G[*]}; do cat \$g.txt; done" | tee "$B/out.txt"
A shell rm -rf $D
[ "$(grep -c '^exit 0' "$B/out.txt")" = ${#G[@]} ]
