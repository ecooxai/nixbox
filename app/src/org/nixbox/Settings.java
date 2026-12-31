package org.nixbox;
import android.content.*;
import android.view.Display;
import java.util.*;

/** What the user chose on the start page. */
final class Settings {
    static SharedPreferences of(Context c) { return c.getSharedPreferences("settings", 0); }
    /** 1: every pixel of the phone (1× on the page, saved as 2). 2: half as many each way (0.5×, saved as 1), less to draw. */
    static int divide(Context c) { return of(c).getInt("scale", 2) == 1 ? 2 : 1; }
    static int dpi(Context c) { return c.getResources().getDisplayMetrics().densityDpi / divide(c); }
    /** The Linux system to install: "full" has the dashboard and FFmpeg too, "lite" is the desktop alone. */
    static String edition(Context c) { return of(c).getString("edition", "full"); }
    /** The refresh rate for the desktop: the chosen one, or the fastest of the screen. */
    static float rate(Context c, Display d) { int want = of(c).getInt("fps", 0); float top = rates(d).last(); return want > 0 ? Math.min(want, top) : top; }
    static TreeSet<Float> rates(Display d) { TreeSet<Float> r = new TreeSet<>(); r.add(d.getRefreshRate()); for (Display.Mode m : d.getSupportedModes()) if (m.getPhysicalWidth() == d.getMode().getPhysicalWidth()) r.add(m.getRefreshRate()); return r; }
}
