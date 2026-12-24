package com.tj.skyrim.launcher;

import android.content.Context;
import android.system.Os;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.OutputStreamWriter;
import java.io.Writer;
import java.text.SimpleDateFormat;
import java.util.Date;
import java.util.Locale;

/**
 * Opens the game log before the native libraries load. If anything in the
 * native loader or the first frame crashes, the reason is already in
 * log.txt. The previous run's log stays as log.prev.txt. When the game folder
 * cannot be written the log goes to the app's external files folder instead.
 */
public final class EarlyLog {

    private static final Object LOCK = new Object();
    private static File file;

    private EarlyLog() {
    }

    /** Rotates the old log, writes the startup lines and tells the runtime
     * which path to append to. Safe to call when no folder is chosen. */
    public static File start(Context context, String gameFolder) {
        synchronized (LOCK) {
            file = null;
            File primary = gameFolder == null ? null : new File(gameFolder, "port");
            file = tryOpen(primary);
            if (file == null) {
                File external = context.getExternalFilesDir(null);
                file = tryOpen(external != null ? external : context.getFilesDir());
            }
            if (file == null) return null;
            try {
                Os.setenv("LB_LOG_PATH", file.getAbsolutePath(), true);
            } catch (Throwable ignored) {
            }
            write(CrashReport.stamp() + "  Skyrim Androidborn "
                    + CrashReport.version(context) + " starting\n");
            write(CrashReport.describe(context));
            return file;
        }
    }

    /** Appends one line with a timestamp; no-op when the log could not open. */
    public static void log(String message) {
        synchronized (LOCK) {
            if (file == null) return;
            String stamp = new SimpleDateFormat("HH:mm:ss.SSS", Locale.US).format(new Date());
            write(stamp + "  " + message + "\n");
        }
    }

    public static File currentFile() {
        return file;
    }

    private static File tryOpen(File dir) {
        if (dir == null) return null;
        if (!dir.isDirectory() && !dir.mkdirs()) return null;
        File log = new File(dir, "log.txt");
        try {
            if (log.isFile()) {
                File prev = new File(dir, "log.prev.txt");
                if (prev.exists()) prev.delete();
                if (!log.renameTo(prev)) log.delete();
            }
            /* Prove the folder is writable before choosing it. */
            try (FileOutputStream out = new FileOutputStream(log, true)) {
                out.write(0);
            }
            return log.isFile() ? log : null;
        } catch (IOException e) {
            return null;
        }
    }

    private static void write(String text) {
        if (file == null) return;
        try (Writer w = new OutputStreamWriter(new FileOutputStream(file, true))) {
            w.write(text);
            w.flush();
        } catch (IOException ignored) {
        }
    }
}
