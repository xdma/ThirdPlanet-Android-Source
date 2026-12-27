#!/usr/bin/env bash
# The complete corresponding source of a release into dist/: this repository at its tag, and the sources of the libraries
# that are inside the app as binaries, the same versions, their sums checked. For the release page, beside the binaries.
#   tools/sources.sh [TAG]        (v<versionName> without it)
set -euo pipefail
cd "$(dirname "$0")/.."
V="$(sed -n 's/.*versionName = "\(.*\)".*/\1/p' app/build.gradle.kts)"; T="${1:-v$V}"; N="ThirdPlanet-Android-${T#v}"
git rev-parse -q --verify "refs/tags/$T^{commit}" >/dev/null || { echo "no tag $T"; exit 1; }
mkdir -p dist build/sources; S="dist/$N-source.tar.gz"
get() { # name, sum, address
  [ -f "build/sources/$1" ] || curl -fsSL -o "build/sources/$1" "$3"
  echo "$2 *build/sources/$1" | sha256sum -c --quiet || { echo "$1 is not the file it should be"; rm -f "build/sources/$1"; exit 1; }; cp "build/sources/$1" dist/; }
git -c core.autocrlf=false archive --format=tar --prefix="$N/" "$T" | gzip -n -9 > "$S"
get oboe-1.11.2.tar.gz fcd94c23221770dd720c458c0f49794c4adbb94568ccdf5aaa05a3bcb1e46bf6 https://github.com/google/oboe/archive/refs/tags/1.11.2.tar.gz
get kotlin-stdlib-2.1.21-sources.jar c05e6ead31a9bc17a6fbd5029c4824307992a012546aafb3800f27d1c7ee42be https://repo1.maven.org/maven2/org/jetbrains/kotlin/kotlin-stdlib/2.1.21/kotlin-stdlib-2.1.21-sources.jar
get annotations-13.0-sources.jar 42a5e144b8e81d50d6913d1007b695e62e614705268d8cf9f13dbdc478c2c68e https://repo1.maven.org/maven2/org/jetbrains/annotations/13.0/annotations-13.0-sources.jar
if tar tzf "$S" | grep -iE '\.(p12|jks|keystore|apk|aab)$|/(signing|dist|build)/|local\.properties$'; then echo "NOT GOOD: these do not belong in the source"; rm -f "$S"; exit 1; fi
(cd dist && sha256sum "$N-source.tar.gz" oboe-1.11.2.tar.gz kotlin-stdlib-2.1.21-sources.jar annotations-13.0-sources.jar | tee "$N-source.sha256")
