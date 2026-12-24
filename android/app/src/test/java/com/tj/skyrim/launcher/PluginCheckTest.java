package com.tj.skyrim.launcher;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertTrue;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileOutputStream;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TemporaryFolder;

/** TES4 header parsing used by the load-order checks. */
public class PluginCheckTest {

    @Rule
    public TemporaryFolder tmp = new TemporaryFolder();

    @Test
    public void readsMastersAndVersionFromTheHeaderRecord() throws Exception {
        File f = tmp.newFile("Mod.esp");
        writePlugin(f, 1.71f, 0, "Skyrim.esm", "Update.esm");

        PluginCheck.Info info = PluginCheck.inspect(f);

        assertEquals(java.util.Arrays.asList("Skyrim.esm", "Update.esm"), info.masters);
        assertTrue(info.specialEdition);
        assertTrue(info.headerVersion > 1.70f);
    }

    @Test
    public void classicPluginIsNotFlaggedAsSpecialEdition() throws Exception {
        File f = tmp.newFile("Classic.esp");
        writePlugin(f, 1.70f, 0x200, "Skyrim.esm");

        PluginCheck.Info info = PluginCheck.inspect(f);

        assertEquals(java.util.Arrays.asList("Skyrim.esm"), info.masters);
        assertFalse(info.specialEdition);
        assertTrue(info.light);
    }

    @Test
    public void missingOrDamagedFileIsSafe() throws Exception {
        PluginCheck.Info info = PluginCheck.inspect(new File(tmp.getRoot(), "absent.esp"));
        assertTrue(info.masters.isEmpty());
        assertFalse(info.specialEdition);

        File bad = tmp.newFile("bad.esp");
        try (FileOutputStream out = new FileOutputStream(bad)) {
            out.write(new byte[] {1, 2, 3, 4, 5});
        }
        assertTrue(PluginCheck.inspect(bad).masters.isEmpty());
    }

    private static void writePlugin(File f, float version, int flags, String... masters)
            throws Exception {
        ByteArrayOutputStream body = new ByteArrayOutputStream();
        sub(body, "HEDR", leFloat(version));
        for (String m : masters) sub(body, "MAST", (m + "\0").getBytes("UTF-8"));
        byte[] data = body.toByteArray();
        ByteBuffer h = ByteBuffer.allocate(24).order(ByteOrder.LITTLE_ENDIAN);
        h.put((byte) 'T').put((byte) 'E').put((byte) 'S').put((byte) '4');
        h.putInt(data.length).putInt(flags).putInt(0);
        h.putShort((short) 0).putShort((short) 0).putShort((short) 44).putShort((short) 0);
        try (FileOutputStream out = new FileOutputStream(f)) {
            out.write(h.array());
            out.write(data);
        }
    }

    private static byte[] leFloat(float v) {
        return ByteBuffer.allocate(4).order(ByteOrder.LITTLE_ENDIAN).putFloat(v).array();
    }

    private static void sub(ByteArrayOutputStream out, String type, byte[] data)
            throws Exception {
        out.write(type.getBytes("ISO-8859-1"));
        out.write(data.length & 0xFF);
        out.write((data.length >> 8) & 0xFF);
        out.write(data);
    }
}
