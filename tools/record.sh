#!/usr/bin/env bash
# The record of a release, dist/ThirdPlanet-Android-<version>-build-record.txt: what was built, from which commit, with which
# tools, the sums of the files, and the results in the test logs in build/logs/<version>/.   tools/record.sh
set -euo pipefail
cd "$(dirname "$0")/.."; . tools/env.sh
V="$(sed -n 's/.*versionName = "\(.*\)".*/\1/p' app/build.gradle.kts)"; N="ThirdPlanet-Android-$V"; R="dist/$N-build-record.txt"; L="build/logs/$V"
[ -z "$(git status --porcelain)" ] && [ "$(git rev-parse HEAD)" = "$(git rev-parse -q --verify "refs/tags/v$V^{commit}")" ] || { echo "not a clean tree at the tag v$V"; exit 1; }
GRADLE="$(sed -n 's/^distributionUrl=.*gradle-\(.*\)-bin.zip.*/\1/p' gradle/wrapper/gradle-wrapper.properties)"
{ echo "Third Planet for Android $V, build record, $(date -u '+%Y-%m-%d %H:%M UTC')"
  echo; echo "tag     v$V  $(git rev-parse "v$V")"; echo "commit  $(git rev-parse HEAD)"; echo "tree    $(git rev-parse 'HEAD^{tree}')"
  echo "native  $(git rev-parse HEAD:native)"; echo "app     $(git rev-parse HEAD:app)"; echo "amb.c   $(git rev-parse HEAD:native/third-planet/src/nachtfahrt/dsp/amb.c)"
  echo; echo "Gradle $GRADLE; NDK 29.0.14206865; CMake 3.31.6; build-tools 36.1.0; Oboe 1.11.2; bundletool 1.18.1"
  grep -oE 'id\("[a-z.]+"\) version "[^"]+"' build.gradle.kts; "$JAVA_HOME/bin/java" -version 2>&1 | head -1; uname -s
  echo "certificate SHA-256 $(cat tools/certificate.sha256)"
  echo; echo "SHA-256"; (cd dist && sha256sum "$N.aab" "$N.apk" "$N-source.tar.gz" oboe-1.11.2.tar.gz kotlin-stdlib-2.1.21-sources.jar annotations-13.0-sources.jar)
  echo; echo "TESTS (the first line of each log says what was tested)"
  for f in "$L"/*.txt; do echo; echo "-- $(basename "$f" .txt)"; head -1 "$f"; grep -aE 'FAIL|PASSED|[0-9]+ passed|checks, [0-9]+ failed' "$f" | cut -c1-200 | tail -15 || true; done
} > "$R"
if grep -nE '[A-Za-z]:[\\/]|/Users/|/home/' "$R"; then echo "NOT GOOD: a path of this computer is in it"; rm -f "$R"; exit 1; fi
(cd dist && sha256sum "$(basename "$R")" > "$N-build-record.sha256"); cat "$R"
