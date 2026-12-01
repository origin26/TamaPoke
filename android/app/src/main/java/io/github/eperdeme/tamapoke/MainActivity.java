package io.github.eperdeme.tamapoke;

import android.content.Intent;

import org.libsdl.app.SDLActivity;

/**
 * The game itself is native (libmain.so: the firmware plus tools/emu, see
 * src/main/cpp); SDLActivity loads it and hands it the screen, touch and sound.
 */
public class MainActivity extends SDLActivity {

    /**
     * Called from native code for ESP.restart(): a wipe or a restored save is
     * finished by the next boot, so the app relaunches in a fresh process.
     */
    public void restartApp() {
        Intent intent = getPackageManager().getLaunchIntentForPackage(getPackageName());
        if (intent != null) {
            intent.addFlags(Intent.FLAG_ACTIVITY_NEW_TASK | Intent.FLAG_ACTIVITY_CLEAR_TASK);
            startActivity(intent);
        }
        Runtime.getRuntime().exit(0);
    }
}
