package org.nixbox;
import android.app.*;
import android.content.*;
import android.content.pm.*;
import android.content.res.ColorStateList;
import android.graphics.*;
import android.graphics.drawable.*;
import android.net.ConnectivityManager;
import android.os.*;
import android.view.*;
import android.widget.*;
import java.io.*;
import java.util.*;

/** The first page: the phone, its processor and GPU, and the way into Linux, which opens by itself after six seconds. */
public class Start extends Activity {
    static final int BACK = 0xfffbfaf6; private static final int LINE = 0xffe3e6e4, SOFT = 0xffedf3f1, INK = 0xff24384c, DIM = 0xff66788a, MINT = 0xff12756c, WHITE = 0xffffffff;
    private final Handler ui = new Handler(Looper.getMainLooper()); private int left = 6; private boolean waiting = true, seen;
    private TextView go, note, cpu, gpu, gpuName, memory, battery, news; private ProgressBar cpuBar, batteryBar; private ScrollView scroll; private LinearLayout advanced, perms, drivers, offer; private TextView permsTitle; private String open = ""; private boolean checking; private volatile String use = ""; private final Runnable again = () -> new Thread(this::use, "gpu").start(); private volatile boolean busy;

    @Override protected void onCreate(Bundle b) {
        super.onCreate(b); boolean stay = getIntent().getBooleanExtra("stay", false); if (Box.linux != null && !stay) { enter(false); return; }
        if (stay) waiting = false; getWindow().setDecorFitsSystemWindows(false); getWindow().setStatusBarColor(0); getWindow().setNavigationBarColor(BACK); setContentView(page()); int light = WindowInsetsController.APPEARANCE_LIGHT_STATUS_BARS | WindowInsetsController.APPEARANCE_LIGHT_NAVIGATION_BARS; getWindow().getInsetsController().setSystemBarsAppearance(light, light); if (installed(getIntent())) waiting = false;
        if (!Box.ready(this) && getSystemService(ConnectivityManager.class).isActiveNetworkMetered()) waiting = false;   // 200 MB of somebody's mobile data: ask
        label(); if (b == null && !stay && Box.ready(this)) first();
    }
    @Override protected void onNewIntent(Intent i) { super.onNewIntent(i); setIntent(i); installed(i); }
    @Override protected void onStart() { super.onStart(); seen = true; ui.post(tick); new Thread(this::watch, "status").start(); }
    @Override protected void onResume() { super.onResume(); if (perms != null) perms(); }
    @Override protected void onStop() { seen = false; ui.removeCallbacks(tick); super.onStop(); }
    @Override public void onUserInteraction() { if (waiting && go != null) { waiting = false; label(); } }

    private final Runnable tick = new Runnable() { @Override public void run() { if (!waiting || !seen) return; label(); if (left-- <= 0) { waiting = false; enter(false); } else ui.postDelayed(this, 1000); } };
    private void label() {
        boolean there = Box.ready(this); go.setText("Linux desktop" + (waiting ? "  " + left : "")); go.setContentDescription(there ? "Launch the Linux desktop" : "Install and launch the Linux desktop");
        note.setText(!there ? "The first start downloads Linux from GitHub, about " + (Settings.edition(this).equals("full") ? "210" : "160") + " MB." : waiting ? checking ? "Looking for updates…" : "Opens by itself. Touch anything to stay." : ""); note.setVisibility(note.getText().length() == 0 ? View.GONE : View.VISIBLE);
    }
    private void enter(boolean update) { startActivity(new Intent(this, Main.class).putExtra("update", update)); finish(); overridePendingTransition(android.R.anim.fade_in, android.R.anim.fade_out); }

    // ---- Live numbers ----
    private void use() { String how = Phone.gpu(this); use = "Driver for Linux: " + (how.equals("cpu") ? "none, the CPU draws" : Phone.driverName(how) + (how.equals("kgsl") ? ", Vulkan and OpenGL" : ", OpenGL")); }
    private void watch() {
        use(); String name = Phone.gpuName(this), best = Phone.best(this); boolean kgsl = Phone.has(this, "kgsl"), virgl = Phone.has(this, "virgl"); ui.post(() -> drivers(best, kgsl, virgl));
        while (seen) {
            int load = Phone.load(), hot = Phone.heat("cpu", "mtktscpu", "tscpu", "big", "little"), ghot = Phone.heat("gpu", "mtktsgpu", "g3d"); long mhz = Phone.clock(); String mem = Phone.memory(this); Intent b = Phone.battery(this);
            ui.post(() -> {
                cpu.setText((load < 0 ? "…" : load + "% busy") + (mhz > 0 ? "  ·  " + mhz + " MHz" : "") + (hot > 0 ? "  ·  " + hot + " °C" : "")); cpuBar.setProgress(Math.max(load, 0), true);
                gpuName.setText(name); gpu.setText(use + (ghot > 0 ? "  ·  " + ghot + " °C" : "")); memory.setText(mem);
                if (b != null) { battery.setText(Phone.percent(b) + "%  ·  " + Phone.state(b).toLowerCase(Locale.ROOT) + "  ·  " + b.getIntExtra(BatteryManager.EXTRA_TEMPERATURE, 0) / 10 + " °C"); batteryBar.setProgress(Phone.percent(b)); }
            });
            SystemClock.sleep(1000);
        }
    }

    // ---- The page ----
    private int dp(float v) { return Math.round(v * getResources().getDisplayMetrics().density); }
    private GradientDrawable box(int color, float r) { GradientDrawable d = new GradientDrawable(); d.setColor(color); d.setCornerRadius(dp(r)); return d; }
    private TextView text(String s, float size, int color, boolean bold) { TextView t = new TextView(this); t.setText(s); t.setTextSize(size); t.setTextColor(color); if (bold) t.setTypeface(Typeface.create("sans-serif-medium", Typeface.NORMAL)); return t; }
    private LinearLayout column() { LinearLayout l = new LinearLayout(this); l.setOrientation(LinearLayout.VERTICAL); return l; }
    private static LinearLayout.LayoutParams wide(int top) { LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(-1, -2); p.topMargin = top; return p; }
    private ProgressBar bar() { ProgressBar p = new ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal); p.setMax(100); p.setProgressTintList(ColorStateList.valueOf(MINT)); p.setProgressBackgroundTintList(ColorStateList.valueOf(0xff9fb0b8)); return p; }
    private TextView button(String s) { TextView b = text(s, 14, INK, true); b.setGravity(Gravity.CENTER); b.setMinHeight(dp(48)); b.setPadding(dp(10), dp(8), dp(10), dp(8)); b.setBackground(box(SOFT, 14)); b.setClickable(true); b.setFocusable(true); return b; }
    private LinearLayout row(View... v) { LinearLayout r = new LinearLayout(this); for (int i = 0; i < v.length; i++) { LinearLayout.LayoutParams p = new LinearLayout.LayoutParams(0, -1, 1); if (i > 0) p.leftMargin = dp(8); r.addView(v[i], p); } return r; }
    /** One fact: its name on the left, what it is on the right, a thin line below. */
    private void fact(LinearLayout in, String name, View... what) {
        LinearLayout r = new LinearLayout(this), c = column(); r.setPadding(0, dp(12), 0, dp(12)); r.addView(text(name, 13, DIM, false), new LinearLayout.LayoutParams(dp(92), -2)); for (View v : what) c.addView(v, wide(0)); r.addView(c, new LinearLayout.LayoutParams(0, -2, 1)); in.addView(r); rule(in);
    }
    private void rule(LinearLayout in) { View v = new View(this); v.setBackgroundColor(LINE); in.addView(v, new LinearLayout.LayoutParams(-1, dp(1))); }
    /** Always in the top right corner, over the page. */
    private TextView launch() {
        TextView b = text("", 15, WHITE, true); b.setGravity(Gravity.CENTER); b.setMinHeight(dp(48)); b.setPadding(dp(16), 0, dp(20), 0); b.setBackground(new RippleDrawable(ColorStateList.valueOf(0x40ffffff), box(MINT, 24), null)); b.setElevation(dp(3)); b.setFontFeatureSettings("tnum");
        Drawable i = getDrawable(R.drawable.launch); i.setBounds(0, 0, dp(20), dp(20)); b.setCompoundDrawablesRelative(i, null, null, null); b.setCompoundDrawablePadding(dp(9)); b.setOnClickListener(v -> enter(false)); return b;
    }
    private View page() {
        String version = ""; try { version = getPackageManager().getPackageInfo(getPackageName(), 0).versionName; } catch (PackageManager.NameNotFoundException e) { }
        android.util.DisplayMetrics d = getResources().getDisplayMetrics(); LinearLayout all = column(), p = column(); all.addView(new Scene(this), new LinearLayout.LayoutParams(-1, Math.min(dp(290), Math.round(d.heightPixels * .42f)))); p.setPadding(dp(24), dp(6), dp(24), dp(28));
        p.addView(text("NixBox", 30, INK, true)); note = text("", 14, DIM, false); p.addView(note, wide(dp(2)));
        offer = column(); offer.setBackground(box(0xffe6f4ef, 18)); offer.setPadding(dp(16), dp(14), dp(16), dp(16)); offer.setVisibility(View.GONE); p.addView(offer, wide(dp(14)));
        LinearLayout f = column(); fact(f, "Phone", text(Phone.model(), 16, INK, true), text("Android " + Build.VERSION.RELEASE + "  ·  " + Phone.chip(), 13, DIM, false));
        fact(f, "Processor", text(Phone.cores(), 16, INK, true), cpu = text("…", 13, DIM, false), cpuBar = bar()); fact(f, "GPU", gpuName = text("…", 16, INK, true), gpu = text("…", 13, DIM, false));
        fact(f, "Memory", memory = text("…", 14, INK, false)); fact(f, "Battery", battery = text("…", 14, INK, false), batteryBar = bar()); p.addView(f, wide(dp(12)));
        permsTitle = text("", 15, INK, true); permsTitle.setGravity(Gravity.CENTER_VERTICAL); permsTitle.setMinHeight(dp(56)); perms = column(); perms.setVisibility(getIntent().getBooleanExtra("permissions", false) ? View.VISIBLE : View.GONE); permsTitle.setOnClickListener(v -> { perms.setVisibility(perms.getVisibility() == View.VISIBLE ? View.GONE : View.VISIBLE); perms(); toPerms(); }); p.addView(permsTitle, wide(0)); p.addView(perms); rule(p); if (perms.getVisibility() == View.VISIBLE) toPerms();
        TextView more = text("Advanced  ＋", 15, INK, true); more.setGravity(Gravity.CENTER_VERTICAL); more.setMinHeight(dp(56)); more.setContentDescription("Advanced, closed"); more.setOnClickListener(v -> { boolean open = advanced.getVisibility() != View.VISIBLE; advanced.setVisibility(open ? View.VISIBLE : View.GONE); more.setText(open ? "Advanced  －" : "Advanced  ＋"); more.setContentDescription(open ? "Advanced, open" : "Advanced, closed"); if (open) scroll.post(() -> scroll.smoothScrollTo(0, all.getHeight() - advanced.getHeight() - dp(140))); }); p.addView(more, wide(0));
        advanced = settings(); advanced.setVisibility(View.GONE); p.addView(advanced); p.addView(text("App " + version, 12, DIM, false), wide(dp(14)));
        FrameLayout mid = new FrameLayout(this); mid.addView(p, new FrameLayout.LayoutParams(Math.min(dp(600), d.widthPixels), -2, Gravity.CENTER_HORIZONTAL)); all.addView(mid);
        scroll = new ScrollView(this); scroll.setFillViewport(true); scroll.setVerticalScrollBarEnabled(false); scroll.addView(all); FrameLayout top = new FrameLayout(this); top.setBackgroundColor(BACK); top.addView(scroll); go = launch(); FrameLayout.LayoutParams at = new FrameLayout.LayoutParams(-2, -2, Gravity.TOP | Gravity.END); top.addView(go, at);
        top.setOnApplyWindowInsetsListener((v, i) -> { Insets x = i.getInsets(WindowInsets.Type.systemBars() | WindowInsets.Type.displayCutout()); at.setMargins(0, x.top + dp(10), x.right + dp(16), 0); go.setLayoutParams(at); mid.setPadding(x.left, 0, x.right, x.bottom); return i; }); return top;
    }
    // ---- Permissions ----
    private void toPerms() { if (perms.getVisibility() == View.VISIBLE) permsTitle.post(() -> { Rect r = new Rect(); permsTitle.getDrawingRect(r); scroll.offsetDescendantRectToMyCoords(permsTitle, r); scroll.smoothScrollTo(0, r.top - dp(72)); }); }
    /** Each with its state on the right; touched, it says why and offers to change it. */
    private void perms() {
        int on = 0; for (Perms.Item i : Perms.ALL) if (Perms.on(this, i.id)) on++; boolean there = perms.getVisibility() == View.VISIBLE; permsTitle.setText("Permissions  " + (there ? "－" : "＋")); permsTitle.setContentDescription("Permissions, " + on + " of " + Perms.ALL.length + " allowed, " + (there ? "open" : "closed"));
        perms.removeAllViews(); if (there) for (Perms.Item i : Perms.ALL) {
            boolean ok = Perms.on(this, i.id), mine = i.id.equals(open); LinearLayout r = new LinearLayout(this); r.setGravity(Gravity.CENTER_VERTICAL); r.setMinimumHeight(dp(48)); TextView s = text(Perms.state(this, i.id), 13, ok ? MINT : DIM, true);
            r.addView(text(i.name, 14, INK, false), new LinearLayout.LayoutParams(0, -2, 1)); r.addView(s); r.setContentDescription(i.name + ", " + s.getText()); r.setOnClickListener(v -> { open = mine ? "" : i.id; perms(); }); rule(perms); perms.addView(r); if (!mine) continue;
            String how = Perms.how(this, i.id); perms.addView(text(i.why + (how.isEmpty() ? "" : "\n\n" + how), 13, DIM, false)); boolean child = i.id.equals("children"), own = i.android.length > 0 && !i.id.equals("notifications") || i.id.equals("screen");
            TextView b = button(child ? Perms.developer(this) ? "Open Developer options" : "Open About phone" : ok ? "Disable" : "Allow"); if (!ok) { b.setTextColor(WHITE); b.setBackground(box(MINT, 14)); } b.setOnClickListener(v -> change(i, ok, own));
            if (child && Build.VERSION.SDK_INT < 34) { rule(perms); continue; } LinearLayout line; if (own && !i.id.equals("screen") && Perms.granted(this, i.id)) { TextView a = button("Android's settings"); a.setOnClickListener(v -> ask("Open Android's settings?", "Taking a permission back there ends NixBox, and Linux with it. Disable here does not.", "Open", () -> go(Perms.access(this, i.id)))); line = row(b, a); } else line = row(b);
            LinearLayout.LayoutParams w = wide(dp(10)); w.bottomMargin = dp(14); perms.addView(line, w);
        }
    }
    /** own: NixBox has a switch itself, so that disabling works at once and Linux goes on. */
    private void change(Perms.Item i, boolean on, boolean own) {
        if (own && on) { Perms.off(this, i.id, true); perms(); return; } Perms.off(this, i.id, false);
        if (i.android.length > 0 && !Perms.granted(this, i.id)) requestPermissions(i.android, Arrays.asList(Perms.ALL).indexOf(i)); else if (!own) go(Perms.access(this, i.id)); perms();
    }
    private void go(Intent i) { try { startActivity(i); } catch (ActivityNotFoundException | SecurityException e) { try { startActivity(Perms.access(this, "")); } catch (ActivityNotFoundException x) { } } }
    /** After two refusals Android no longer asks; then its own page is the only way. */
    @Override public void onRequestPermissionsResult(int n, String[] p, int[] r) { if (p.length == 0) return; Perms.Item i = Perms.ALL[n]; if (Perms.granted(this, i.id)) { if (Box.self != null) Box.self.foreground(false); } else if (!shouldShowRequestPermissionRationale(p[0])) go(Perms.access(this, i.id)); perms(); }
    /** Buttons of which one is on. */
    private void choice(LinearLayout in, String title, String key, Object[] values, String[] names, Object def) {
        in.addView(text(title, 14, INK, true), wide(dp(14))); TextView[] all = new TextView[names.length]; Object now = Settings.of(this).getAll().get(key); if (now == null) now = def;
        for (int i = 0; i < names.length; i++) { int k = i; all[i] = button(names[i]); all[i].setTextSize(13); all[i].setOnClickListener(v -> {
            SharedPreferences.Editor e = Settings.of(this).edit(); if (values[k] instanceof Integer) e.putInt(key, (Integer) values[k]); else e.putString(key, (String) values[k]); e.apply(); mark(all, k); if (key.equals("edition") && Box.ready(this)) news.setText("Check Linux below downloads this one. Your home folder stays."); else if (Box.linux != null) news.setText(LATER); label(); }); }
        for (int i = 0; i < names.length; i++) if (values[i].equals(now)) mark(all, i);
        in.addView(row(all), wide(dp(6)));
    }
    /** The GPU drivers, one below the other, with what each is good for. */
    private void drivers(String best, boolean kgsl, boolean virgl) {
        String[] key = { "auto", "kgsl", "virgl", "cpu" }, name = { "Automatic  ·  " + Phone.driverName(best) + " on this phone", "Snapdragon (Turnip)", "VirGL", "None" }, about = {
            "Picks the fastest one that works here. Best for nearly everyone.",
            kgsl ? "Linux drives the Adreno GPU itself. Fastest, with Vulkan, OpenGL and WebGPU." : "Only for phones with a Snapdragon chip; this one has none that Linux can use.",
            virgl ? "Linux draws through Android's own OpenGL driver. For MediaTek, Exynos, Tensor and other chips. Slower, OpenGL only." : "Needs OpenGL ES 3 from Android, which does not work on this phone.",
            "The CPU draws everything. Slow in games and 3D; use it if the others show wrong pictures." };
        boolean[] can = { true, kgsl, virgl, true }; String now = Settings.of(this).getString("gpu", "auto"); drivers.removeAllViews();
        for (int i = 0; i < key.length; i++) {
            String k = key[i]; boolean on = k.equals(now); LinearLayout r = column(); r.setPadding(dp(14), dp(10), dp(14), dp(11)); r.setBackground(box(on ? MINT : SOFT, 14)); r.setAlpha(can[i] ? 1 : .5f); r.setEnabled(can[i]);
            r.addView(text(name[i], 14, on ? WHITE : INK, true)); r.addView(text(about[i], 13, on ? 0xffd9f1ec : DIM, false)); r.setContentDescription(name[i] + (on ? ", chosen. " : ". ") + about[i]);
            if (can[i]) r.setOnClickListener(v -> { Settings.of(this).edit().putString("gpu", k).apply(); drivers(best, kgsl, virgl); again.run(); if (Box.linux != null) news.setText(LATER); }); drivers.addView(r, wide(dp(6)));
        }
    }
    private static final String LATER = "Used from the next start of Linux on. Shut it down in its notification.";
    private void mark(TextView[] all, int on) { for (int i = 0; i < all.length; i++) { all[i].setTextColor(i == on ? WHITE : INK); all[i].setBackground(box(i == on ? MINT : SOFT, 14)); all[i].setSelected(i == on); } }
    private LinearLayout settings() {
        LinearLayout c = column(); android.util.DisplayMetrics d = new android.util.DisplayMetrics(); getDisplay().getRealMetrics(d); int w = d.widthPixels, h = d.heightPixels;
        choice(c, "Resolution", "scale", new Object[] { 1, 2 }, new String[] { "0.5×  half\n" + w / 2 + " × " + h / 2, "1×  full\n" + w + " × " + h }, 2);
        List<Object> v = new ArrayList<>(List.of(0)); List<String> n = new ArrayList<>(List.of("Fastest")); for (float r : Settings.rates(getDisplay())) if (r > 45 && !v.contains(Math.round(r))) { v.add(Math.round(r)); n.add(Math.round(r) + ""); }
        choice(c, "Pictures a second", "fps", v.toArray(), n.toArray(new String[0]), 0);
        choice(c, "Linux system", "edition", new Object[] { "full", "lite" }, new String[] { "Full\nwith dashboard and FFmpeg", "Lite\nonly the desktop" }, "full");
        c.addView(text("GPU driver", 14, INK, true), wide(dp(14))); drivers = column(); c.addView(drivers);
        c.addView(text("Updates", 14, INK, true), wide(dp(14))); TextView app = button("Check app"), sys = button("Check Linux"); app.setOnClickListener(x -> check("apk")); sys.setOnClickListener(x -> check("rootfs")); c.addView(row(app, sys), wide(dp(6)));
        c.addView(text("Something does not work?", 14, INK, true), wide(dp(14))); TextView copy = button("Copy report"), send = button("Share report"); copy.setOnClickListener(x -> Report.copy(this)); send.setOnClickListener(x -> Report.share(this));
        c.addView(row(copy, send), wide(dp(6))); c.addView(text("The phone, its GPU and the logs of the last start, for github.com/ecooxai/nixbox/issues. Look through it before you post it.", 13, DIM, false), wide(dp(6)));
        news = text("Linux: " + (Box.ready(this) ? Box.version(this) : "not installed yet"), 13, DIM, false); c.addView(news, wide(dp(10))); return c;
    }

    // ---- Updates ----
    private void tell(String s) { ui.post(() -> { news.setText(s); if (offer.getVisibility() == View.VISIBLE) { note.setText(s); note.setVisibility(View.VISIBLE); } }); }
    private void check(String what) {
        if (busy) return; busy = true; news.setText("Asking GitHub…");
        new Thread(() -> { try {
            Release r = Release.latest(this, what); String size = Math.round(r.size / 1e6) + " MB";
            if (what.equals("apk")) { long mine = getPackageManager().getPackageInfo(getPackageName(), 0).getLongVersionCode(); if (r.code <= mine) tell("This is the latest version of the app."); else { tell("Version " + r.version + " is there."); ask("Update NixBox to " + r.version + "?", "Downloads " + size + ". Android then asks you to install it. Your Linux stays as it is.", () -> app(r)); } }
            else if (!Box.ready(this)) tell("Linux " + r.version + " (" + size + ") is downloaded at the first start.");
            else if (!newer(r)) tell("This is the latest Linux system.");
            else { tell("Linux " + r.version + " is there, yours is " + Box.version(this) + "."); ask("Replace Linux with " + r.version + "?", "Downloads " + size + ". Your home folder with the programs from pkg, your password and SSH keys stay. Anything else you changed outside the home folder, such as packages installed with sudo pacman, is lost.", () -> { if (Box.linux != null) tell("Shut Linux down first, in its notification."); else enter(true); }); }
        } catch (IOException | PackageManager.NameNotFoundException e) { tell("Could not check: " + e.getMessage()); } finally { busy = false; } }, "check").start();
    }
    /** Another Linux than the one here: a later one, or the other edition. */
    private boolean newer(Release r) { return !r.version.equals(Box.version(this)); }
    /** Before the desktop opens: is there anything new? Six seconds for the answer, then Linux starts without it. */
    private void first() {
        checking = waiting; label(); long end = SystemClock.uptimeMillis() + 6000; new Thread(() -> {
            Release app = null, sys = null; try { Release a = Release.latest(this, "apk"), r = Release.latest(this, "rootfs"); if (a.code > getPackageManager().getPackageInfo(getPackageName(), 0).getLongVersionCode()) app = a; if (newer(r)) sys = r; } catch (IOException | PackageManager.NameNotFoundException e) { android.util.Log.i(Box.TAG, "updates: " + e.getMessage()); }
            Release a = app, r = sys; SharedPreferences no = Settings.of(this); boolean tell = a != null && !a.version.equals(no.getString("not-apk", "")) || r != null && !r.version.equals(no.getString("not-rootfs", ""));
            ui.post(() -> { checking = false; if (tell && !isFinishing() && !isDestroyed() && SystemClock.uptimeMillis() < end) offer(a, r); else if (go != null) label(); });
        }, "updates").start();
    }
    private void offer(Release a, Release r) {
        waiting = false; label(); offer.removeAllViews(); offer.setVisibility(View.VISIBLE); offer.addView(text("Something new", 17, INK, true));
        offer.addView(text((a != null ? "App " + a.version + ", " + Math.round(a.size / 1e6) + " MB" : "") + (a != null && r != null ? "\n" : "") + (r != null ? "Linux " + r.version + ", " + Math.round(r.size / 1e6) + " MB. Your home folder stays; packages installed with pacman do not." : ""), 14, DIM, false), wide(dp(2)));
        List<View> v = new ArrayList<>(); if (a != null) { TextView b = button("Update app"); b.setOnClickListener(x -> { app(a); }); v.add(b); } if (r != null) { TextView b = button("Update Linux"); b.setOnClickListener(x -> enter(true)); v.add(b); }
        TextView no = button("Not now"); no.setOnClickListener(x -> { SharedPreferences.Editor e = Settings.of(this).edit(); if (a != null) e.putString("not-apk", a.version); if (r != null) e.putString("not-rootfs", r.version); e.apply(); enter(false); }); v.add(no); offer.addView(row(v.toArray(new View[0])), wide(dp(12))); scroll.smoothScrollTo(0, 0);
    }
    private void ask(String title, String s, Runnable yes) { ask(title, s, "Update", yes); }
    private void ask(String title, String s, String button, Runnable yes) { ui.post(() -> { if (!isFinishing()) new AlertDialog.Builder(this, android.R.style.Theme_Material_Light_Dialog_Alert).setTitle(title).setMessage(s).setPositiveButton(button, (d, w) -> yes.run()).setNegativeButton("Not now", null).show(); }); }
    private void app(Release r) {
        if (busy) return; busy = true; new Thread(() -> { File f = new File(getCacheDir(), "update.apk"); try { r.get(f, p -> tell("Downloading the app: " + p + "%")); tell("Waiting for Android to install it"); Release.install(this, f); } catch (IOException | RuntimeException e) { tell("Could not update: " + e.getMessage()); } finally { f.delete(); busy = false; } }, "app").start();
    }
    /** Android's answer to an update of the app: usually, that the user has to agree first. */
    private boolean installed(Intent i) {
        if (!"installed".equals(i.getAction())) return false; int s = i.getIntExtra(PackageInstaller.EXTRA_STATUS, -1); Intent ask = i.getParcelableExtra(Intent.EXTRA_INTENT, Intent.class);
        if (s == PackageInstaller.STATUS_PENDING_USER_ACTION && ask != null) startActivity(ask); else if (s != PackageInstaller.STATUS_SUCCESS && news != null) news.setText("Not installed: " + i.getStringExtra(PackageInstaller.EXTRA_STATUS_MESSAGE)); return true;
    }
}
