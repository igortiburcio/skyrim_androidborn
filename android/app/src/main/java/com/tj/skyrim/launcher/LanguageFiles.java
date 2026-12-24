package com.tj.skyrim.launcher;

import java.io.File;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;

/**
 * The loose text files the game reads for the selected language. Play checks
 * them first: starting a language whose strings are missing closes the game
 * while it loads. Only the base game's own masters are checked (Skyrim,
 * Update and the DLC that are actually in Data), so mods are unaffected.
 */
public final class LanguageFiles {

    private static final String[] EXTENSIONS = {".STRINGS", ".ILSTRINGS", ".DLSTRINGS"};
    private static final String[][] DLC_BASES = {
            {"Update.esm", "Update"},
            {"Dawnguard.esm", "Dawnguard"},
            {"HearthFires.esm", "HearthFires"},
            {"Dragonborn.esm", "Dragonborn"},
    };

    private LanguageFiles() {
    }

    /** Missing files for the language index, as folder-relative names. */
    public static List<String> missing(File folder, int language) {
        if (language < 0 || language >= GameConfigWriter.LANG_CODES.length)
            return new ArrayList<>();
        return missing(folder, GameConfigWriter.LANG_CODES[language]);
    }

    public static List<String> missing(File folder, String code) {
        List<String> out = new ArrayList<>();
        if (folder == null) return out;
        File data = Fs.findCi(folder, "Data");
        if (data == null || !data.isDirectory()) return out;
        String suffix = code.substring(0, 1).toUpperCase(Locale.ROOT)
                + code.substring(1).toLowerCase(Locale.ROOT);
        List<String> bases = new ArrayList<>();
        bases.add("Skyrim");
        for (String[] dlc : DLC_BASES) {
            if (Fs.findCi(data, dlc[0]) != null) bases.add(dlc[1]);
        }
        File strings = Fs.findCi(data, "Strings");
        String dirName = strings != null && strings.isDirectory() ? strings.getName() : "Strings";
        for (String base : bases) {
            for (String ext : EXTENSIONS) {
                String name = base + "_" + suffix + ext;
                if (strings == null || !strings.isDirectory() || Fs.findCi(strings, name) == null)
                    out.add("Data/" + dirName + "/" + name);
            }
        }
        return out;
    }
}
