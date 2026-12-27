# Where this code comes from

Third Planet for Android is GPL-3.0-only, because the engine and the app inside it are.

```
Felucca (Leo Kuroshita, Hügelton Instruments) ─► AMB-1 (Charles Vestal) ─► DUB-1 ─► NACHTFAHRT (Cranky Man)
                                                                                         │ engine + app, byte for byte
                                                             Third Planet for MPC (Dima Shostak) ─► this port
```

| Part | Origin | Pin | Licence |
|---|---|---|---|
| `native/third-planet/src/nachtfahrt/` | [FartyPants/fm1-nachtfahrt](https://github.com/FartyPants/fm1-nachtfahrt) | `f2de0d6f884d02ef29be58c010056224ef5dd98d` (2026-11-15, the head of its main branch on 2026-12-24) | GPL-3.0-only; every origin inside it in `LICENSING.md` there |
| `native/third-planet/` | [xdma/third-planet](https://github.com/xdma/third-planet), `plugins/ThirdPlanet`, v1.1.0 | `f9177902123f6da9b57a69c72a71e7c5b350bc29`; its history is in that repository | GPL-3.0-only |
| `native/android/usb/`, `native/tests/usb_tests.cpp`, `Usb.kt`, `DirectMidi.kt` | adapted from Stuk-8 by Dima Shostak (a private repository without a licence file) | read on 2026-12-24 | by the same author; published here as GPL-3.0-only |
| `native/android/output.*`, `Midi.kt`, `PlaybackService.kt`, `tools/peer/Peer.java` | written after Stuk-8's counterparts | the same | the same |
| `native/host/`, the rest of `app/` and `tools/` | new | | GPL-3.0-only |
| Oboe 1.11.2, libc++ (NDK 29), the Kotlin standard library | Maven Central, the NDK | | Apache-2.0 (libc++ with LLVM exceptions) |
| Barlow Semi Condensed | the port's `skins/` | | SIL OFL 1.1 |

Nothing from Akai's plugin SDK is used here.

## Changes to the vendored code

Patches 1 to 4 are the MPC port's own: `native/third-planet/docs/VENDOR.md`. This port adds two:

5. `src/nachtfahrt/dsp/amb.c`, `wd_read()`: a read position a hair below zero, `r = -1e-6` say, gets `WD_N` added, and
   the sum rounds up to `WD_N` itself, so `b[i0]` is read one past the end of the delay line. Three lines put it back
   to the first sample. AddressSanitizer found it. On an FM-1 it reads whatever stands behind the buffer, a click at
   worst; it does happen in practice, in the second piece.

   Without the patch the sound was identical to upstream's, bit for bit. With it the null test
   (`tools/null-tests.sh`) puts the same three lines into its copy of upstream, and the two are identical again.

6. `src/nachtfahrt/dsp/amb.c`, `ld_seed()` (2026-12-27, version 1.0.3): the data of a written theme for the tenth piece, Umeda,
   and the code that read it are left out. Upstream took that theme from a recording of music in a public place. Who wrote the
   music is not known, nor is any permission, and a licence of NACHTFAHRT's cannot give what is not its author's.

   Nothing that can be heard changes. The engine would use the theme only after a call of `en_piece_theme()`, and nothing calls
   that: not the FM-1's firmware at the pin, not Third Planet for MPC, not this app (`native/third-planet/docs/ui-behavior-map.md`,
   quirk Q2). Piece 10 was rendered for 120 s with and without the data, by the engine alone and through the app: the same bit
   for bit. The null test compares with an upstream that still has it, and the two are identical.

This repository begins with version 1.0.3. The versions before it were not published.

The original repositories were only read. Neither the bug nor the fix has been reported upstream.

## The creative material

Checked on 2026-12-27 in the sources at the pin and in upstream's history. This is a reading of the licences, not legal advice.

| Material | What it is | What it rests on |
|---|---|---|
| Pieces 1 to 9 | Tables of settings (`PC_*` in `amb.c`): key, tempo, voices, levels, lengths; Sakura Rain also has eight chords, a common progression. **No melody or sequence of notes is stored**: the engine draws them as it plays. Upstream's manual says of the musicians it names: "nothing of theirs is in it" | NACHTFAHRT, GPL-3.0-only |
| Piece 10, Umeda | The same. The data of a written theme that upstream keeps for it is not here: patch 6 | NACHTFAHRT, GPL-3.0-only |
| The pieces' names | Six recall albums of the 1970s, one a musician's other name | Short names; no text, picture or sound goes with them. The store's page does not use them |
| Stereo Rain, `rainloop.c` | 4.47 s of rain | "The author's own recording" (commit `df85186`, `LICENSING.md`, `MANUAL.md`), put by him into a program he publishes as "free software under the GNU General Public License, version 3 only". The table's licence column says "the author's" of the recording and names no other terms. We read it as covered by the whole's licence. No piece uses it by default |
| Water | Three filters fitted to a spectrum, no recording | NACHTFAHRT, GPL-3.0-only |
| Piano, `pianosamp.c` | Three notes of a Kawai grand | Virtual Community Sample Library, CC0 |
| FM recipes, `fm.c` | Sixteen sounds of `app/presets.c` in fm1_open | Its header: GPL-3.0-only with a linking exception; taken under the GPL without the exception, as section 7 allows |
| Cloud | A granular effect "after JIANT's CLOUD" | JIANT is GPL-3.0-only: the same licence, whether the code counts as derived or not; its author is named in `NOTICE` |
| Third Planet's pictures, icon and screens | Drawn by `native/third-planet/tools/gen_art.py`, `gen_skin.py`, `store/make-graphics.py` and the app itself | Dima Shostak, GPL-3.0-only |
| Barlow Semi Condensed | The font files upstream uses | SIL OFL 1.1 |

## How to check

- The vendored directory: `plugins/ThirdPlanet` of [xdma/third-planet](https://github.com/xdma/third-planet) at `f917790` against
  `native/third-planet` here. Patches 5 and 6 in `amb.c` are the only difference.
- The sound and the app against upstream: `tools/null-tests.sh`.
