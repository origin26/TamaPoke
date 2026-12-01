package io.github.eperdeme.tamapoke;

import android.Manifest;
import android.app.AlarmManager;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.os.Build;
import android.os.Bundle;
import android.os.VibrationEffect;
import android.os.Vibrator;
import android.os.VibratorManager;

import org.libsdl.app.SDLActivity;

import java.util.Calendar;

/**
 * The game itself is native (libmain.so: the firmware plus tools/emu, see
 * src/main/cpp); SDLActivity loads it and hands it the screen, touch and sound.
 * The methods here are what the native side calls for the phone's own
 * features: vibration, reminders and restarting.
 */
public class MainActivity extends SDLActivity {

    /** Up to this many reminders are scheduled at once (request codes 0..MAX-1). */
    private static final int MAX_REMINDERS = 4;

    @Override
    protected void onCreate(Bundle savedInstanceState) {
        super.onCreate(savedInstanceState);
        ReminderReceiver.ensureChannel(this);
        if (Build.VERSION.SDK_INT >= 33
                && checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS) != PackageManager.PERMISSION_GRANTED) {
            requestPermissions(new String[] { Manifest.permission.POST_NOTIFICATIONS }, 1);
        }
    }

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

    // ---- vibration ----------------------------------------------------------------

    /**
     * One pattern per game sound effect (audio.h's Sfx order), in the usual
     * off/on/off/on milliseconds. -1 is a tap on the phone panel.
     */
    private static final long[][] PATTERNS = {
        { 0, 10 },                       // SFX_TAP
        { 0, 25 },                       // SFX_EAT
        { 0, 20 },                       // SFX_PLAY
        { 0, 20, 60, 20 },               // SFX_HEART
        { 0, 40, 60, 40, 60, 120 },      // SFX_HATCH
        { 0, 60, 80, 60, 80, 200 },      // SFX_EVOLVE
        { 0, 30, 50, 80 },               // SFX_MEDAL
        { 0, 30, 40, 30 },               // SFX_DENY
        { 0, 150 },                      // SFX_BYE
        { 0, 40, 50, 90 },               // SFX_LEVEL
        { 0, 35 },                       // SFX_HIT
        { 0, 45 },                       // SFX_BEAM
        { 0, 20 },                       // SFX_STATUS
        { 0, 50, 30, 60 },               // SFX_SUPER
        { 0, 180 },                      // SFX_FAINT
        { 0, 50, 60, 50, 60, 160 },      // SFX_VICTORY
    };
    private static final long[] PANEL_TAP = { 0, 12 };

    private Vibrator vibrator() {
        if (Build.VERSION.SDK_INT >= 31) {
            VibratorManager vm = (VibratorManager) getSystemService(Context.VIBRATOR_MANAGER_SERVICE);
            return vm != null ? vm.getDefaultVibrator() : null;
        }
        return (Vibrator) getSystemService(Context.VIBRATOR_SERVICE);
    }

    @SuppressWarnings("deprecation")
    public void vibrate(int sfx) {
        long[] pattern = sfx < 0 ? PANEL_TAP : sfx < PATTERNS.length ? PATTERNS[sfx] : null;
        if (pattern == null) return;
        try {
            Vibrator v = vibrator();
            if (v == null || !v.hasVibrator()) return;
            if (Build.VERSION.SDK_INT >= 26) v.vibrate(VibrationEffect.createWaveform(pattern, -1));
            else v.vibrate(pattern, -1);
        } catch (RuntimeException ignored) {
            // a vibrator that refuses is not worth stopping the game for
        }
    }

    // ---- reminders ----------------------------------------------------------------

    private PendingIntent reminderIntent(int slot, int kind, String name, int lang) {
        Intent intent = new Intent(this, ReminderReceiver.class)
                .putExtra(ReminderReceiver.EXTRA_KIND, kind)
                .putExtra(ReminderReceiver.EXTRA_NAME, name)
                .putExtra(ReminderReceiver.EXTRA_LANG, lang);
        return PendingIntent.getBroadcast(this, slot, intent,
                PendingIntent.FLAG_UPDATE_CURRENT | PendingIntent.FLAG_IMMUTABLE);
    }

    /** Moves a time that falls at night (22:00-08:00) to 08:00. */
    private static long outsideQuietHours(long at) {
        Calendar c = Calendar.getInstance();
        c.setTimeInMillis(at);
        int h = c.get(Calendar.HOUR_OF_DAY);
        if (h >= 22 || h < 8) {
            if (h >= 22) c.add(Calendar.DAY_OF_MONTH, 1);
            c.set(Calendar.HOUR_OF_DAY, 8);
            c.set(Calendar.MINUTE, 0);
            c.set(Calendar.SECOND, 0);
        }
        return c.getTimeInMillis();
    }

    /**
     * Called from native code when the app goes to the background:
     * minutesFromNow[i] and kinds[i] describe each reminder (see phone_ui.inc).
     */
    public void scheduleReminders(int[] minutesFromNow, int[] kinds, String name, int lang) {
        cancelReminders();
        AlarmManager alarms = (AlarmManager) getSystemService(Context.ALARM_SERVICE);
        if (alarms == null) return;
        long now = System.currentTimeMillis();
        int n = Math.min(Math.min(minutesFromNow.length, kinds.length), MAX_REMINDERS);
        for (int i = 0; i < n; i++) {
            long at = outsideQuietHours(now + minutesFromNow[i] * 60_000L);
            // inexact on purpose: a pet reminder does not need an exact-alarm permission
            alarms.setAndAllowWhileIdle(AlarmManager.RTC_WAKEUP, at, reminderIntent(i, kinds[i], name, lang));
        }
    }

    /** Called from native code when the player is back: nothing left to remind. */
    public void cancelReminders() {
        AlarmManager alarms = (AlarmManager) getSystemService(Context.ALARM_SERVICE);
        for (int i = 0; i < MAX_REMINDERS; i++) {
            PendingIntent pi = reminderIntent(i, 0, "", 0);
            if (alarms != null) alarms.cancel(pi);
            pi.cancel();
        }
        NotificationManager nm = (NotificationManager) getSystemService(Context.NOTIFICATION_SERVICE);
        if (nm != null) nm.cancel(ReminderReceiver.NOTIFICATION_ID);
    }
}
