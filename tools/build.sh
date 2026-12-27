#!/usr/bin/env bash
# Builds the APK.   tools/build.sh [debug|release] [arm64-v8a|x86_64|...]
set -eu
cd "$(dirname "$0")/.."; . tools/env.sh
T=${1:-debug}; ABI=${2:-arm64-v8a}
./gradlew --console=plain -q --no-parallel "--max-workers=${WORKERS:-2}" "-Ptp.abis=$ABI" ":app:assemble$(tr '[:lower:]' '[:upper:]' <<< "${T:0:1}")${T:1}"
F="$(ls app/build/outputs/apk/$T/*.apk | head -1)"; mkdir -p build/apk; cp "$F" "build/apk/ThirdPlanet-$T-$ABI.apk"; ls -la "build/apk/ThirdPlanet-$T-$ABI.apk"
