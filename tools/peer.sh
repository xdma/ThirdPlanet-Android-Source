#!/usr/bin/env bash
# Builds build/peer/peer.jar, the other process of tools/ui-test.py.
set -eu
cd "$(dirname "$0")/.."; . tools/env.sh; B=build/peer; mkdir -p $B
J="$(native "$SDK/platforms/android-36/android.jar")"
"$JAVA_HOME/bin/javac" --release 11 -cp "$J" -d $B tools/peer/Peer.java
"$JAVA_HOME/bin/java" -cp "$(native "$BT/lib/d8.jar")" com.android.tools.r8.D8 --min-api 26 --lib "$J" --output $B/peer.jar $B/*.class
ls -la $B/peer.jar
