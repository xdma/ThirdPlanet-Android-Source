# Third Planet for Android: design

Written on 2026-12-24 for version 1.0.0; 1.0.3 is built the same way. Where the code comes from and what is changed in it:
[PROVENANCE.md](PROVENANCE.md). Google Play: [store/](../store/).

## The aim

Third Planet 1.1.0 (the port of Cranky Man's NACHTFAHRT to the Akai MPC) as an instrument of its own on a phone and a tablet.
The sound, the pieces and the behaviour come from the same source code as in the FM-1's firmware and in the MPC plugin. New
here is only what the host did on the MPC: sound, MIDI, the screen, saving, the life cycle.

Not aims: new pieces and voices, recording, Harmony Link (it is off in the MPC release too).

## The choice of tools

| Option | Why, or why not |
|---|---|
| **Kotlin with views of its own, C++ with Oboe** (chosen) | The shortest way from a touch to the engine, an APK of a few megabytes, TalkBack and UI Automator see every element, full control of services, USB and MIDI |
| Godot 4.8 (as in Stuk8) | 60 MB more; the pads' touches would have to be caught before Godot anyway; Third Planet's screen is mostly knobs and lists |
| A WebView with upstream's emulator | `web/emu` exists already, but there is no low latency, no MIDI with timestamps and no playing in the background |

No AndroidX and no Compose: the screen is drawn on a Canvas, and the one dependency is Oboe.

## The layers

```
touches, menus (Kotlin, UI thread) ──────► command queue ─┐
MIDI IN (Android MIDI threads, Direct USB) ─────► queue ──┤
                                                          ▼
                         tp::host::Host (audio thread, in place of ThirdPlanet.cpp)
                          ├─ app_unit.cpp  the firmware's ui.c + project.c on a virtual panel
                          ├─ engine_android.cpp  amb.c: all the sound, 44100 Hz, blocks of 256
                          ├─ midi_out.h    the layers' notes, the echo guard
                          └─ sky.cpp       the model of the SKY screen
                                                          │
         Oboe (phone, headphones, USB through Android) or Direct USB ◄─ resampling, 44100 → the device's rate
                                                          │
      snapshot of the state (triple buffer) ──► UI        └► MIDI OUT with timestamps ─► ports
```

| Directory | What is there |
|---|---|
| `native/third-planet` | `plugins/ThirdPlanet` from xdma/third-planet v1.1.0; two changes, neither heard in the pieces but for a rare click that is gone ([PROVENANCE.md](PROVENANCE.md), patches 5 and 6) |
| `native/host` | the host in place of the MPC: parameters, pads, clock, state, snapshots. Portable C++17, without Android |
| `native/android` | Oboe, JNI, the Direct USB driver |
| `native/tests` | tests of the host, the clock, the state and USB, and the null test against upstream |
| `app` | the Android app |

## Decisions

1. **The engine is not changed** (but for patch 5, a bug that ASan found, and patch 6, data that nothing used). The vendored code is compiled through a unit of its own,
   `engine_android.cpp`: it includes the same `amb.c` with the same switches (`EN_HOST`, `fp contract(off)`), but does not
   throw the MIDI clock away as the MPC version does. The null test compares the result with the sources of
   FartyPants/fm1-nachtfahrt byte for byte.
2. **The engine's time is the samples rendered**, as on the FM-1 and the MPC. The device's rate does not touch the behaviour:
   the engine always works at 44100 Hz, and a sinc resampler with the exact ratio comes after it.
3. **The audio thread owns the data.** The UI sends commands and reads snapshots. In the audio thread there are no locks, no
   memory allocations and no files.
4. **The parameters** come from `params.h` (the same order, the same ids). Values that the instrument changes itself show on
   the knobs at once.
5. **Sync.** `Off` is the app's own tempo. `On` is an external MIDI clock with start, continue and stop. In place of the MPC's
   timeline there is a tracking filter: it estimates the leader's grid from the timestamps and gives the engine its ticks
   ahead of time by the output's delay, so that the sound falls together with the leader and not behind it. While the tempo is
   external the echo gets it too (through `en_set`; the project does not change).
6. **Clock out** is as on the FM-1: at its own tempo, clock, start and stop go to every output that is switched on.
7. **The layers' outputs**, Sound / MIDI / Both, and channels 1 to 4 are as in Third Planet 1.1.
8. **The state** is the same project block that the FM-1 writes, and the host's values. The file has a CRC and is written
   through a temporary file, and the copy before it is kept; a damaged file is replaced by that copy. After two failed starts
   in a row the pieces begin from their recipes, and the last state and the copy before it go to the list of sessions as
   "Put aside …".
9. **Direct USB** is the driver from Stuk8 (the same author): UAC1/UAC2, direct isochronous transfers, for when Android cannot
   open an interface. It is off by default.
10. **The pads.** The MPC's three banks have become a panel beside any page: LEAD, FX, MOVES. A finger can glide over the pads,
    and the Lead then plays legato. LATCH holds effects without a finger.

## The screen

Third Planet's eleven pages in the same order with the same elements: SKY, PLAY, LAYERS, DRONE, SEQ, LEAD, SEQ 2, PATTERN,
ATMOS, SPACE, CHORDS. The twelfth, SYSTEM, is in place of the MPC's menu: sound, MIDI, Direct USB, sessions, licences. In
portrait the page is above and the pads below; in landscape they are side by side. Pages with knobs do not scroll: the grid
chooses its number of columns, so that a knob never argues with a scroll.

The style is that of the SKY screen on the MPC: black, cream lines, one red accent; the typeface is Barlow Semi Condensed, as
on the FM-1's screen.

## Checks

- The null test of the engine and the app against upstream (x86_64 and arm64).
- The host: every parameter from its least to its greatest, pads, one-shots, mute and solo, saving and restoring, damaged
  files, pause, jumps in the block size.
- The clock: a leader with jitter, a change of tempo, a lost clock, start, stop and continue, the outgoing clock.
- Direct USB on imitated devices.
- On emulators: every page and entry point, turning, the background, a killed process, MIDI with another process.
