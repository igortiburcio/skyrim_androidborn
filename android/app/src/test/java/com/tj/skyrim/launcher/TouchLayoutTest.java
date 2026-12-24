package com.tj.skyrim.launcher;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertTrue;

import java.io.File;
import java.util.List;
import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TemporaryFolder;

/** Touch layout file round-trip and defaults. */
public class TouchLayoutTest {

    @Rule
    public TemporaryFolder tmp = new TemporaryFolder();

    @Test
    public void defaultsCoverButtonsAndHotkeys() {
        List<TouchLayout.Button> b = TouchLayout.defaults();
        assertEquals(20, b.size());
        assertEquals("A", b.get(0).name);
        assertEquals("H8", b.get(19).name);
    }

    @Test
    public void saveAndLoadRoundTrip() throws Exception {
        File game = tmp.newFolder("game");
        List<TouchLayout.Button> buttons = TouchLayout.defaults();
        buttons.get(0).dx = -0.111f;
        buttons.get(0).r = 0.09f;
        TouchLayout.save(game.getPath(), buttons);
        assertTrue(TouchLayout.file(game.getPath()).isFile());

        List<TouchLayout.Button> loaded = TouchLayout.load(game.getPath());
        assertEquals(-0.111f, loaded.get(0).dx, 0.0001f);
        assertEquals(0.09f, loaded.get(0).r, 0.0001f);
        assertEquals(20, loaded.size());
    }

    @Test
    public void damagedLinesAreIgnored() throws Exception {
        File game = tmp.newFolder("game");
        TouchLayout.save(game.getPath(), TouchLayout.defaults());
        java.nio.file.Files.write(TouchLayout.file(game.getPath()).toPath(),
                "A not numbers\nUnknown 1 1 0 0 0.1\n".getBytes("UTF-8"));
        List<TouchLayout.Button> loaded = TouchLayout.load(game.getPath());
        assertEquals(20, loaded.size());
        assertEquals(-0.20f, loaded.get(0).dx, 0.0001f);
    }
}
