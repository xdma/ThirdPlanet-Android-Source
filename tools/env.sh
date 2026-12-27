# Source this in bash (Git Bash on Windows, any shell on macOS and Linux): finds the SDK, NDK and JDK without fixed paths.
case "$(uname -s)" in
  MINGW*|MSYS*|CYGWIN*) native() { cygpath -m "$1"; }; unixp() { cygpath -u "$1"; }; DEF="${LOCALAPPDATA:-$HOME/AppData/Local}/Android/Sdk"; J="${PROGRAMFILES:-C:/Program Files}/Android/Android Studio/jbr";;
  Darwin) native() { echo "$1"; }; unixp() { echo "$1"; }; DEF="$HOME/Library/Android/sdk"; J="/Applications/Android Studio.app/Contents/jbr/Contents/Home";;
  *) native() { echo "$1"; }; unixp() { echo "$1"; }; DEF="$HOME/Android/Sdk"; J="$HOME/android-studio/jbr";;
esac
SDK="$(unixp "${ANDROID_HOME:-${ANDROID_SDK_ROOT:-$DEF}}")"; JAVA_HOME="$(unixp "${JAVA_HOME:-$J}")"
NDK="$SDK/ndk/29.0.14206865"; TC="$(ls -d "$NDK"/toolchains/llvm/prebuilt/*/ | head -1)"
BT="$SDK/build-tools/36.1.0"; ADB="${ADB:-$SDK/platform-tools/adb}"
PY="$(for p in python3 python; do "$p" -c "" 2>/dev/null && echo "$p" && break; done)"
export JAVA_HOME ANDROID_HOME="$(native "$SDK")"
target() { case "$1" in arm64-v8a) echo aarch64-linux-android26;; *) echo x86_64-linux-android26;; esac; }
KEYS="${TP_SIGNING:-$(native "$PWD")/signing}"      # where the key is: signing/ here, or the folder that TP_SIGNING names (an absolute path)
