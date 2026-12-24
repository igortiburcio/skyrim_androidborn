package com.tj.skyrim.launcher;

import android.view.View;
import android.widget.LinearLayout;
import java.util.LinkedHashMap;
import java.util.Map;

/**
 * The "Advanced" tab: CPU core choice and experimental speed-ups. Everything
 * here is optional and off unless the player asks for it.
 */
public final class AdvancedSection implements LauncherWindow.Content {

    private static final String[] CPU_CORES =
            {"Automatic", "All cores", "Fast cores only", "One fast core"};
    private static final String[] PARTICLE_QUALITY = {"Off", "Low", "Medium", "High"};
    private static final String[] FRAME_GEN = {
            "Off", "2x crossfade", "3x crossfade", "2x motion-compensated", "3x motion-compensated"};
    private static final String[] RENDERER = {"DXVK (Vulkan)", "OpenGL ES 3 (probe, DXVK fallback)"};

    private final Widgets widgets;
    private final LauncherSettings settings;
    private final Map<String, SelectRow> rows = new LinkedHashMap<>();

    public AdvancedSection(Widgets widgets, LauncherSettings settings) {
        this.widgets = widgets;
        this.settings = settings;
    }

    @Override
    public CharSequence title() {
        return "Advanced";
    }

    @Override
    public void build(LinearLayout pane) {
        widgets.text(pane, "CPU", 15, true).setTextColor(Widgets.GOLD);
        add(pane, "cpu", SelectRow.stepper(widgets, "CPU cores", CPU_CORES,
                settings.option("cpu", 0), null));

        widgets.text(pane, "Experimental speed-ups", 15, true)
                .setTextColor(Widgets.GOLD);
        widgets.text(pane, "Off by default. Turn one on if the game is GPU-bound "
                + "and you can accept lower visual detail; they write the same "
                + "game settings the menus use.", 12, false)
                .setTextColor(widgets.hintColor());
        add(pane, "grassoff", SelectRow.toggle(widgets, "Disable grass",
                settings.flag("grassoff", false), null));
        add(pane, "particles", SelectRow.stepper(widgets, "Particle quality",
                PARTICLE_QUALITY, settings.option("particles", 1), null));
        add(pane, "shortdist", SelectRow.toggle(widgets, "Shorter terrain and tree distance",
                settings.flag("shortdist", false), null));
        add(pane, "shortlight", SelectRow.toggle(widgets, "Shorter light and shine distance",
                settings.flag("shortlight", false), null));
        add(pane, "bilinear", SelectRow.toggle(widgets, "Bilinear texture filtering",
                settings.flag("bilinear", false), null));
        add(pane, "framegen", SelectRow.stepper(widgets, "Frame generation (experimental)",
                FRAME_GEN, settings.option("framegen", 0), null));

        add(pane, "checkerboard", SelectRow.toggle(widgets,
                "Checkerboard per-line reconstruction (experimental)",
                settings.flag("checkerboard", false), null));

        widgets.text(pane, "Renderer", 15, true).setTextColor(Widgets.GOLD);
        add(pane, "renderer", SelectRow.stepper(widgets, "Renderer", RENDERER,
                settings.option("renderer", 0), null));

        widgets.text(pane, "Threading", 15, true).setTextColor(Widgets.GOLD);
        add(pane, "devicelock", SelectRow.toggle(widgets, "Direct3D thread lock (slower)",
                settings.flag("devicelock", false), null));

        widgets.text(pane, "Mods", 15, true).setTextColor(Widgets.GOLD);
        widgets.text(pane, "Experimental: 32-bit SKSE plugins whose imports are "
                + "available are run through the port's x86 interpreter. Unsupported "
                + "plugins are skipped and named in port/log.txt.", 12, false)
                .setTextColor(widgets.hintColor());
        add(pane, "skse", SelectRow.toggle(widgets, "Enable SKSE plugins (experimental)",
                settings.flag("skse", false), null));
    }

    @Override
    public View initialFocus() {
        return rows.get("cpu");
    }

    /** Saves every row. Called when the activity pauses and before Play. */
    public void persist() {
        for (Map.Entry<String, SelectRow> row : rows.entrySet()) {
            SelectRow r = row.getValue();
            if (r.isOnOffRow()) settings.setFlag(row.getKey(), r.on());
            else settings.setOption(row.getKey(), r.selected());
        }
    }

    private void add(LinearLayout pane, String key, SelectRow row) {
        pane.addView(row);
        rows.put(key, row);
    }
}
