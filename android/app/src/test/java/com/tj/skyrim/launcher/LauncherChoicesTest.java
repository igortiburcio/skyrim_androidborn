package com.tj.skyrim.launcher;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertNull;

import org.junit.Test;

/** The one-line snapshot the launcher uses to decide what changed. */
public class LauncherChoicesTest {

    @Test
    public void encodedChoicesRoundTrip() {
        LauncherChoices choices = new LauncherChoices(
                3, 2, 1600, 900, 1, 2, 2, 1, 3, 1, 2, 60, 4,
                true, true, false, false, true, true, false, true, true,
                false, true, 1, 2);
        LauncherChoices decoded = LauncherChoices.decode(choices.encode());
        assertEquals(choices.encode(), decoded.encode());
    }

    @Test
    public void emptyOrDamagedSnapshotIsIgnored() {
        assertNull(LauncherChoices.decode(""));
        assertNull(LauncherChoices.decode(null));
        assertNull(LauncherChoices.decode("1 2 3"));
        assertNull(LauncherChoices.decode("a b c"));
    }
}
