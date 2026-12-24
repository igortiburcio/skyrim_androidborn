package com.tj.skyrim.launcher;

import android.widget.LinearLayout;
import java.util.LinkedHashMap;
import java.util.Map;

/**
 * The "Input" tab: touch overlay and controller options. Kept separate from
 * Graphics so the two groups of controls are easy to find on a phone.
 */
public final class InputSection implements LauncherWindow.Content {

    public interface Listener {
        void onEditTouchLayoutRequested();
    }

    private static final String[] CAMERA_MODES = {"Joystick", "Touch drag"};
    private static final String[] SENSITIVITY = {"Low", "Normal", "High"};
    private static final String[] AUDIO_OUTPUT = {"Default", "OpenSL ES", "AAudio"};

    private final Widgets widgets;
    private final LauncherSettings settings;
    private final Listener listener;
    private final Map<String, SelectRow> rows = new LinkedHashMap<>();

    public InputSection(Widgets widgets, LauncherSettings settings, Listener listener) {
        this.widgets = widgets;
        this.settings = settings;
        this.listener = listener;
    }

    @Override
    public CharSequence title() {
        return "Input/Output";
    }

    @Override
    public void build(LinearLayout pane) {
        widgets.text(pane, "Touch controls and controllers", 15, true)
                .setTextColor(Widgets.GOLD);
        add(pane, "touch", SelectRow.toggle(widgets, "Touch controls",
                settings.flag("touch", true), null));
        add(pane, "camera", SelectRow.stepper(widgets, "Camera control", CAMERA_MODES,
                settings.option("camera", 1), null));
        add(pane, "camsens", SelectRow.stepper(widgets, "Camera sensitivity", SENSITIVITY,
                settings.option("camsens", 1), null));
        add(pane, "touchlabels", SelectRow.toggle(widgets, "Button labels",
                settings.flag("touchlabels", true), null));
        add(pane, "touchcolors", SelectRow.toggle(widgets, "Colour tint",
                settings.flag("touchcolors", true), null));
        add(pane, "nintendo", SelectRow.toggle(widgets,
                "Nintendo button layout (A/B, X/Y swapped)",
                settings.flag("nintendo", false), null));
        add(pane, "hotkeys", SelectRow.toggle(widgets, "Hotkey buttons (1-8)",
                settings.flag("hotkeys", false), null));
        add(pane, "contextual", SelectRow.toggle(widgets,
                "Hide A / RB when the HUD has nothing for them",
                settings.flag("contextual", false), null));
        widgets.actionButton(pane, "Edit touch layout", v -> {
            if (listener != null) listener.onEditTouchLayoutRequested();
        });

        widgets.text(pane, "Audio", 15, true).setTextColor(Widgets.GOLD);
        add(pane, "audioout", SelectRow.stepper(widgets, "Audio output", AUDIO_OUTPUT,
                settings.option("audioout", 0), null));
    }

    @Override
    public android.view.View initialFocus() {
        return rows.get("touch");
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
