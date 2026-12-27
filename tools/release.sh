#!/usr/bin/env bash
# The signed ARM64 APK into dist/, checked: signature, name and version, architecture, 16 KB pages, its sum. For a
# build without a bundle; the APK on the release page is made out of the bundle, by tools/bundle.sh.
set -euo pipefail
bad() { echo "NOT GOOD: $*"; rm -f "$F"; exit 1; }
cd "$(dirname "$0")/.."; . tools/env.sh
[ -f "$KEYS/signing.properties" ] || { echo "no key: tools/make-key.sh first"; exit 1; }
V="$(sed -n 's/.*versionName = "\(.*\)".*/\1/p' app/build.gradle.kts)"
[ -z "$(git status --porcelain)" ] && [ "$(git rev-parse HEAD)" = "$(git rev-parse -q --verify "refs/tags/v$V^{commit}")" ] || { echo "a release is built from its tag, v$V, with nothing changed"; exit 1; }
tools/build.sh release arm64-v8a >/dev/null; mkdir -p dist
F=dist/ThirdPlanet-Android-$V-arm64-v8a.apk; cp build/apk/ThirdPlanet-release-arm64-v8a.apk "$F"
J="$JAVA_HOME/bin/java"; SIG="$(ls "$BT"/lib/apksigner.jar)"; AAPT="$(ls "$BT"/aapt2* | head -1)"; ZA="$(ls "$BT"/zipalign* | head -1)"
echo "== signature"; O="$("$J" -jar "$(native "$SIG")" verify --verbose --print-certs --min-sdk-version 26 "$F")" || bad "the signature: $O"
grep -E "^Verif|DN|certificate SHA-256" <<< "$O"; grep -q "^Verifies" <<< "$O" || bad "the signature"
grep -q "$(cat tools/certificate.sha256)" <<< "$O" || bad "another key than the one the app has been signed with"
echo "== badging"; O="$("$AAPT" dump badging "$F")" || bad "aapt2 cannot read it"
grep -E "^package|[sS]dkVersion|application-label:|native-code|uses-permission|launchable" <<< "$O"
grep -q "^native-code: 'arm64-v8a'$" <<< "$O" || bad "not ARM64 alone"
if grep -q debuggable <<< "$O"; then bad "it is debuggable"; fi
if grep -qE "permission.(INTERNET|RECORD_AUDIO)" <<< "$O"; then bad "a permission it must not have"; fi
echo "== alignment"; "$ZA" -c -P 16 4 "$F" || bad "zipalign"; echo "zip: 16 KB ok"
mkdir -p build/rel && rm -rf build/rel/* && "$PY" -I -c "import zipfile,sys; zipfile.ZipFile(sys.argv[1]).extractall('build/rel')" "$F"
for so in build/rel/lib/arm64-v8a/*.so; do "$TC/bin/llvm-readelf" -lW "$so" | awk -v n="$(basename "$so")" '/LOAD/ {if ($NF != "0x4000" && $NF != "0x10000") bad=1} END {print n (bad ? ": NOT 16 KB" : ": 16 KB ok"); exit bad}'; done
echo "== file"; (cd dist && sha256sum "$(basename "$F")" | tee "$(basename "$F").sha256"); ls -la "$F"
