package com.tj.skyrim.launcher;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

import java.io.File;
import java.io.FileOutputStream;
import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TemporaryFolder;

/** The before-Play language file check. */
public class LanguageFilesTest {

    @Rule
    public TemporaryFolder tmp = new TemporaryFolder();

    @Test
    public void reportsMissingBaseAndInstalledDlcFiles() throws Exception {
        File game = tmp.newFolder("game");
        File data = new File(game, "Data");
        File strings = new File(data, "Strings");
        strings.mkdirs();
        touch(new File(data, "Skyrim.esm"));
        touch(new File(data, "Dawnguard.esm"));
        touch(new File(strings, "Skyrim_English.STRINGS"));
        touch(new File(strings, "Skyrim_English.ILSTRINGS"));
        touch(new File(strings, "Skyrim_English.DLSTRINGS"));
        touch(new File(strings, "Dawnguard_English.STRINGS"));

        java.util.List<String> missing = LanguageFiles.missing(game, 0);
        assertEquals(2, missing.size());
        assertFalse(missing.contains("Data/Strings/Skyrim_English.STRINGS"));
        assertTrue(missing.contains("Data/Strings/Dawnguard_English.ILSTRINGS"));
        assertTrue(missing.contains("Data/Strings/Dawnguard_English.DLSTRINGS"));
    }

    @Test
    public void missingFilesForSelectedLanguageAreReported() throws Exception {
        File game = tmp.newFolder("game");
        File data = new File(game, "Data");
        File strings = new File(data, "Strings");
        strings.mkdirs();
        touch(new File(data, "Skyrim.esm"));
        for (String ext : new String[] {".STRINGS", ".ILSTRINGS", ".DLSTRINGS"})
            touch(new File(strings, "Skyrim_English" + ext));

        assertTrue(LanguageFiles.missing(game, 4).contains(
                "Data/Strings/Skyrim_Spanish.STRINGS"));
        assertTrue(LanguageFiles.missing(game, 0).isEmpty());
    }

    @Test
    public void caseInsensitiveFolderAndFileNamesWork() throws Exception {
        File game = tmp.newFolder("game");
        File data = new File(game, "data");
        File strings = new File(data, "STRINGS");
        strings.mkdirs();
        touch(new File(data, "SKYRIM.ESM"));
        for (String ext : new String[] {".strings", ".ilstrings", ".dlstrings"})
            touch(new File(strings, "skyrim_german" + ext));

        assertTrue(LanguageFiles.missing(game, 2).isEmpty());
    }

    private static void touch(File f) throws Exception {
        f.getParentFile().mkdirs();
        new FileOutputStream(f).close();
    }
}
