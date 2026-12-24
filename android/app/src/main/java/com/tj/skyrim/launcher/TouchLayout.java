package com.tj.skyrim.launcher;

import java.io.BufferedReader;
import java.io.File;
import java.io.FileInputStream;
import java.io.FileOutputStream;
import java.io.InputStreamReader;
import java.io.OutputStreamWriter;
import java.io.Writer;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;

/**
 * Positions of the on-screen touch controls. The file lives in
 * {@code port/save/touch_layout.cfg} and each line is
 * {@code name ax ay dx dy r} in the same units as runtime/touch_math.h
 * (screen-height fractions anchored to a corner), so the layout works at any
 * aspect ratio.
 */
public final class TouchLayout {

    public static final class Button {
        public final String name;
        public float ax, ay, dx, dy, r;

        Button(String name, float ax, float ay, float dx, float dy, float r) {
            this.name = name;
            this.ax = ax;
            this.ay = ay;
            this.dx = dx;
            this.dy = dy;
            this.r = r;
        }
    }

    private TouchLayout() {
    }

    /** The built-in layout, matching touch_math.h and touch.cpp. */
    public static List<Button> defaults() {
        List<Button> out = new ArrayList<>();
        out.add(new Button("A", 1, 1, -0.20f, -0.14f, 0.075f));
        out.add(new Button("B", 1, 1, -0.08f, -0.27f, 0.075f));
        out.add(new Button("X", 1, 1, -0.32f, -0.27f, 0.075f));
        out.add(new Button("Y", 1, 1, -0.20f, -0.40f, 0.075f));
        out.add(new Button("LB", 0, 0, 0.12f, 0.30f, 0.06f));
        out.add(new Button("RB", 1, 0, -0.12f, 0.30f, 0.06f));
        out.add(new Button("LT", 0, 0, 0.12f, 0.42f, 0.06f));
        out.add(new Button("RT", 1, 0, -0.12f, 0.42f, 0.06f));
        out.add(new Button("Back", 0, 0, 0.36f, 0.07f, 0.045f));
        out.add(new Button("Start", 1, 0, -0.36f, 0.07f, 0.045f));
        out.add(new Button("Sneak", 0, 0, 0.42f, 0.48f, 0.06f));
        out.add(new Button("POV", 1, 0, -0.42f, 0.48f, 0.06f));
        for (int i = 0; i < 8; i++)
            out.add(new Button("H" + (i + 1), 0.5f, 0.02f, -0.266f + 0.076f * i, 0f, 0.035f));
        return out;
    }

    public static File file(String folder) {
        return folder == null ? null : new File(folder, "port/save/touch_layout.cfg");
    }

    public static List<Button> load(String folder) {
        List<Button> buttons = defaults();
        File f = file(folder);
        if (f == null || !f.isFile()) return buttons;
        try (BufferedReader r = new BufferedReader(
                new InputStreamReader(new FileInputStream(f), "UTF-8"))) {
            String line;
            while ((line = r.readLine()) != null) {
                String[] p = line.trim().split("\\s+");
                if (p.length < 6) continue;
                Button hit = null;
                for (Button b : buttons) if (b.name.equals(p[0])) hit = b;
                if (hit == null) continue;
                try {
                    hit.ax = clamp(Float.parseFloat(p[1]), 0f, 1f);
                    hit.ay = clamp(Float.parseFloat(p[2]), 0f, 1f);
                    hit.dx = Float.parseFloat(p[3]);
                    hit.dy = Float.parseFloat(p[4]);
                    hit.r = clamp(Float.parseFloat(p[5]), 0.015f, 0.20f);
                } catch (NumberFormatException ignored) {
                }
            }
        } catch (Exception ignored) {
        }
        return buttons;
    }

    public static void save(String folder, List<Button> buttons) throws Exception {
        File f = file(folder);
        if (f == null) throw new Exception("Choose the Skyrim folder first.");
        f.getParentFile().mkdirs();
        try (Writer w = new OutputStreamWriter(new FileOutputStream(f), "UTF-8")) {
            for (Button b : buttons) {
                w.write(String.format(Locale.US, "%s %.5f %.5f %.5f %.5f %.5f\n",
                        b.name, b.ax, b.ay, b.dx, b.dy, b.r));
            }
        }
    }

    private static float clamp(float v, float lo, float hi) {
        return Math.max(lo, Math.min(hi, v));
    }
}
