package com.tj.skyrim.launcher;

import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertTrue;

import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileOutputStream;
import java.io.OutputStream;
import java.io.RandomAccessFile;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.List;
import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TemporaryFolder;

/** BSA v105 to LE v104 conversion on synthetic archives. */
public class BsaConvertTest {

    @Rule
    public TemporaryFolder tmp = new TemporaryFolder();

    @Test
    public void lz4LiteralBlockDecodes() throws Exception {
        byte[] src = {0x50, 'h', 'e', 'l', 'l', 'o'};
        byte[] out = BsaConvert.lz4Decompress(src, 0, src.length, 5);
        assertEquals("hello", new String(out, StandardCharsets.US_ASCII));
    }

    @Test
    public void lz4BackReferenceDecodes() throws Exception {
        // "ab" then offset 2 length 6 -> "abababab"
        byte[] src = {(byte) 0x22, 'a', 'b', 0x02, 0x00};
        byte[] out = BsaConvert.lz4Decompress(src, 0, src.length, 8);
        assertEquals("abababab", new String(out, StandardCharsets.US_ASCII));
    }

    @Test
    public void convertsCompressedSeArchiveToLe() throws Exception {
        byte[] fileData = "hello world".getBytes(StandardCharsets.US_ASCII);
        // literal-only LZ4 block: token 0xB0 + 11 literals
        ByteArrayOutputStream comp = new ByteArrayOutputStream();
        comp.write(0xB0);
        comp.write(fileData);
        byte[] se = buildSeArchive("test", "greeting.txt", fileData, comp.toByteArray(), true, 1.71f);
        File in = tmp.newFile("mod.bsa");
        try (FileOutputStream o = new FileOutputStream(in)) { o.write(se); }
        File out = new File(tmp.getRoot(), "mod_le.bsa");
        BsaConvert.convertFile(in, out);
        byte[] le = java.nio.file.Files.readAllBytes(out.toPath());
        assertEquals('B', le[0]);
        assertEquals('S', le[1]);
        assertEquals('A', le[2]);
        assertEquals(0, le[3]);
        assertEquals(BsaConvert.VERSION_LE, le32(le, 4));
        assertEquals(1, le32(le, 16));
        assertEquals(1, le32(le, 20));
        assertTrue(indexOf(le, fileData) >= 0);
        assertTrue(indexOf(le, "greeting.txt".getBytes(StandardCharsets.US_ASCII)) >= 0);
        assertTrue(indexOf(le, "test".getBytes(StandardCharsets.US_ASCII)) >= 0);
    }

    @Test
    public void convertsUncompressedSeArchive() throws Exception {
        byte[] fileData = "plain".getBytes(StandardCharsets.US_ASCII);
        byte[] se = buildSeArchive("dir", "a.txt", fileData, fileData, false, 1.71f);
        File in = tmp.newFile("plain.bsa");
        try (FileOutputStream o = new FileOutputStream(in)) { o.write(se); }
        File out = new File(tmp.getRoot(), "plain_le.bsa");
        BsaConvert.convertFile(in, out);
        byte[] le = java.nio.file.Files.readAllBytes(out.toPath());
        assertEquals(BsaConvert.VERSION_LE, le32(le, 4));
        assertTrue(indexOf(le, fileData) >= 0);
    }

    @Test
    public void detectsSeAndCachesOnlyGeneratedArchives() throws Exception {
        File game = tmp.newFolder("game");
        File data = new File(game, "Data");
        data.mkdirs();
        byte[] fileData = "abc".getBytes(StandardCharsets.US_ASCII);
        ByteArrayOutputStream comp = new ByteArrayOutputStream();
        comp.write(0x30); comp.write(fileData);
        try (FileOutputStream o = new FileOutputStream(new File(data, "Mod.bsa"))) {
            o.write(buildSeArchive("x", "y.txt", fileData, comp.toByteArray(), true, 1.71f));
        }
        try (FileOutputStream o = new FileOutputStream(new File(data, "LE.bsa"))) {
            o.write(buildSeArchive("x", "y.txt", fileData, fileData, false, 1.70f));
        }
        assertEquals(1, BsaConvert.convertFolder(game.getPath()));
        assertTrue(new File(BsaConvert.cacheDir(game.getPath()), "Mod.bsa").isFile());
        assertEquals(0, BsaConvert.convertFolder(game.getPath()));
    }

    /* ---- synthetic v105 BSA writer ---- */

    private static byte[] buildSeArchive(String folder, String fileName, byte[] data,
                                         byte[] stored, boolean compressed, float version)
            throws Exception {
        byte[] folderBytes = folder.getBytes(StandardCharsets.US_ASCII);
        byte[] fileBytes = fileName.getBytes(StandardCharsets.US_ASCII);
        int totalFolderLen = folderBytes.length + 1;
        int totalFileLen = fileBytes.length + 1;
        // layout: header 36, folder record 24, folder block (1+name+1 + 16),
        // file name block, data
        int folderBlockStart = 36 + 24;
        int namesStart = folderBlockStart + (1 + folderBytes.length + 1) + 16;
        int dataStart = namesStart + totalFileLen;
        int fileRecordSize = compressed ? 4 + stored.length : stored.length;
        ByteBuffer b = ByteBuffer.allocate(dataStart + fileRecordSize)
                .order(ByteOrder.LITTLE_ENDIAN);
        b.put(new byte[] {'B', 'S', 'A', 0});
        b.putInt(version > 1.705f ? BsaConvert.VERSION_SE : BsaConvert.VERSION_LE);
        b.putInt(36);
        b.putInt(0x1 | 0x2 | (compressed ? 0x4 : 0)); // dirs, files, default compressed
        b.putInt(1); // folders
        b.putInt(1); // files
        b.putInt(totalFolderLen);
        b.putInt(totalFileLen);
        b.putInt(0);
        // folder record (24 bytes)
        b.putLong(0x1111222233334444L);
        b.putInt(1);
        b.putInt(0);
        b.putInt(folderBlockStart + totalFileLen);
        b.putInt(0);
        // folder block
        b.put((byte) (folderBytes.length + 1));
        b.put(folderBytes);
        b.put((byte) 0);
        // file record
        b.putLong(0x5555666677778888L);
        int sizeField = stored.length + (compressed ? 4 : 0);
        b.putInt(sizeField);
        b.putInt(dataStart);
        // file name block
        b.put(fileBytes);
        b.put((byte) 0);
        // data
        if (compressed) b.putInt(data.length);
        b.put(stored);
        return b.array();
    }

    private static int le32(byte[] b, int off) {
        return (b[off] & 0xFF) | (b[off + 1] & 0xFF) << 8
                | (b[off + 2] & 0xFF) << 16 | (b[off + 3] & 0xFF) << 24;
    }

    private static int indexOf(byte[] hay, byte[] needle) {
        outer:
        for (int i = 0; i + needle.length <= hay.length; i++) {
            for (int j = 0; j < needle.length; j++)
                if (hay[i + j] != needle[j]) continue outer;
            return i;
        }
        return -1;
    }
}
