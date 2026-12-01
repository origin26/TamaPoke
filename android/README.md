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

Phone-specific behaviour (`main_android.cpp`):

- **Clock**: the phone's local time. Setting the clock on the panel still works;
  the app keeps that offset from the phone.
- **Leaving the app** is the board's PWR button: the screen goes off (so the
  creature can sleep at night), the save is written, and on return the time
  spent away is applied exactly as a boot applies time the board was off.
- **Back button** = PWR short press (screen off / on).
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

Without a key the APK is signed with a debug key: it installs, but each CI
build has a different key, so an update means uninstalling first, **which
deletes the save**. To update in place, make a key once and store it as
repository secrets:

```bash
keytool -genkeypair -v -keystore tamapoke.jks -alias tamapoke \
        -keyalg RSA -keysize 4096 -validity 10000
base64 -w0 tamapoke.jks    # -> secret ANDROID_KEYSTORE_BASE64
```

plus `ANDROID_KEYSTORE_PASSWORD`, `ANDROID_KEY_ALIAS` (`tamapoke`) and
`ANDROID_KEY_PASSWORD`. Keep the `.jks` out of the repository.
