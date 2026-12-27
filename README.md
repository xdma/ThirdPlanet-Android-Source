# Third Planet for Android

A generative synthesizer for Android 8 and newer, on phones and tablets: NACHTFAHRT, Cranky Man's firmware for the M-VAVE
FM-1, in the form it has on the Akai MPC as [Third Planet 1.1.0](https://github.com/xdma/third-planet). Inside are the same
engine and the same app logic (the sources of [NACHTFAHRT](https://github.com/FartyPants/fm1-nachtfahrt) at `f2de0d6`); new
is only what stands around them: sound, MIDI, the screen, saving.

Free software, GPL-3.0-only. No ads, no purchases, no internet access.

[Building it](docs/BUILDING.md) · [Where the code and the music come from](docs/PROVENANCE.md) · [Authors](NOTICE) ·
[Privacy](docs/PRIVACY.md) · [Design](docs/DESIGN.md)

![The SKY, LAYERS, PATTERN and SYSTEM pages](docs/images/portrait.png)

![SKY in landscape](docs/images/landscape.png)

## Installing

The [v1.0.3 release page](https://github.com/xdma/ThirdPlanet-Android-Source/releases/tag/v1.0.3) contains the complete
corresponding source, dependency source archives and SHA-256 checksums. It does not provide a signed APK.

The Android app is intended for Google Play; a store link will be added here once the listing is publicly available.
To build and install it yourself now, follow [docs/BUILDING.md](docs/BUILDING.md), using your own signing key.

The app has no permission for the microphone, for files or for the network. Notifications are only for the Stop button while
the instrument plays in the background.

The author's signing key is not in the repository. Sign a build of your own with a key of your own:
[docs/BUILDING.md](docs/BUILDING.md).

## Playing

- **The round button** is Play. The app opens at rest; starting by itself can be switched on on the SYSTEM page.
- **A knob**: drag up or down. Tap it for an exact value or a list. Double-tap it for the value of the piece's recipe.
- **The pages** at the bottom are the eleven of the MPC version, and SYSTEM: sound, MIDI, USB, sessions, licences.
- **The pads**: LEAD plays notes of the scale (a finger can glide over them), FX has sixteen effects, MOVES has gestures.
  LATCH holds an effect without a finger. The PADS button hides them.
- **MIDI**: choose the devices on SYSTEM (In / Out). Other apps see the instrument as "Third Planet". Sync follows an
  external clock; without Sync the instrument can send a clock itself.
- **An FM-1 and other synthesizers** connect over USB as MIDI devices. The layers' outputs (Drone, Seq, Lead, Seq 2) are
  Sound, MIDI or Both, on channels 1 to 4.
- **Direct USB** (SYSTEM, Play on it) sends the sound straight to an audio interface, past Android's mixer.
- The state saves itself a second and a half after a touch, and comes back even if Android has killed the app. A session is a
  named copy, which can be exported.

## What has been checked

The emulator checks below were run on 27 December 2026, on Android 17 (API 37, x86_64, 16 KB pages).
The exact 1.0.3 APK was also tested on a physical Google Pixel 7: clean installation and launch, current session export
and import, playback continuing after returning to Android Home, and stopping the foreground playback service.
This is a physical smoke test, not a measurement of audio latency or MIDI timing; physical USB and MIDI hardware
were not tested.

| What | How | Result |
|---|---|---|
| The engine and the app's logic against upstream | `tools/null-tests.sh`: 10 pieces and 12 scripts, on x86_64 and on ARM64 (translated) | identical bit for bit, with patch 5 put into both |
| The host: parameters, pads, MIDI, clock, sessions, threads | `tools/host-tests.sh`, x86_64 | 13 of 13 groups |
| The Direct USB driver | `tools/usb-tests.sh`, on imitated devices | 80 of 80 |
| The app from outside | `tools/ui-test.py`, parts `about`, `life` and `midi`: background, a call, another player, Stop, a killed process, MIDI with another process | 42 of 42 in each part's last run |

Following an outside MIDI clock is not steady on this emulator while the computer is busy: the part `midi` failed in two of four
runs, the notes 13 ms from the leader's grid at 133 BPM in place of the usual 3, and once the app's own clock stood still for 50 ms. Run in
turn under the same load, 1.0.2 and 1.0.3 were alike (3 ms on average, single notes of 1.0.2 up to 59 ms late). Physical MIDI clock timing remains unmeasured.

The version before this one (1.0.2, not published) differs from 1.0.3 in the engine only by the data that nothing used
([docs/PROVENANCE.md](docs/PROVENANCE.md), patch 6), and in the app only by its texts, its number and the source's address. It
went through all seven parts of `tools/ui-test.py`: also 195 controls on 11 pages, the pads, sessions with export and import, and
damaged files, 115 checks, each part passing in its last run. Two had failed in the first run on a loaded emulator: a test that
did not scroll to its button, and one swipe on a control that answered 20 of 20 times afterwards.

Version 1.0.0 of 24 December 2026 also covered what was not repeated: Android 8 (API 26), and the host and USB tests under ASan
and UBSan.

## What remains unverified on physical hardware

- Delay, clicks and heat on a real phone: an emulator's sound and screen are software.
- Work with an FM-1 itself: MIDI over USB both ways, port names, clock with it.
- Direct USB on real interfaces. The driver has only been checked on imitations.
- Bluetooth headphones and Bluetooth MIDI, and pulling out headphones or a cable (the system's signal about it has been
  checked on an Android 8 emulator).
- How a particular maker's system treats playing in the background.

## Differences from the MPC version

- No Harmony Link (it is off in the MPC release too).
- The tempo is the app's own or an external MIDI clock's; there is no MPC project timeline.
- A leader's Stop is heard after the output's delay: notes already in the buffer play out (up to 0.12 s on an emulator).
- After a call or a change of audio output, the Drone on an outside synthesizer comes in with the next chord: the engine sends
  its notes only when they change.
- There are things the MPC did not need: clock out, sessions, lists of audio and MIDI devices.
- One bug of the engine is put right: the delay line now and then read one sample past the end of its buffer, a faint click
  at worst. [docs/PROVENANCE.md](docs/PROVENANCE.md), patch 5.
- The data of a written theme that upstream keeps for the tenth piece, and that nothing plays there or here, is left out,
  because its author is not known. The sound is the same bit for bit: patch 6.

## Building

It takes the Android SDK 36, NDK 29, CMake 3.31 and the JDK of Android Studio; `tools/env.sh` finds them. The exact versions
and the libraries' sources: [docs/BUILDING.md](docs/BUILDING.md).

```bash
tools/build.sh debug x86_64,arm64-v8a    # for an emulator
tools/make-key.sh                        # once: a key of your own
tools/bundle.sh                          # from the version's tag: the signed AAB for Google Play, and the APK made from it
tools/sources.sh                         # the source archive and the libraries' sources for the release page
tools/record.sh                          # what was built, from what and with what, with the sums and the test logs
```

How the code is laid out, and why: [docs/DESIGN.md](docs/DESIGN.md).

## Licence and authors

GPL-3.0-only, because the engine inside is. Whoever receives the app has the right to its complete source: the tag
`v<version>` of this repository and the archives on the release page.

NACHTFAHRT is by Cranky Man; before it came DUB-1, AMB-1 (Charles Vestal) and Felucca (Leo Kuroshita, Hügelton Instruments).
The MPC port and this version are by Dima Shostak. The USB driver and a part of the sound and MIDI code were brought over from
Stuk-8 by the same author, and are GPL-3.0-only here too. The full list: [NOTICE](NOTICE) and
[docs/PROVENANCE.md](docs/PROVENANCE.md).

The app is not affiliated with Cranky Man, M-VAVE, Hügelton Instruments, inMusic, Akai Professional or the musicians whom the
pieces' names recall. The material for Google Play: [store/](store/).
