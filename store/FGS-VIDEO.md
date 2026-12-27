# The video for the foreground service form

About 30 seconds, on a real phone, with the very app that goes to Google Play. The piece is **Sakura Rain**. Nothing here
uploads anything.

## The phone, once

On a Mac or any computer with `adb` (Android's platform tools) and Python 3.9 or newer: unpack
`ThirdPlanet-Android-1.0.3-source.tar.gz`, put `ThirdPlanet-Android-1.0.3.apk` and its `.sha256` into a folder `dist` inside it,
and in the unpacked folder:

```bash
adb devices                                                             # the phone's serial number, in place of SERIAL below
(cd dist && shasum -a 256 -c ThirdPlanet-Android-1.0.3.apk.sha256)
adb -s SERIAL install -r dist/ThirdPlanet-Android-1.0.3.apk             # made out of the bundle; keeps the sessions of an earlier version
```

Open the app and allow notifications. On SYSTEM, "Start playing when opened" is off (as it is by default) and "Play on in the
background" is on (as it is by default). On SKY, tap Piece and take Sakura Rain. Switch on Do not disturb, so that nobody's
messages come into the picture, and turn the media volume up.

## A: by hand, with sound (this one for the form)

Pull down the quick settings, Screen record, record **device audio**, the whole screen. Then:

| Seconds | Do | What has to be seen and heard |
|---|---|---|
| 0 to 3 | Third Planet is open, at rest | Silence, the round button shows Play |
| 3 to 10 | Tap **Play** | The music starts, the screen moves |
| 10 to 18 | Go **Home** | The home screen, the music goes on |
| 18 to 25 | Pull down the **notifications**; if Third Planet is folded, tap its arrow | "Third Planet, Playing" with its Stop button, the music goes on |
| 25 to 28 | Tap **Stop** | The music ends, the notification goes |
| 28 to 32 | Open Third Planet again | At rest, silence |

End the recording and listen to it. The app asks Android for the shortest path to the speaker, which a phone may leave out of a
recording of the device's audio: if the video is silent, record again with "Device audio and microphone".

## B: by a script, without sound

```bash
python3 store/fgs-video.py SERIAL
```

The phone is unlocked. The script goes through the same steps, compares the installed app with the APK in `dist/` byte for byte, asks Android at each step
whether the app sounds and whether its service runs, and leaves `dist/fgs-1.0.3-<device>.mp4`. Android's own recorder for
scripts takes no sound. It serves as a check of the steps before A, and as the video if a silent one is accepted.
