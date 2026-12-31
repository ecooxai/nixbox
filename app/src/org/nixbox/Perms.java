package org.nixbox;
import android.app.*;
import android.content.*;
import android.media.projection.*;
import android.net.Uri;
import android.os.*;
import android.provider.Settings.Global;
import java.util.*;
import java.util.concurrent.*;

/** What Android lets NixBox do. Nothing is asked for before a Linux program needs it, and each can be turned off on the start page. */
final class Perms {
    static final class Item { final String id, name, why; final String[] android; Item(String id, String name, String why, String... android) { this.id = id; this.name = name; this.why = why; this.android = android; } }
    private static final String P = "android.permission.";
    static final Item[] ALL = {
        new Item("notifications", "Notifications", "Shows “Linux is running”, with the buttons Settings and Shut down. Without it Linux runs all the same, but can only be shut down from inside.", P + "POST_NOTIFICATIONS"),
        new Item("camera", "Camera", "Gives Linux programs the phone's cameras, for video calls and photos. A camera is on only while a program uses it.", P + "CAMERA"),
        new Item("mic", "Microphone", "Lets Linux programs record sound, for calls and voice input. The microphone is on only while a program records.", P + "RECORD_AUDIO"),
        new Item("location", "Location", "Answers the command “phone location” in Linux with the place of the phone. It is looked up only when that command runs.", P + "ACCESS_FINE_LOCATION", P + "ACCESS_COARSE_LOCATION"),
        new Item("screen", "Screen recording", "For the command “phone record” in Linux, which films the whole phone, other apps too. Android asks every time. Recording the Linux desktop alone needs no permission."),
        new Item("files", "Phone's files", "Shows the phone's own files in Linux, in the folder ~/Android. Linux programs can then read, change and delete them."),
        new Item("background", "Run in the background", "Lets Linux go on while another app is open or the screen is off. Otherwise Android may end it to save the battery."),
        new Item("children", "Child processes", "Every Linux program is a child process of this app, and Android ends some of them when all apps together have more than 32."),
        new Item("install", "Install updates", "Lets the app install its own updates after downloading them from GitHub. Android asks each time as well.") };
    static Item item(String id) { for (Item i : ALL) if (i.id.equals(id)) return i; throw new IllegalArgumentException(id); }

    /** Turned off on the start page. Taking a permission back in Android's own settings would end the app, and Linux with it; this does not. */
    static boolean off(Context c, String id) { return Settings.of(c).getBoolean("off-" + id, false); }
    static void off(Context c, String id, boolean off) { Settings.of(c).edit().putBoolean("off-" + id, off).apply(); if (!off) refused.remove(id); }
    /** What Android says. */
    static boolean granted(Context c, String id) {
        switch (id) {
            case "screen": return true;   // there is nothing to ask before the moment itself
            case "files": return Environment.isExternalStorageManager();
            case "background": return c.getSystemService(PowerManager.class).isIgnoringBatteryOptimizations(c.getPackageName());
            case "children": try { return "false".equals(Global.getString(c.getContentResolver(), "settings_enable_monitor_phantom_procs")); } catch (RuntimeException e) { return false; }
            case "install": return c.getPackageManager().canRequestPackageInstalls();
            default: for (String p : item(id).android) if (c.checkSelfPermission(p) == 0) return true; return false;   // of the two for the place, the rough one is enough
        }
    }
    static boolean on(Context c, String id) { return !off(c, id) && granted(c, id); }
    static String state(Context c, String id) { boolean on = on(c, id); return id.equals("children") ? on ? "Not restricted" : "Restricted" : id.equals("screen") && on ? "Asks each time" : on ? "Allowed" : off(c, id) ? "Off" : "Not allowed"; }

    // ---- Asking, at the moment a Linux program needs it ----
    private static final Set<String> refused = ConcurrentHashMap.newKeySet(); private static final Handler ui = new Handler(Looper.getMainLooper());
    private static final Map<String, CountDownLatch> waiting = new LinkedHashMap<>(); private static String now; private static Main front;   // these three belong to the main thread
    static Intent projection;   // Android's leave to record the screen, for one recording
    /** Waits for the user's answer, at most two minutes; not for the main thread. Asks only while the desktop is in front, and not again after a no: a program may try many times a second. */
    static boolean need(Context c, String id) {
        if (off(c, id)) return false; if (!id.equals("screen") && granted(c, id)) return true; if (refused.contains(id) && !id.equals("screen") && !id.equals("location")) return false;   // those two only a command asks for, each time on purpose
        CountDownLatch[] l = { null }; CountDownLatch in = new CountDownLatch(1); ui.post(() -> { l[0] = waiting.computeIfAbsent(id, k -> new CountDownLatch(1)); in.countDown(); next(); });
        try { in.await(); if (!l[0].await(2, TimeUnit.MINUTES)) ui.post(() -> { if (!id.equals(now)) waiting.remove(id); }); } catch (InterruptedException e) { return false; }
        return !off(c, id) && (id.equals("screen") ? projection != null : granted(c, id));
    }
    /** For what is only nice to have: one question, ever. */
    static void once(Context c, String id) { SharedPreferences s = Settings.of(c); if (on(c, id) || off(c, id) || s.getBoolean("asked-" + id, false)) return; need(c, id); if (refused.contains(id) || granted(c, id)) s.edit().putBoolean("asked-" + id, true).apply(); }
    static void front(Main m, boolean here) { if (here) { front = m; next(); } else if (front == m) front = null; }
    /** The activity was made anew, and an answer to the old one may never come. */
    static void fresh() { now = null; }
    private static void next() {
        if (front == null || now != null || waiting.isEmpty()) return; now = waiting.keySet().iterator().next(); Main m = front;
        if (now.equals("screen")) { projection = null; MediaProjectionManager p = m.getSystemService(MediaProjectionManager.class); m.startActivityForResult(Build.VERSION.SDK_INT < 34 ? p.createScreenCaptureIntent() : p.createScreenCaptureIntent(MediaProjectionConfig.createConfigForDefaultDisplay()), 2); }
        else if (now.equals("files")) { boolean[] yes = { false }; new AlertDialog.Builder(m, android.R.style.Theme_Material_Light_Dialog_Alert).setTitle("Show the phone's files in Linux?").setMessage("A Linux program opened ~/Android, the folder of the phone's own files. If you allow it, Linux programs can read, change and delete them.").setPositiveButton("Allow", (d, w) -> yes[0] = true).setNegativeButton("Not now", null)
            .setOnDismissListener(d -> { if (yes[0]) try { m.startActivityForResult(access(m, "files"), 2); return; } catch (ActivityNotFoundException e) { } answered(m); }).show(); }
        else m.requestPermissions(item(now).android, 1);
    }
    /** The answer is there, whatever it is. */
    static void answered(Context c) {
        String id = now; now = null; if (id == null) return; if (id.equals("screen") ? projection == null : !granted(c, id)) refused.add(id);
        Box b = Box.self; if (b != null && !id.equals("screen")) b.foreground(false); CountDownLatch l = waiting.remove(id); if (l != null) l.countDown(); next();
    }

    // ---- Android's own pages ----
    /** Where Android lets the user change it. */
    static Intent access(Context c, String id) {
        Uri me = Uri.parse("package:" + c.getPackageName());
        switch (id) {
            case "notifications": return new Intent(android.provider.Settings.ACTION_APP_NOTIFICATION_SETTINGS).putExtra(android.provider.Settings.EXTRA_APP_PACKAGE, c.getPackageName());
            case "files": return new Intent(android.provider.Settings.ACTION_MANAGE_APP_ALL_FILES_ACCESS_PERMISSION, me);
            case "background": return granted(c, id) ? new Intent(android.provider.Settings.ACTION_IGNORE_BATTERY_OPTIMIZATION_SETTINGS) : new Intent(android.provider.Settings.ACTION_REQUEST_IGNORE_BATTERY_OPTIMIZATIONS, me);
            case "children": return new Intent(developer(c) ? android.provider.Settings.ACTION_APPLICATION_DEVELOPMENT_SETTINGS : android.provider.Settings.ACTION_DEVICE_INFO_SETTINGS);
            case "install": return new Intent(android.provider.Settings.ACTION_MANAGE_UNKNOWN_APP_SOURCES, me);
            default: return new Intent(android.provider.Settings.ACTION_APPLICATION_DETAILS_SETTINGS, me);
        }
    }
    static boolean developer(Context c) { return Global.getInt(c.getContentResolver(), Global.DEVELOPMENT_SETTINGS_ENABLED, 0) == 1; }
    /** What the user has to do on that page, where it does not explain itself. */
    static String how(Context c, String id) {
        if (id.equals("children")) return Build.VERSION.SDK_INT < 34 ? "Android 13 has no switch for this. From a computer: adb shell settings put global settings_enable_monitor_phantom_procs false"
            : developer(c) ? "The switch is “Disable child process restrictions” in Android's Developer options: on means not restricted." : "The switch is in Android's Developer options, which are still hidden. In “About phone” tap “Build number” seven times, then come back here.";
        if (id.equals("background") && granted(c, id)) return "To limit it again, choose NixBox in Android's list."; return "";
    }
}
