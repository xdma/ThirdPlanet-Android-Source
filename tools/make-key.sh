#!/usr/bin/env bash
# Makes the key this app is signed with, once: signing/ (not in git). Keep a copy: without it no update installs over the app.
set -eu
cd "$(dirname "$0")/.."; . tools/env.sh
[ -f signing/signing.properties ] && { echo "signing/ is there already"; exit 0; }
mkdir -p signing; P="$("$PY" -c 'import secrets; print(secrets.token_urlsafe(24))')"
"$JAVA_HOME/bin/keytool" -genkeypair -keystore signing/thirdplanet.p12 -storetype PKCS12 -storepass "$P" -alias thirdplanet -keyalg RSA -keysize 4096 -validity 14600 -dname "CN=Third Planet for Android" 2>/dev/null
printf 'file=thirdplanet.p12\nalias=thirdplanet\npassword=%s\n' "$P" > signing/signing.properties; chmod 600 signing/*; ls signing
