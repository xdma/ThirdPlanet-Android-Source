#!/usr/bin/env bash
# The signed Android App Bundle for Google Play into dist/, checked, and one APK made out of that very bundle, for a phone
# without Play and for the release page. Signs with the key in signing/ or $TP_SIGNING (made once, by
# tools/make-key.sh; never in git) and sends nothing anywhere.
#   tools/bundle.sh [--trial]      --trial: any commit, any state of the tree, to build/trial instead of dist/
# Without --trial the tree must be clean and HEAD must carry the tag v<versionName>: the bundle's source is that tag.
set -euo pipefail
cd "$(dirname "$0")/.."; . tools/env.sh
TRIAL=""; [ "${1:-}" = --trial ] && TRIAL=1
bad() { echo "NOT GOOD: $*"; rm -f "${F:-}" "${U:-}"; exit 1; }
[ -f "$KEYS/signing.properties" ] || { echo "no key: tools/make-key.sh first"; exit 1; }
[ -z "$(git ls-files signing)" ] || bad "signing/ is in git"
V="$(sed -n 's/.*versionName = "\(.*\)".*/\1/p' app/build.gradle.kts)"; C="$(sed -n 's/.*versionCode = \([0-9]*\).*/\1/p' app/build.gradle.kts)"
if [ -z "$TRIAL" ]; then
  [ -z "$(git status --porcelain)" ] || bad "the tree has changes that are not committed"
  [ "$(git rev-parse HEAD)" = "$(git rev-parse -q --verify "refs/tags/v$V^{commit}")" ] || bad "HEAD is not the tag v$V"
fi
cmp -s NOTICE "app/src/main/assets/licenses/1 Authors and notices.txt" || bad "NOTICE and the app's copy differ"
grep -q "tag/v$V\$" NOTICE || bad "NOTICE does not point at the source of $V"
D=dist; [ -n "$TRIAL" ] && D=build/trial; mkdir -p $D build/aab; F=$D/ThirdPlanet-Android-$V.aab
G=(./gradlew --console=plain -q --no-parallel "--max-workers=${WORKERS:-2}")
"${G[@]}" "-Ptp.abis=arm64-v8a,x86_64" :app:bundleRelease
cp app/build/outputs/bundle/release/app-release.aab "$F"
N="$(native "$PWD")"; bt() { local IFS='|'; "${G[@]}" :app:bundletool "-Pbt=$*"; }

echo "== signature"
O="$("$JAVA_HOME/bin/jarsigner" -verify "$(native "$F")" 2>&1)" || bad "jarsigner: $O"; grep -q "^jar verified" <<< "$O" || bad "the bundle is not signed"
KEY="$("$JAVA_HOME/bin/keytool" -printcert -jarfile "$(native "$F")" | sed -n 's/.*SHA256: //p' | head -1)"; echo "certificate SHA-256 $KEY"
[ "$(tr -d : <<< "$KEY" | tr A-F a-f)" = "$(cat tools/certificate.sha256)" ] || bad "another key than the one the app has been signed with"

echo "== bundletool"
bt validate "--bundle=$N/$F" > build/aab/validate.txt || bad "bundletool validate"
bt dump manifest "--bundle=$N/$F" > build/aab/manifest.xml
for w in 'package="app.thirdplanet"' "android:versionCode=\"$C\"" "android:versionName=\"$V\"" 'android:minSdkVersion="26"' 'android:targetSdkVersion="36"'; do grep -q "$w" build/aab/manifest.xml || bad "the manifest has no $w"; done
if grep -q 'android:debuggable="true"' build/aab/manifest.xml; then bad "it is debuggable"; fi
PERMS="$(grep -o 'uses-permission android:name="[^"]*' build/aab/manifest.xml | sed 's/.*"//;s/android.permission.//' | sort | tr '\n' ' ')"; echo "permissions: $PERMS"
[ "$PERMS" = "FOREGROUND_SERVICE FOREGROUND_SERVICE_MEDIA_PLAYBACK POST_NOTIFICATIONS WAKE_LOCK " ] || bad "not the permissions the privacy policy speaks of"
bt dump config "--bundle=$N/$F" > build/aab/config.json; grep -q 'PAGE_ALIGNMENT_16K' build/aab/config.json || bad "bundletool would not align the libraries to 16 KB"

echo "== 16 KB pages"
rm -rf build/aab/x build/aab/a build/aab/app.apks; mkdir -p build/aab/x build/aab/a
"$PY" -I -c "import zipfile,sys; zipfile.ZipFile(sys.argv[1]).extractall('build/aab/x')" "$(native "$F")"
aligned() { "$TC/bin/llvm-readelf" -lW "$1" | awk '/LOAD/ {n++; if (strtonum0($NF) < 16384) b=1} function strtonum0(h,  i,v) {v=0; h=tolower(substr(h,3)); for(i=1;i<=length(h);i++) v=v*16+index("0123456789abcdef",substr(h,i,1))-1; return v} END {exit !(n && !b)}'; }
for so in build/aab/x/base/lib/*/*.so; do aligned "$so" || bad "$so is not built for 16 KB pages"; echo "${so#build/aab/x/base/lib/}: ok"; done
# What Play would make of it for phones (signed here with a debug key or none, to look at only).
bt build-apks "--bundle=$N/$F" "--output=$N/build/aab/app.apks" --overwrite "--aapt2=$(native "$(ls "$BT"/aapt2* | head -1)")" > build/aab/apks.txt || bad "bundletool build-apks"
"$PY" -I -c "import zipfile; zipfile.ZipFile('build/aab/app.apks').extractall('build/aab/a')"
ZA="$(ls "$BT"/zipalign* | head -1)"; n=0
for a in build/aab/a/splits/*.apk; do "$ZA" -c -P 16 4 "$(native "$a")" >/dev/null || bad "$a is not aligned to 16 KB"; n=$((n+1)); done; echo "$n split APKs: aligned"

echo "== contents"
R="$(grep -aho 'revision: "[0-9a-f]*' $(find build/aab/x -name version-control-info.textproto) | sed 's/.*"//' | head -1)"; echo "built from ${R:-?}"
[ -n "$TRIAL" ] || [ "$R" = "$(git rev-parse HEAD)" ] || bad "the bundle names another commit"
ls build/aab/x/base/assets/licenses | sed 's/^/  /'; [ -f build/aab/x/base/assets/privacy.txt ] || bad "no privacy policy inside"
if grep -rqaF -f <(sed -n 's/^password=//p' "$KEYS/signing.properties") build/aab/x; then bad "the key's password is inside"; fi
if find build/aab/x -name '*.p12' -o -name '*.jks' -o -name '*.keystore' | grep -q .; then bad "a key is inside"; fi
if find build/aab/x -path '*com/google/android/gms*' -o -path '*billingclient*' | grep -q .; then bad "a Google library is inside"; fi

echo "== the APK out of the bundle"
U=$D/ThirdPlanet-Android-$V.apk; prop() { sed -n "s/^$1=//p" "$KEYS/signing.properties" | tr -d '\r'; }
PW="$(mktemp "$KEYS/pw.XXXXXX")"; trap 'rm -f "$PW"' EXIT; prop password | tr -d '\n' > "$PW"      # (in a file: others can see arguments)
bt build-apks "--bundle=$N/$F" "--output=$N/build/aab/one.apks" --overwrite --mode=universal "--aapt2=$(native "$(ls "$BT"/aapt2* | head -1)")" \
  "--ks=$(native "$KEYS/$(prop file)")" "--ks-key-alias=$(prop alias)" "--ks-pass=file:$(native "$PW")" > build/aab/one.txt || bad "bundletool build-apks, one APK"
rm -f "$PW"
"$PY" -I - "$U" "$F" <<'PYTHON' || bad "the APK is not made of the bundle's code"
import sys, zipfile
apk, aab = sys.argv[1:]; open(apk, 'wb').write(zipfile.ZipFile('build/aab/one.apks').read('universal.apk'))
a, b = ({i.filename: i.CRC for i in zipfile.ZipFile(f).infolist()} for f in (apk, aab))
same = {n: 'base/' + ('dex/' if n.endswith('.dex') else '') + n for n in a if n.endswith('.dex') or n.startswith(('lib/', 'assets/'))}
print(len(same), 'files of code, sound and text: as in the bundle'); sys.exit(not same or any(a[n] != b.get(m) for n, m in same.items()))
PYTHON
O="$("$JAVA_HOME/bin/java" -jar "$(native "$BT/lib/apksigner.jar")" verify --verbose --print-certs --min-sdk-version 26 "$(native "$U")")" || bad "the APK's signature: $O"
grep -E 'v[23] scheme|certificate SHA-256' <<< "$O"; grep -q "$(cat tools/certificate.sha256)" <<< "$O" || bad "the APK has another key"
"$ZA" -c -P 16 4 "$(native "$U")" > /dev/null || bad "the APK is not aligned to 16 KB"; echo "aligned to 16 KB"
O="$("$(ls "$BT"/aapt2* | head -1)" dump badging "$(native "$U")")"; grep -E "^package|native-code" <<< "$O"
grep -q "versionCode='$C' versionName='$V'" <<< "$O" || bad "the APK has another version"; if grep -q debuggable <<< "$O"; then bad "the APK is debuggable"; fi

echo "== files"; for f in "$F" "$U"; do (cd $D && sha256sum "$(basename "$f")" | tee "$(basename "$f").sha256"); done; ls -la "$F" "$U"
