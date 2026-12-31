package org.nixbox;
import android.app.*;
import android.content.*;
import android.content.pm.*;
import android.media.*;
import android.net.*;
import android.os.*;
import android.app.Service;
import java.lang.Process;
import android.system.Os;
import android.util.Log;
import java.io.*;
import java.net.InetAddress;
import java.nio.file.*;

/** Keeps the Linux system running: unpacks it once, starts it, and gives it the phone's sound, microphone and DNS. */
public class Box extends Service {
    static final String TAG = "nixbox";
    static volatile String status = ""; static volatile Runnable onStatus; static volatile Process linux; static volatile boolean trouble;   // something went wrong that is worth a report
    static String root(Context c) { return "/data/data/" + c.getPackageName() + "/r"; }
    static void say(String s) { status = s; Log.i(TAG, s); Runnable r = onStatus; if (r != null) new Handler(Looper.getMainLooper()).post(r); }
    private String lib(String n) { return getApplicationInfo().nativeLibraryDir + "/lib" + n + ".so"; }

    @Override public IBinder onBind(Intent i) { return null; }
    @Override public int onStartCommand(Intent i, int flags, int id) {
        if (i != null && "stop".equals(i.getAction())) { stop(); return START_NOT_STICKY; }
        NotificationManager nm = getSystemService(NotificationManager.class);
        nm.createNotificationChannel(new NotificationChannel("run", "Linux is running", NotificationManager.IMPORTANCE_LOW));
        PendingIntent open = PendingIntent.getActivity(this, 0, new Intent(this, Main.class), PendingIntent.FLAG_IMMUTABLE);
        PendingIntent set = PendingIntent.getActivity(this, 3, new Intent(this, Main.class).putExtra("settings", true), PendingIntent.FLAG_IMMUTABLE);
        PendingIntent end = PendingIntent.getService(this, 1, new Intent(this, Box.class).setAction("stop"), PendingIntent.FLAG_IMMUTABLE);
        Notification n = new Notification.Builder(this, "run").setSmallIcon(R.drawable.launch).setContentTitle("NixBox").setContentText("Linux is running").setContentIntent(open).setOngoing(true).addAction(new Notification.Action.Builder(null, "Settings", set).build()).addAction(new Notification.Action.Builder(null, "Shut down", end).build()).build();
        note = n; self = this; foreground(false);
        if (thread == null) { update = i != null && i.getBooleanExtra("update", false); trouble = false; thread = new Thread(this::run, "linux"); thread.start(); }
        return START_NOT_STICKY;
    }
    static volatile Box self; private Notification note;
    /** Android lets a program use the camera, the microphone and the place from behind another app only if its service says so, and it may say only what it is allowed. */
    synchronized void foreground(boolean screen) {
        int s = ServiceInfo.FOREGROUND_SERVICE_TYPE_SPECIAL_USE, type = s | (Perms.granted(this, "mic") ? ServiceInfo.FOREGROUND_SERVICE_TYPE_MICROPHONE : 0) | (Perms.granted(this, "camera") ? ServiceInfo.FOREGROUND_SERVICE_TYPE_CAMERA : 0) | (Perms.granted(this, "location") ? ServiceInfo.FOREGROUND_SERVICE_TYPE_LOCATION : 0);
        int film = screen ? ServiceInfo.FOREGROUND_SERVICE_TYPE_MEDIA_PROJECTION : 0; try { startForeground(1, note, type | film); } catch (RuntimeException e) { Log.w(TAG, "service", e); startForeground(1, note, s | film); }
    }
    private static Thread thread; private boolean update;
    /** Whether Linux is installed. */
    static boolean ready(Context c) { return new File(root(c), ".complete").exists() || new File(root(c) + ".old/.complete").exists(); }
    static String version(Context c) { String v = Phone.read(root(c) + "/usr/lib/nixbox/version"); return v.isEmpty() ? "before 0.2" : v; }
    private void stop() { Process p = linux; linux = null; if (p != null) p.destroy(); stopForeground(STOP_FOREGROUND_REMOVE); stopSelf(); new Handler(Looper.getMainLooper()).postDelayed(() -> { killAll(); android.os.Process.killProcess(android.os.Process.myPid()); }, 300); }
    /** Everything Linux started runs as this app; end all of it but ourselves, and look again: a program can start another one meanwhile. */
    private static void killAll() {
        int me = android.os.Process.myPid(); for (int i = 0; i < 40; i++) {
            File[] all = new File("/proc").listFiles(); if (all == null) return; int left = 0;
            for (File f : all) try { int pid = Integer.parseInt(f.getName()); if (pid != me && Os.stat(f.getPath()).st_uid == android.os.Process.myUid() && !Phone.read(f + "/stat").matches("(?s).*\\) [ZX] .*")) { left++; Os.kill(pid, 9); } } catch (Exception e) { }
            if (left == 0) return; SystemClock.sleep(25); }
        Log.w(TAG, "some programs of Linux do not end");
    }

    private void run() {
        try {
            String r = root(this); killAll();
            Swap.settle(new File(r)); if (update && new File(r, ".complete").exists()) replace(r); else if (!new File(r, ".complete").exists()) unpack(r);
            dns(r); zone(r); registerReceiver(new android.content.BroadcastReceiver() { @Override public void onReceive(Context c, android.content.Intent i) { zone(r); } }, new android.content.IntentFilter(android.content.Intent.ACTION_TIMEZONE_CHANGED)); say("Starting Linux");
            for (String d : new String[] { "run/nixbox", "var/log/nixbox" }) new File(r, d).mkdirs();
            for (String f : new String[] { "speaker", "mic-wanted", "phone-wanted" }) { File p = new File(r + "/run/nixbox/" + f); if (!p.exists()) Os.mkfifo(p.getPath(), 0600); }
            for (String f : new String[] { "video0", "video1" }) new File(r + "/dev/" + f).createNewFile();
            chip(r); Phone.batteryFiles(this, r); String gpu = Phone.gpu(this); if (gpu.equals("virgl")) virgl(r);
            if (!Native.listen(r + "/run/nixbox/display")) throw new IOException("cannot listen for the desktop");
            Clip.start(getApplicationContext(), r);
            new Thread(() -> speaker(r), "speaker").start(); new Thread(() -> mic(r), "mic").start(); new Thread(() -> { for (;;) { SystemClock.sleep(10000); Phone.batteryFiles(this, r); } }, "battery").start(); new Thread(new Cameras(this, r), "cameras").start(); new Thread(new Wanted(this, r), "phone").start();
            ProcessBuilder b = new ProcessBuilder(lib("nixbox"), r, "0", "/", "/usr/lib/nixbox/init"); b.redirectErrorStream(true); b.environment().clear();
            b.environment().put("NIXBOX_DPI", "" + Settings.dpi(this)); b.environment().put("NIXBOX_GPU", gpu); if (new File(r, "debug").exists()) b.environment().put("NIXBOX_DEBUG", "1");
            Process p = b.start(); linux = p; say("Starting the desktop"); long before = Native.frames(); new Thread(() -> { if (picture(p, before)) Perms.once(this, "notifications"); }, "picture").start();
            try (BufferedReader in = new BufferedReader(new InputStreamReader(p.getInputStream()))) { for (String l; (l = in.readLine()) != null;) Log.i(TAG, l); }
            int code = p.waitFor(); if (linux == p) { trouble = true; say(ended(code)); }
        } catch (Exception e) { Log.e(TAG, "start", e); trouble = true; say("Could not start: " + e.getMessage()); }
        thread = null;
    }
    /** Until the first picture of the desktop there is something to read, and later the reason why none came. */
    private static boolean picture(Process p, long before) {
        for (int i = 0; linux == p && p.isAlive(); i++) {
            if (Native.frames() > before) { trouble = false; say(""); return true; }
            if (i == 240) { trouble = true; say("Linux runs, but its desktop has shown nothing for a minute.\n\nA slow phone may need longer the first time. If nothing comes, please send a report: it says what is missing." + old()); }
            SystemClock.sleep(250); }
        return false;
    }
    /** systemd needs process handles, which kernels before 5.4 have only in part. The core fills in the rest where there is pidfd_open: 4.9 of a Mi 8 works. */
    private static String old() {
        String k = "" + System.getProperty("os.version"); java.util.regex.Matcher m = java.util.regex.Pattern.compile("(\\d+)\\.(\\d+).*").matcher(k); if (!m.matches()) return ""; int a = Integer.parseInt(m.group(1)), b = Integer.parseInt(m.group(2));
        return a > 5 || a == 5 && b >= 4 ? "" : "\n\nThe kernel of this phone, " + m.group(1) + "." + m.group(2) + ", is older than 5.4 and may lack something that Linux needs.";
    }
    private static String ended(int code) {
        return "Linux ended with code " + code + (code != 137 ? "" : ".\n\nThat is Android or the phone's maker ending its programs. What helps: under Permissions, “Run in the background” and “Child processes”. Then start NixBox again.") + old();
    }
    /** The names of the chip and of the phone, where Linux programs look for them; Android hides the real files. */
    private static void chip(String r) throws IOException {
        String[][] all = { { "sys/devices/soc0/family", Phone.maker() }, { "sys/devices/soc0/machine", android.os.Build.SOC_MODEL }, { "proc/device-tree/model", android.os.Build.MANUFACTURER + " " + android.os.Build.MODEL } };
        for (String[] f : all) if (!f[1].equals(android.os.Build.UNKNOWN)) { File p = new File(r + "/usr/lib/nixbox/" + f[0]); p.getParentFile().mkdirs(); Files.write(p.toPath(), (f[1] + "\n").getBytes()); }
    }
    private void unpack(String r) throws Exception { unpack(r, false); }
    private void unpack(String r, boolean keep) throws Exception {
        say("Unpacking Linux"); File f = new File(getFilesDir(), "rootfs.tar.zst"); if (!f.canRead()) f = new File(getExternalFilesDir(null), "rootfs.tar.zst"); long total; InputStream in;
        if (f.canRead()) { in = new FileInputStream(f); total = f.length(); }
        else { InputStream a; long n0; try { android.content.res.AssetFileDescriptor d = getAssets().openFd("rootfs.tar.zst"); n0 = d.getLength(); a = d.createInputStream(); } catch (FileNotFoundException e) { f = download(); n0 = f.length(); a = new FileInputStream(f); } total = n0; in = a; }
        new File(r).mkdirs(); Process p = new ProcessBuilder(lib("unpack"), "-", r).redirectErrorStream(true).start(); byte[] buf = new byte[1 << 20]; long done = 0; int n, last = -1;
        try (OutputStream out = p.getOutputStream()) { while ((n = in.read(buf)) > 0) { out.write(buf, 0, n); done += n; int c = (int) (done * 100 / total); if (c != last) say("Unpacking Linux: " + (last = c) + "%"); } } catch (IOException e) { Log.e(TAG, "unpack", e); }
        in.close(); String err = new String(p.getInputStream().readAllBytes()); int code = p.waitFor(); if (code != 0) throw new IOException("unpacking Linux failed with code " + code + (err.isBlank() ? "" : "\n" + err.trim()));
        new File(getFilesDir(), "rootfs.tar.zst").delete(); if (!keep) new File(r, ".complete").createNewFile();
    }
    /** The latest Linux from GitHub, into the app's own files. */
    private File download() throws IOException {
        say("Looking for Linux on GitHub"); Release l = Release.latest(this, "rootfs"); long free = getFilesDir().getUsableSpace(); if (free < l.size * 5 + 900_000_000L) throw new IOException("Linux needs " + (l.size * 5 / 1000_000 + 900) + " MB of free storage, and " + free / 1000_000 + " MB are free");
        File f = new File(getFilesDir(), "rootfs.tar.zst"); l.get(f, p -> say("Downloading Linux: " + p + "% of " + Math.round(l.size / 1e6) + " MB")); return f;
    }
    private void replace(String r) throws Exception {
        File old = new File(r + ".old"); download(); Swap.move(new File(r), old, "cannot put the old system aside");
        try {
            unpack(r, true); say("Keeping your files"); for (String s : new String[] { "etc/passwd", "etc/shadow", "etc/group", "etc/gshadow", "etc/hostname", "etc/machine-id", "etc/localtime" }) copy(old, r, s);
            String[] keys = new File(old, "etc/ssh").list((d, n) -> n.startsWith("ssh_host_")); if (keys != null) for (String s : keys) copy(old, r, "etc/ssh/" + s);
            killAll(); Swap.home(old, new File(r), m -> Log.w(TAG, m)); new File(r, ".complete").createNewFile();
        } catch (Exception e) { Log.e(TAG, "replace", e); killAll(); Swap.settle(new File(r)); throw e; }
        Swap.settle(new File(r));
    }
    private static void copy(File from, String to, String name) throws IOException { Path a = new File(from, name).toPath(), b = Paths.get(to, name); if (Files.exists(a, LinkOption.NOFOLLOW_LINKS)) Files.copy(a, b, StandardCopyOption.REPLACE_EXISTING, StandardCopyOption.COPY_ATTRIBUTES, LinkOption.NOFOLLOW_LINKS); }
    /** Android's OpenGL for Linux, on phones whose GPU Linux cannot drive itself. */
    private void virgl(String r) { new Thread(() -> { try { for (int i = 0; i < 5; i++) { File s = new File(r + "/run/nixbox/gpu"); s.delete(); Process p = new ProcessBuilder(lib("virgl"), s.getPath()).redirectErrorStream(true).start();
        try (BufferedReader in = new BufferedReader(new InputStreamReader(p.getInputStream()))) { for (String l; (l = in.readLine()) != null;) Log.i(TAG, "gpu: " + l); } Log.w(TAG, "the GPU program ended with " + p.waitFor()); SystemClock.sleep(1000); } } catch (IOException | InterruptedException e) { Log.w(TAG, "gpu", e); } }, "gpu").start(); }
    /** Linux is in the phone's time zone, until someone chooses another one in Linux: the last one from here is remembered. Without it all is UTC, web sites see that, and some do not trust it. */
    private void zone(String r) {
        try {
            String now = "../usr/share/zoneinfo/" + java.util.TimeZone.getDefault().getID(); Path link = Paths.get(r, "etc/localtime"), last = getFilesDir().toPath().resolve("zone"); if (!Files.exists(Paths.get(r, "etc", now))) return;
            if (Files.exists(link, LinkOption.NOFOLLOW_LINKS)) { String is = Files.isSymbolicLink(link) ? Files.readSymbolicLink(link).toString() : ""; if (!is.equals(now) && !(Files.exists(last) && is.equals(new String(Files.readAllBytes(last))))) return; Files.delete(link); }
            Files.createSymbolicLink(link, Paths.get(now)); Files.write(last, now.getBytes());
        } catch (IOException e) { Log.w(TAG, "zone", e); }
    }
    private void dns(String r) {
        ConnectivityManager cm = getSystemService(ConnectivityManager.class);
        cm.registerDefaultNetworkCallback(new ConnectivityManager.NetworkCallback() { @Override public void onLinkPropertiesChanged(Network n, LinkProperties p) {
            StringBuilder s = new StringBuilder(); for (InetAddress a : p.getDnsServers()) if (!a.isLinkLocalAddress()) s.append("nameserver ").append(a.getHostAddress()).append('\n');
            if (s.length() == 0) s.append("nameserver 1.1.1.1\n"); try { Files.write(Paths.get(r, "etc/resolv.conf"), s.toString().getBytes()); } catch (IOException e) { Log.w(TAG, "dns", e); } } });
    }
    /** A pipe holds 64 KB, a third of a second of sound, which would all be delay: 8 KB is 43 ms. */
    private static void small(FileDescriptor f) { try { Os.fcntlInt(f, 1031 /* F_SETPIPE_SZ */, 8192); } catch (Exception e) { Log.w(TAG, "pipe", e); } }
    private void speaker(String r) {
        int rate = 48000, min = AudioTrack.getMinBufferSize(rate, AudioFormat.CHANNEL_OUT_STEREO, AudioFormat.ENCODING_PCM_16BIT);
        AudioTrack t = new AudioTrack.Builder().setAudioAttributes(new AudioAttributes.Builder().setUsage(AudioAttributes.USAGE_MEDIA).build()).setAudioFormat(new AudioFormat.Builder().setSampleRate(rate).setChannelMask(AudioFormat.CHANNEL_OUT_STEREO).setEncoding(AudioFormat.ENCODING_PCM_16BIT).build()).setBufferSizeInBytes(min * 2).setPerformanceMode(AudioTrack.PERFORMANCE_MODE_LOW_LATENCY).build();
        byte[] b = new byte[3840]; long quiet = 0; boolean playing = false; android.os.Process.setThreadPriority(android.os.Process.THREAD_PRIORITY_AUDIO);
        // read-write, so that the pipe never ends when PulseAudio restarts
        try (RandomAccessFile f = new RandomAccessFile(r + "/run/nixbox/speaker", "rw")) { small(f.getFD()); for (;;) {
            f.readFully(b); boolean silent = true; for (byte x : b) if (x != 0) { silent = false; break; }
            quiet = silent ? quiet + b.length : 0; if (quiet > rate * 4 * 2L) { if (playing) { t.pause(); t.flush(); playing = false; } continue; }
            if (!playing) { t.play(); playing = true; } t.write(b, 0, b.length); } } catch (IOException e) { Log.w(TAG, "speaker", e); }
    }
    private volatile boolean micOn;
    /** The microphone is on only while a Linux program records. */
    private void mic(String r) {
        try (RandomAccessFile f = new RandomAccessFile(r + "/run/nixbox/mic-wanted", "rw")) { for (int c; (c = f.read()) >= 0;) {
            if (c == '0') micOn = false; else if (c == '1' && !micOn) { micOn = true; new Thread(() -> record(r), "record").start(); } } } catch (IOException e) { Log.w(TAG, "mic", e); }
    }
    @android.annotation.SuppressLint("MissingPermission") private void record(String r) {
        int rate = 48000, size = AudioRecord.getMinBufferSize(rate, AudioFormat.CHANNEL_IN_MONO, AudioFormat.ENCODING_PCM_16BIT) * 2; byte[] b = new byte[1920]; AudioRecord a = null; if (!Perms.need(this, "mic")) { micOn = false; return; }
        try (FileOutputStream f = new FileOutputStream(r + "/run/nixbox/mic")) { small(f.getFD()); a = new AudioRecord(MediaRecorder.AudioSource.MIC, rate, AudioFormat.CHANNEL_IN_MONO, AudioFormat.ENCODING_PCM_16BIT, size); a.startRecording(); while (micOn && !Perms.off(this, "mic")) { int n = a.read(b, 0, b.length); if (n > 0) f.write(b, 0, n); } } catch (Exception e) { Log.w(TAG, "record", e); } finally { if (a != null) a.release(); micOn = false; }
    }
}
