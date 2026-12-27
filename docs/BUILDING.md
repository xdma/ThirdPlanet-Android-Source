# Building Third Planet for Android

This repository at the tag `v<version>` is the complete source of the app of that version. The release page of the tag also
has the sources of the libraries that are inside the app as binaries.

## What it takes

| Tool | Version | From |
|---|---|---|
| JDK | 17 or newer (the one in Android Studio does) | Android Studio, or any OpenJDK |
| Android SDK platform | 36 | `sdkmanager "platforms;android-36"` |
| Android build tools | 36.1.0 | `sdkmanager "build-tools;36.1.0"` |
| Android NDK | 29.0.14206865 | `sdkmanager "ndk;29.0.14206865"` |
| CMake | 3.31.6 | `sdkmanager "cmake;3.31.6"` |
| Gradle | 8.14.5 | the wrapper fetches it and checks its sum |
| Android Gradle plugin, Kotlin | 8.13.2, 2.1.21 | Gradle fetches them |

bash and git are needed too: Git Bash on Windows, any shell on macOS and Linux. `tools/env.sh` finds the SDK where Android
Studio puts it, or by `ANDROID_HOME`, and the JDK by `JAVA_HOME`. `gradle/wrapper/gradle-wrapper.jar` is the one of Gradle 7.0
(SHA-256 `e996d452…c9e637`, as Gradle publishes it); it only starts the version named above.

## Build it

```bash
tools/build.sh debug arm64-v8a        # build/apk/ThirdPlanet-debug-arm64-v8a.apk, for a phone
tools/build.sh debug x86_64           # for an emulator
adb install -r build/apk/ThirdPlanet-debug-arm64-v8a.apk
```

`WORKERS=8 tools/build.sh …` uses more of the computer; the default is 2.

## A version of your own

You may change the app and give it to others under the GPL, version 3, with your source.

```bash
tools/make-key.sh                     # once: a key of your own, in signing/, which git ignores
```

A key kept elsewhere is named by its folder, an absolute path: `TP_SIGNING=/path/to/signing tools/bundle.sh`.

The author's key is not a part of the source, and nothing in the app asks for it: it runs with any key. Android does not
install an app over one with the same id and another key, so remove the author's version first (export your sessions before
that), or change `applicationId` in `app/build.gradle.kts`. The names and marks in `NOTICE` belong to their owners.

`tools/bundle.sh` makes the signed App Bundle for Google Play and, out of that very bundle, one APK that installs by itself
(ARM64 and x86_64). `tools/sources.sh` makes the source archives, `tools/record.sh` the record of the build. They work from a
clean tree at the version's tag, and leave what they made in `dist/` with its SHA-256. `tools/release.sh` makes a signed APK
for ARM64 alone without a bundle, if you need no more than that. The scripts that sign compare the key with
`tools/certificate.sha256`, the author's certificate: put your own there.

## What is inside, and where its source is

| In the app | Version | Its source |
|---|---|---|
| `libthirdplanet.so`, `classes.dex` | this tag | `native/`, `app/` |
| `liboboe.so` | 1.11.2, from Maven, unchanged | `oboe-1.11.2.tar.gz` on the release page; <https://github.com/google/oboe/tree/1.11.2> |
| Kotlin standard library, JetBrains annotations | 2.1.21, 13.0, from Maven, unchanged | `kotlin-stdlib-2.1.21-sources.jar`, `annotations-13.0-sources.jar` on the release page |
| `libc++_shared.so` | from NDK 29.0.14206865, unchanged | <https://android.googlesource.com/toolchain/llvm-project/>; a part of the compiler |
| Barlow Semi Condensed | | the font files are in `app/src/main/res/font/` |

`rainloop.c` and `pianosamp.c` in the engine are recordings in the form upstream publishes them in. Upstream's tools that
write such files from a WAV file are `tools/make_rainloop.c` and `tools/make_piano.c` in
[fm1-nachtfahrt](https://github.com/FartyPants/fm1-nachtfahrt/tree/f2de0d6f884d02ef29be58c010056224ef5dd98d/tools).

## Test it

With a device or an emulator connected: `tools/null-tests.sh -s SERIAL` (the sound against upstream's, bit for bit),
`tools/host-tests.sh -s SERIAL`, `tools/usb-tests.sh -s SERIAL`, and `tools/ui-test.py SERIAL` with a debug build installed.
