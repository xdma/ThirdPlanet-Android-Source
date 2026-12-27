#!/usr/bin/env bash
# The direct USB driver against simulated devices (no hardware needed): native/tests/usb_tests.cpp.
#   tools/usb-tests.sh -s SERIAL [--abi x86_64|arm64-v8a] [--asan]
set -eu
cd "$(dirname "$0")/.."; . tools/env.sh
S=(); ABI=x86_64; SAN=""; E=""
while [ $# -gt 0 ]; do case "$1" in -s) S=(-s "$2"); shift;; --abi) ABI=$2; shift;; --asan) SAN=1;; esac; shift; done
B=build/usb/$ABI${SAN:+-asan}; mkdir -p $B; X=(); [ -n "$SAN" ] && X=(-fsanitize=address,undefined -fno-sanitize=vptr -fno-sanitize-recover=undefined -g)   # (vptr: the runtime has a libc++abi of its own and takes no type here for what it is)
"$TC/bin/clang++" --target="$(target $ABI)" -std=c++17 -O2 -Wall -Wextra -static-libstdc++ "${X[@]}" native/tests/usb_tests.cpp native/android/usb/usb_io.cpp native/android/usb/usb_pump.cpp -o $B/usb_tests
export MSYS_NO_PATHCONV=1; D=/data/local/tmp/tpusb-$ABI${SAN:+-asan}; A() { "$ADB" "${S[@]}" "$@"; }
A shell "rm -rf $D; mkdir -p $D"; A push "$(native "$PWD/$B/usb_tests")" $D/ >/dev/null
if [ -n "$SAN" ]; then A push "$(native "$(ls "$TC"lib/clang/*/lib/linux/libclang_rt.asan-$([ $ABI = x86_64 ] && echo x86_64 || echo aarch64)-android.so | head -1)")" $D/ >/dev/null; E="LD_LIBRARY_PATH=$D ASAN_OPTIONS=quarantine_size_mb=0:thread_local_quarantine_size_kb=0"; fi
A shell "cd $D; chmod 755 usb_tests; $E ./usb_tests; echo exit \$?; rm -rf $D" | tee $B/out.txt; grep -q '^exit 0' $B/out.txt
