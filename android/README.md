# TamaPoke on Android

The game itself on a phone: the **real firmware** (`TamaPoke.ino` and its
modules, unmodified) built for Android, the same way `tools/emu` builds it for
the desktop. The round 466×466 panel fills the width of the screen; touch is
the panel's touch.

## How it works

| Piece | Where |
|---|---|
| The game | the firmware sources, compiled as-is (`app/src/main/cpp/CMakeLists.txt`, same list as `tools/emu/build.sh`) |
| Hardware layer | `tools/emu` (canvas, NVS, touch, RTC, SD stubs), shared with the desktop emulator |
| Screen, touch, window | SDL2 (`fetch_sdl.sh`), `main_android.cpp` |
| Sound | the real `audio.cpp` and Game Boy synth; `ESP_I2S.h` + `android_audio.cpp` stand in for the I2S DMA and FreeRTOS |
| Sprites and cries | unpacked from `web/*.pak` into the APK's assets at build time (`unpack_assets.py`); read in place, ~20 MB compressed |
| Save | the emulator's NVS file, in the app's private storage |

### Phone layout

The **main screen** is laid out for a tall phone: the scene, header and
creature (the game's top 312 px) fill the width, the sky's colour carries on
to the top of the screen, and a phone panel sits at the bottom under the
thumbs: straight care bars, the four care buttons, the tile arrows (party /
explore) and a PWR button. It is drawn by `app/src/main/cpp/phone_ui.inc`, with
the game's own fonts and icons, and a panel button is delivered to the game as
a tap on its own button, so the firmware handles it exactly as on the board.

`phone_ui.inc` is appended to the generated sketch at build time, so
`TamaPoke.ino` is untouched; the build only wraps the sketch's
`drawBars(); drawButtons();` in `if (!phonePanelActive)` and stops with an
error if that line ever changes.

Every other screen (menus, battles, Pokedex...) is still the game's 466×466
frame, full width: round on the page colour when it was drawn for the round
glass, square when it is a full scene.

### Phone behaviour (`main_android.cpp`)

- **Clock**: the phone's local time. Setting the clock on the panel still works;
  the app keeps that offset from the phone.
- **Leaving the app** is the board's PWR button: the screen goes off (so the
  creature can sleep at night), the save is written, and on return the time
  spent away is applied exactly as a boot applies time the board was off.
- **Back button** and the panel's PWR button = PWR short press (screen off / on).
- **Vibration**: every game sound effect also vibrates, with its own pattern
  (`MainActivity.PATTERNS`). Turning the game's sound off turns these off too.
- **Reminders**: when the app is left, a notification is scheduled for when the
  first need will reach the warning line (the same line that turns a bar's
  label red: food falls 2/min, the rest 1/min, as `Pet::syncClock` applies it),
  and a second one three hours later. Nothing between 22:00 and 08:00; all
  cancelled when the game is opened. In the game's language (FR/ES, else EN).
- The panel's own dimming after 90 s, and its brightness setting, are shown.
- The save is written every minute and on pause, atomically (temp file +
  rename), because Android can kill a background app without warning.
- Wiping the game or anything else that calls `ESP.restart()` relaunches the
  app, so the next boot finishes the job, as on the board.

Not available on a phone: ESP-NOW link battles (no radio), the step counter
(no IMU), the serial console, and USB pack/save transfer. The battery always
reads 87 %, as in the emulator.

## Build

CI: `.github/workflows/android-apk.yml` builds `TamaPoke.apk` on every push to
`main`, on demand (*Actions → Android APK → Run workflow*), and on a `vX.Y`
tag, where it also attaches the APK to the Release.

Locally (JDK 17, Android SDK + NDK, Python 3):

```bash
bash android/fetch_sdl.sh          # SDL2 sources into android/third_party (gitignored)
cd android && ./gradlew assembleRelease
# -> app/build/outputs/apk/release/app-release.apk
```

### Signing

Android installs an update over an app only if both are signed with the same
key, and uninstalling first deletes the save. So every build signs with one
key: `keys/tamapoke-shared.keystore` (password `tamapoke`), committed on
purpose. It is not a secret -- it only says "built from this repository",
which is all a sideloaded game needs.

To sign with a private key instead, store it as repository secrets:

```bash
keytool -genkeypair -v -keystore tamapoke.jks -alias tamapoke \
        -keyalg RSA -keysize 4096 -validity 10000
base64 -w0 tamapoke.jks    # -> secret ANDROID_KEYSTORE_BASE64
```

plus `ANDROID_KEYSTORE_PASSWORD`, `ANDROID_KEY_ALIAS` and
`ANDROID_KEY_PASSWORD`. Switching keys means one last uninstall.
