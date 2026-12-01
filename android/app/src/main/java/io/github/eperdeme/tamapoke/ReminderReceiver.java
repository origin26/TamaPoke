package io.github.eperdeme.tamapoke;

import android.Manifest;
import android.app.Notification;
import android.app.NotificationChannel;
import android.app.NotificationManager;
import android.app.PendingIntent;
import android.content.BroadcastReceiver;
import android.content.Context;
import android.content.Intent;
import android.content.pm.PackageManager;
import android.os.Build;

/**
 * Posts the reminder MainActivity.scheduleReminders() set up: "Chikorita is
 * hungry", in the game's own language (Spanish, English or French; the
 * others fall back to English). Tapping it opens the game.
 */
public class ReminderReceiver extends BroadcastReceiver {

    static final String CHANNEL_ID = "reminders";
    static final int NOTIFICATION_ID = 1;
    static final String EXTRA_KIND = "kind";
    static final String EXTRA_NAME = "name";
    static final String EXTRA_LANG = "lang";

    // kinds, as phone_ui.inc numbers them
    private static final int FOOD = 1, JOY = 2, ENERGY = 3, HYGIENE = 4, MISS = 9;
    // the game's Lang enum (i18n.h)
    private static final int LANG_ES = 0, LANG_FR = 2;

    static void ensureChannel(Context ctx) {
        if (Build.VERSION.SDK_INT < 26) return;
        NotificationManager nm = (NotificationManager) ctx.getSystemService(Context.NOTIFICATION_SERVICE);
        if (nm == null || nm.getNotificationChannel(CHANNEL_ID) != null) return;
        NotificationChannel ch = new NotificationChannel(CHANNEL_ID,
                ctx.getString(R.string.reminder_channel), NotificationManager.IMPORTANCE_DEFAULT);
        ch.setDescription(ctx.getString(R.string.reminder_channel_desc));
        nm.createNotificationChannel(ch);
    }

    private static String[] text(int kind, String name, int lang) {
        if (lang == LANG_FR) {
            switch (kind) {
                case FOOD: return new String[] { name + " a faim", "Viens lui donner à manger." };
                case JOY: return new String[] { name + " s'ennuie", "Viens jouer un peu avec lui." };
                case ENERGY: return new String[] { name + " est épuisé", "Il aurait besoin de se reposer." };
                case HYGIENE: return new String[] { name + " a besoin d'un bain", "Un petit nettoyage s'impose." };
                default: return new String[] { name + " t'attend", "Ça fait un moment que tu n'es pas passé." };
            }
        }
        if (lang == LANG_ES) {
            switch (kind) {
                case FOOD: return new String[] { name + " tiene hambre", "Ven a darle de comer." };
                case JOY: return new String[] { name + " se aburre", "Ven a jugar un rato con él." };
                case ENERGY: return new String[] { name + " está agotado", "Necesita descansar." };
                case HYGIENE: return new String[] { name + " necesita un baño", "Toca limpiar un poco." };
                default: return new String[] { name + " te espera", "Hace rato que no pasas a verlo." };
            }
        }
        switch (kind) {
            case FOOD: return new String[] { name + " is hungry", "Come and feed it." };
            case JOY: return new String[] { name + " is bored", "Come and play for a bit." };
            case ENERGY: return new String[] { name + " is worn out", "It could use some rest." };
            case HYGIENE: return new String[] { name + " needs a bath", "Time for a clean-up." };
            default: return new String[] { name + " is waiting for you", "You haven't checked in for a while." };
        }
    }

    @Override
    @SuppressWarnings("deprecation")
    public void onReceive(Context ctx, Intent intent) {
        if (Build.VERSION.SDK_INT >= 33
                && ctx.checkSelfPermission(Manifest.permission.POST_NOTIFICATIONS) != PackageManager.PERMISSION_GRANTED) {
            return;
        }
        ensureChannel(ctx);
        String name = intent.getStringExtra(EXTRA_NAME);
        if (name == null || name.isEmpty()) name = "TamaPoke";
        String[] t = text(intent.getIntExtra(EXTRA_KIND, MISS), name, intent.getIntExtra(EXTRA_LANG, 1));

        Intent open = ctx.getPackageManager().getLaunchIntentForPackage(ctx.getPackageName());
        PendingIntent tap = PendingIntent.getActivity(ctx, 0, open, PendingIntent.FLAG_IMMUTABLE);

        Notification.Builder b = Build.VERSION.SDK_INT >= 26
                ? new Notification.Builder(ctx, CHANNEL_ID)
                : new Notification.Builder(ctx).setDefaults(Notification.DEFAULT_ALL);
        b.setSmallIcon(R.drawable.ic_notify)
                .setContentTitle(t[0])
                .setContentText(t[1])
                .setContentIntent(tap)
                .setAutoCancel(true);
        NotificationManager nm = (NotificationManager) ctx.getSystemService(Context.NOTIFICATION_SERVICE);
        if (nm != null) nm.notify(NOTIFICATION_ID, b.build());
    }
}
