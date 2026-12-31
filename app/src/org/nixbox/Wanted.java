package org.nixbox;
import android.content.Context;
import android.hardware.display.*;
import android.location.*;
import android.media.MediaRecorder;
import android.media.projection.*;
import android.os.*;
import android.util.*;
import java.io.*;
import java.nio.file.*;
import java.util.List;
import java.util.concurrent.*;

/** What Linux asks of the phone, a line each in /run/nixbox/phone-wanted: "files" from the core, "location", "record" and "stop" from the command phone, with the number that names its answer. */
final class Wanted implements Runnable {
    private final Box c; private final String run; private volatile String stop = "";
    Wanted(Box c, String root) { this.c = c; run = root + "/run/nixbox/"; }
    @Override public void run() {
        try (RandomAccessFile f = new RandomAccessFile(run + "phone-wanted", "rw")) { for (String l; (l = f.readLine()) != null;) {
            String[] w = l.split(" "); if (w[0].equals("files")) { if (!asking) { asking = true; job(() -> { Perms.once(c, "files"); asking = false; }); } continue; }
            if (w.length != 2 || !w[1].matches("\\d{1,10}")) continue; String id = w[1];
            if (w[0].equals("location")) job(() -> place(id)); else if (w[0].equals("record")) job(() -> record(id)); else if (w[0].equals("stop")) stop = id; } } catch (IOException e) { Log.w(Box.TAG, "phone", e); }
    }
    private volatile boolean asking, recording;
    private static void job(Runnable r) { new Thread(r, "wanted").start(); }
    /** The answer appears all at once. The first word says how it went. */
    private void answer(String id, String s) { try { Path t = Paths.get(run + "phone." + id + ".part"); Files.write(t, (s + "\n").getBytes()); Files.move(t, Paths.get(run + "phone." + id), StandardCopyOption.ATOMIC_MOVE); } catch (IOException e) { Log.w(Box.TAG, "phone", e); } }
    private static String no(String what) { return "no " + what + " is not allowed. Change it on NixBox's start page, under Permissions."; }

    @android.annotation.SuppressLint("MissingPermission") private void place(String id) {
        if (!Perms.need(c, "location")) { answer(id, no("Location")); return; }
        try {
            LocationManager m = c.getSystemService(LocationManager.class); if (!m.isLocationEnabled()) { answer(id, "no Location is turned off on the phone."); return; }
            Location best = null; List<String> on = m.getProviders(true);
            for (String p : new String[] { LocationManager.FUSED_PROVIDER, LocationManager.NETWORK_PROVIDER, LocationManager.GPS_PROVIDER }) { if (!on.contains(p)) continue;
                CompletableFuture<Location> f = new CompletableFuture<>(); CancellationSignal s = new CancellationSignal(); m.getCurrentLocation(p, s, Runnable::run, f::complete); try { best = f.get(20, TimeUnit.SECONDS); } catch (TimeoutException e) { s.cancel(); } if (best != null) break; }
            answer(id, best == null ? "no The phone does not know where it is." : String.format(java.util.Locale.ROOT, "ok %.6f %.6f %.0f", best.getLatitude(), best.getLongitude(), best.getAccuracy()));
        } catch (Exception e) { Log.w(Box.TAG, "location", e); answer(id, "no " + e.getMessage()); }
    }

    /** The whole screen into a film, until Linux, the user or Android ends it. */
    private void record(String id) {
        synchronized (this) { if (recording) { answer(id, "no The screen is being recorded already."); return; } recording = true; }
        MediaProjection p = null; VirtualDisplay v = null; MediaRecorder r = null; boolean started = false; String end = "ok"; CountDownLatch over = new CountDownLatch(1);
        try {
            if (!Perms.need(c, "screen")) { answer(id, no("Screen recording")); return; }
            c.foreground(true); p = c.getSystemService(MediaProjectionManager.class).getMediaProjection(-1, Perms.projection); Perms.projection = null;
            p.registerCallback(new MediaProjection.Callback() { @Override public void onStop() { over.countDown(); } }, new Handler(Looper.getMainLooper()));
            DisplayMetrics d = new DisplayMetrics(); c.getSystemService(DisplayManager.class).getDisplay(0).getRealMetrics(d); int w = d.widthPixels & ~15, h = d.heightPixels & ~15; File f = new File(run + "phone." + id + ".mp4");
            r = new MediaRecorder(c); r.setVideoSource(MediaRecorder.VideoSource.SURFACE); r.setOutputFormat(MediaRecorder.OutputFormat.MPEG_4); r.setVideoEncoder(MediaRecorder.VideoEncoder.H264); r.setVideoSize(w, h); r.setVideoFrameRate(30); r.setVideoEncodingBitRate(Math.max(4_000_000, w * h * 4)); r.setOutputFile(f); r.prepare();
            v = p.createVirtualDisplay("nixbox", w, h, d.densityDpi, DisplayManager.VIRTUAL_DISPLAY_FLAG_AUTO_MIRROR, r.getSurface(), null, null); r.start(); started = true; answer(id, "ok");
            while (!over.await(200, TimeUnit.MILLISECONDS)) if (stop.equals(id) || Perms.off(c, "screen")) break;
        } catch (Exception e) { Log.w(Box.TAG, "record", e); end = "no " + e.getMessage(); if (!started) answer(id, end); }
        finally {
            if (r != null) { if (started) try { r.stop(); } catch (RuntimeException e) { end = "no The film is empty."; } r.release(); } if (v != null) v.release(); if (p != null) { p.stop(); c.foreground(false); }
            recording = false; if (started) answer(id + ".end", end);
        }
    }
}
