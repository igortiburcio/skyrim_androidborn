package com.tj.skyrim.launcher;

import android.app.Activity;
import android.app.AlertDialog;
import android.graphics.Canvas;
import android.graphics.Color;
import android.graphics.Paint;
import android.view.Gravity;
import android.view.MotionEvent;
import android.view.View;
import android.widget.Toast;
import java.util.List;

/** Draggable preview of the touch overlay layout; saves to port/save/touch_layout.cfg. */
public final class TouchLayoutEditor {

    private TouchLayoutEditor() {
    }

    public static void show(Activity activity, LauncherSettings settings) {
        final String folder = settings.folder();
        if (folder == null) {
            Toast.makeText(activity, "Choose the Skyrim folder first.",
                    Toast.LENGTH_SHORT).show();
            return;
        }
        final LayoutView view = new LayoutView(activity, TouchLayout.load(folder));
        AlertDialog.Builder b = new AlertDialog.Builder(activity)
                .setTitle("Edit touch layout (drag buttons)")
                .setView(view)
                .setPositiveButton("Save", (d, w) -> {
                    try {
                        TouchLayout.save(folder, view.buttons);
                        Toast.makeText(activity, "Touch layout saved.",
                                Toast.LENGTH_SHORT).show();
                    } catch (Exception e) {
                        Toast.makeText(activity, "Could not save layout: " + e.getMessage(),
                                Toast.LENGTH_LONG).show();
                    }
                })
                .setNeutralButton("Reset", null)
                .setNegativeButton("Cancel", null);
        final AlertDialog dialog = b.create();
        dialog.setOnShowListener(d -> dialog.getButton(AlertDialog.BUTTON_NEUTRAL)
                .setOnClickListener(v -> {
                    view.buttons = TouchLayout.defaults();
                    view.invalidate();
                }));
        dialog.show();
    }

    private static final class LayoutView extends View {
        List<TouchLayout.Button> buttons;
        private final Paint fill = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint ring = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final Paint text = new Paint(Paint.ANTI_ALIAS_FLAG);
        private int active = -1;
        private float lastX, lastY;

        LayoutView(Activity activity, List<TouchLayout.Button> buttons) {
            super(activity);
            this.buttons = buttons;
            fill.setColor(0x55303030);
            ring.setColor(0xFFC9A961);
            ring.setStyle(Paint.Style.STROKE);
            ring.setStrokeWidth(3f);
            text.setColor(Color.WHITE);
            text.setTextAlign(Paint.Align.CENTER);
            text.setTextSize(24f);
            setBackgroundColor(0xFF101418);
            setMinimumHeight((int) (activity.getResources().getDisplayMetrics().density * 220));
        }

        private float[] center(TouchLayout.Button b) {
            float aspect = getWidth() > 0 && getHeight() > 0
                    ? (float) getWidth() / getHeight() : 16f / 9f;
            return new float[] {
                    (b.ax + b.dx / aspect) * getWidth(),
                    (b.ay + b.dy) * getHeight()
            };
        }

        @Override
        protected void onDraw(Canvas c) {
            super.onDraw(c);
            int w = getWidth(), h = getHeight();
            if (w <= 0 || h <= 0) return;
            for (int i = 0; i < buttons.size(); i++) {
                TouchLayout.Button b = buttons.get(i);
                float[] p = center(b);
                float r = b.r * h;
                c.drawCircle(p[0], p[1], r, fill);
                if (i == active) c.drawCircle(p[0], p[1], r, ring);
                String label = b.name.startsWith("H") ? b.name.substring(1) : b.name;
                Paint.FontMetrics fm = text.getFontMetrics();
                float baseline = p[1] - (fm.ascent + fm.descent) / 2;
                c.drawText(label, p[0], baseline, text);
            }
        }

        @Override
        public boolean onTouchEvent(MotionEvent e) {
            int w = getWidth(), h = getHeight();
            if (w <= 0 || h <= 0) return false;
            float x = e.getX(), y = e.getY();
            if (e.getActionMasked() == MotionEvent.ACTION_DOWN) {
                active = -1;
                float best = Float.MAX_VALUE;
                for (int i = 0; i < buttons.size(); i++) {
                    float[] p = center(buttons.get(i));
                    float r = Math.max(buttons.get(i).r * h * 1.3f, 30f);
                    float d = (x - p[0]) * (x - p[0]) + (y - p[1]) * (y - p[1]);
                    if (d < r * r && d < best) { best = d; active = i; }
                }
                lastX = x; lastY = y;
                if (active >= 0) { invalidate(); return true; }
            } else if (active >= 0 && e.getActionMasked() == MotionEvent.ACTION_MOVE) {
                TouchLayout.Button b = buttons.get(active);
                float aspect = (float) w / h;
                float nx = x / w, ny = y / h;
                /* Keep the chosen corner anchor; move the button in screen space. */
                b.dx = (nx - b.ax) * aspect;
                b.dy = ny - b.ay;
                lastX = x; lastY = y;
                invalidate();
                return true;
            } else if (e.getActionMasked() == MotionEvent.ACTION_UP
                    || e.getActionMasked() == MotionEvent.ACTION_CANCEL) {
                active = -1;
                invalidate();
                return true;
            }
            return active >= 0;
        }
    }
}
