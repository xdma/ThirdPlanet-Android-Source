# Play Console: the answers, and why

From the code and the built bundle of version 1.0.3. `tools/bundle.sh` fails if the bundle asks for any other permission.

## Data safety

| Question | Answer |
|---|---|
| Does the app collect or share any of the required user data types? | **No** |
| Privacy policy | The page on the developer's own site, with the text of `docs/PRIVACY.md`; or `https://github.com/xdma/ThirdPlanet-Android-Source/blob/main/docs/PRIVACY.md`. It has to open for everybody before the form is sent, and say the same as the text inside the app |
| Account creation, deletion | None |

| What the code does | Why it is not "collected" |
|---|---|
| No `INTERNET` permission, no analytics, ads, billing or other SDK. Libraries: Oboe, Kotlin | Nothing can be sent off the device by the app |
| State, sessions and settings in private storage (`Store.kt`, `Prefs.kt`); names of MIDI devices switched on or off (`Midi.kt`), the chosen USB interface (`Usb.kt`) | Stays on the device |
| Android's cloud backup of `sessions` only, on Android 12 and newer; device transfer of sessions, state and `app.xml` (`data_rules.xml`) | Done by Android at the user's wish, the developer has no access. The policy says so |
| Export and import through Android's file picker | The user's own act, one file at a time |
| MIDI and sound to devices and to MIDI apps the user connects | Music, not user data |
| Links to GitHub | Opened in the browser |

## App content

| Form | Answer |
|---|---|
| Ads | No |
| In-app purchases | None |
| App access | Everything is open, no sign-in |
| Target audience | 18 and over only. Not designed for children |
| Content rating | Category for utilities and other apps; no violence, sex, language, drugs, gambling, user communication or sharing of location. The rating it gives may be lower than 18: that is a rating of the content, the audience is set apart from it |
| Advertising ID | Not used |
| Government, finance, health, news | No |

## Foreground service: media playback

Type `mediaPlayback`. Text for the form:

```text
Third Planet is a musical instrument that plays continuously. When the user has pressed Play and then leaves the app or turns the screen off, the service keeps the music playing. A notification is shown all that time, with a Stop button. If the service were stopped or put off, the music would break off. The user can turn background playing off in the app (SYSTEM, Play on in the background).
```

The video of about 30 seconds: [FGS-VIDEO.md](FGS-VIDEO.md). It is made on a real phone with the APK made out of the bundle.
