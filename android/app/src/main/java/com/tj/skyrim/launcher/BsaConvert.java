package com.tj.skyrim.launcher;

import java.io.BufferedInputStream;
import java.io.BufferedOutputStream;
import java.io.File;
import java.io.FileOutputStream;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.io.RandomAccessFile;
import java.util.ArrayList;
import java.util.List;
import java.util.Locale;

/**
 * Best-effort Skyrim Special Edition BSA (version 105, LZ4) to Legendary
 * Edition BSA (version 104, uncompressed) converter for mod archives.
 *
 * <p>The output keeps folder/file names and hashes, drops the embedded-name
 * flag and writes uncompressed file blocks so the original Skyrim engine can
 * read textures, strings, scripts, interface files and sounds. Big-endian
 * Xbox archives and damaged archives are skipped without touching the source.
 */
public final class BsaConvert {

    static final int VERSION_LE = 104;
    static final int VERSION_SE = 105;

    private static final int FLAG_DIR_NAMES = 0x1;
    private static final int FLAG_FILE_NAMES = 0x2;
    private static final int FLAG_COMPRESSED = 0x4;
    private static final int FLAG_XBOX = 0x40;
    private static final int FLAG_EMBEDDED = 0x100;
    private static final int FLAG_XMEM = 0x200;

    private static final class Folder {
        long hash;
        int count;
        byte[] name;
        int filesStart;
        int fileIndex;
    }

    private static final class Entry {
        long hash;
        int size;
        long offset;
        boolean compressed;
        byte[] name;
        byte[] data;
    }

    private BsaConvert() {
    }

    static File cacheDir(String folder) {
        return new File(new File(folder, "port"), "bsa_converted");
    }

    /** Converts every SE BSA in Data to the cache folder; returns the count. */
    public static int convertFolder(String folder) throws IOException {
        if (folder == null) return 0;
        File data = Fs.findCi(new File(folder), "Data");
        if (data == null || !data.isDirectory()) return 0;
        String[] list = data.list();
        if (list == null) return 0;
        File cache = cacheDir(folder);
        int converted = 0;
        for (String name : list) {
            if (!name.toLowerCase(Locale.ROOT).endsWith(".bsa")) continue;
            File in = new File(data, name);
            if (!in.isFile() || !isSeArchive(in)) continue;
            File out = new File(cache, name);
            if (out.isFile() && out.lastModified() >= in.lastModified()) continue;
            if (!cache.isDirectory() && !cache.mkdirs()) continue;
            File tmp = new File(cache, name + ".tmp");
            try {
                convertFile(in, tmp);
                if (out.exists() && !out.delete()) throw new IOException("cannot replace " + out);
                if (!tmp.renameTo(out)) throw new IOException("cannot finalize " + out);
                converted++;
            } catch (Exception e) {
                tmp.delete();
                // A damaged mod archive must not break the launcher or Play.
            }
        }
        return converted;
    }

    static boolean isSeArchive(File file) {
        try (InputStream in = new BufferedInputStream(new java.io.FileInputStream(file))) {
            byte[] h = new byte[8];
            if (readFully(in, h, 8) < 8) return false;
            return h[0] == 'B' && h[1] == 'S' && h[2] == 'A' && h[3] == 0
                    && le32(h, 4) == VERSION_SE;
        } catch (Exception e) {
            return false;
        }
    }

    static void convertFile(File inFile, File outFile) throws IOException {
        try (RandomAccessFile in = new RandomAccessFile(inFile, "r");
             OutputStream out = new BufferedOutputStream(new FileOutputStream(outFile))) {
            convert(in, out);
        }
    }

    /** Converts one archive from a stream to a stream (used by tests too). */
    static void convert(RandomAccessFile in, OutputStream out) throws IOException {
        long len = in.length();
        if (len < 36) throw new IOException("short BSA header");
        byte[] h = new byte[36];
        in.seek(0);
        in.readFully(h);
        if (h[0] != 'B' || h[1] != 'S' || h[2] != 'A' || h[3] != 0)
            throw new IOException("not a BSA");
        int version = le32(h, 4);
        if (version != VERSION_SE) throw new IOException("not version 105");
        long folderRecordsOffset = le32(h, 8) & 0xFFFFFFFFL;
        int archiveFlags = le32(h, 12);
        int folderCount = le32(h, 16);
        int fileCount = le32(h, 20);
        int totalFolderNameLength = le32(h, 24);
        int totalFileNameLength = le32(h, 28);
        int contentFlags = le32(h, 32);
        if ((archiveFlags & FLAG_XBOX) != 0 || (archiveFlags & FLAG_XMEM) != 0)
            throw new IOException("unsupported Xbox/xmem BSA");
        if ((archiveFlags & FLAG_FILE_NAMES) == 0)
            throw new IOException("BSA has no file names");
        if (folderCount < 0 || folderCount > 200000 || fileCount < 0 || fileCount > 2000000
                || totalFileNameLength < 0 || totalFileNameLength > (64 << 20)
                || totalFolderNameLength < 0 || totalFolderNameLength > (64 << 20))
            throw new IOException("bad counts");
        int recSize = 24;
        if (folderRecordsOffset + (long) folderCount * recSize > len)
            throw new IOException("short folder records");

        List<Folder> folders = new ArrayList<>();
        for (int i = 0; i < folderCount; i++) {
            in.seek(folderRecordsOffset + (long) i * recSize);
            Folder f = new Folder();
            f.hash = readLe64(in);
            f.count = (int) readLe32(in);
            readLe32(in); // padding
            long off = readLe32(in);
            readLe32(in); // padding
            if (f.count < 0 || off < totalFileNameLength)
                throw new IOException("bad folder record");
            f.filesStart = (int) (off - totalFileNameLength);
            folders.add(f);
        }

        boolean hasDirNames = (archiveFlags & FLAG_DIR_NAMES) != 0;
        boolean defaultCompressed = (archiveFlags & FLAG_COMPRESSED) != 0;
        boolean embedded = (archiveFlags & FLAG_EMBEDDED) != 0;
        List<Entry> entries = new ArrayList<>();
        int maxEnd = 0;
        for (Folder f : folders) {
            int pos = f.filesStart;
            in.seek(pos);
            if (hasDirNames) {
                int n = in.readUnsignedByte();
                byte[] raw = new byte[n];
                in.readFully(raw);
                int cut = n;
                while (cut > 0 && raw[cut - 1] == 0) cut--;
                f.name = java.util.Arrays.copyOf(raw, cut);
                pos += 1 + n;
            } else {
                f.name = new byte[0];
            }
            f.fileIndex = entries.size();
            for (int j = 0; j < f.count; j++) {
                Entry e = new Entry();
                e.hash = readLe64(in);
                long sz = readLe32(in);
                e.compressed = defaultCompressed ^ ((sz & 0x40000000L) != 0);
                e.size = (int) (sz & 0x3FFFFFFFL);
                e.offset = readLe32(in);
                entries.add(e);
                pos += 16;
            }
            if (pos > maxEnd) maxEnd = pos;
        }
        if (entries.size() != fileCount) throw new IOException("file count mismatch");

        long namesStart = maxEnd;
        if (namesStart + totalFileNameLength > len) {
            // Some writers place the name block immediately after the folder
            // records assuming contiguous folder blocks; try that location.
            namesStart = 36L + (long) folderCount * recSize
                    + (hasDirNames ? (long) folderCount + totalFolderNameLength : 0)
                    + (long) fileCount * 16L;
        }
        if (namesStart < 0 || namesStart + totalFileNameLength > len)
            throw new IOException("short file name block");
        byte[] nameBlock = new byte[totalFileNameLength];
        in.seek(namesStart);
        in.readFully(nameBlock);
        int ni = 0;
        for (Entry e : entries) {
            int start = ni;
            while (ni < nameBlock.length && nameBlock[ni] != 0) ni++;
            if (ni <= start || ni >= nameBlock.length) throw new IOException("bad file name");
            e.name = java.util.Arrays.copyOfRange(nameBlock, start, ni);
            ni++;
        }

        // Read and decompress every file once; cap each file to keep a bad
        // archive from allocating the phone out of memory.
        for (Entry e : entries) {
            if (e.offset < 0 || e.offset > len) throw new IOException("bad file offset");
            in.seek(e.offset);
            long consumed = 0;
            if (embedded) {
                int n = in.readUnsignedByte();
                if (n < 0 || e.offset + 1 + n > len) throw new IOException("bad embedded name");
                in.skipBytes(n);
                consumed += 1 + n;
            }
            byte[] data;
            if (e.compressed) {
                if (e.offset + consumed + 4 > len) throw new IOException("short compressed header");
                long orig = readLe32(in);
                consumed += 4;
                long cs = e.size - consumed;
                if (orig < 0 || orig > (128L << 20) || cs < 0 || cs > (128L << 20)
                        || e.offset + consumed + cs > len)
                    throw new IOException("bad compressed size");
                byte[] comp = new byte[(int) cs];
                in.readFully(comp);
                data = lz4Decompress(comp, 0, comp.length, (int) orig);
            } else {
                long n = e.size - consumed;
                if (n < 0 || n > (128L << 20) || e.offset + consumed + n > len)
                    throw new IOException("bad file size");
                data = new byte[(int) n];
                in.readFully(data);
            }
            e.data = data;
        }

        // Write LE v104 uncompressed archive.
        int totalFolderLen = 0;
        for (Folder f : folders) {
            if (f.name.length + 1 > 255) throw new IOException("folder name too long");
            totalFolderLen += f.name.length + 1;
        }
        int totalFileLen = 0;
        for (Entry e : entries) {
            if (e.name.length + 1 > 255) throw new IOException("file name too long");
            totalFileLen += e.name.length + 1;
        }
        long pos = 36L + (long) folderCount * 16L;
        long[] folderOffsets = new long[folderCount];
        for (int i = 0; i < folderCount; i++) {
            Folder f = folders.get(i);
            folderOffsets[i] = pos;
            pos += 1L + f.name.length + 1L + (long) f.count * 16L;
        }
        long namesPos = pos;
        pos += totalFileLen;
        for (Entry e : entries) {
            if (pos > 0xFFFFFFFFL) throw new IOException("archive too large");
            e.offset = pos;
            pos += e.data.length;
        }
        if (pos > 0xFFFFFFFFL) throw new IOException("archive too large");

        int newFlags = (archiveFlags & ~(FLAG_COMPRESSED | FLAG_XBOX | FLAG_EMBEDDED | FLAG_XMEM))
                | FLAG_DIR_NAMES | FLAG_FILE_NAMES;
        out.write(new byte[] {'B', 'S', 'A', 0});
        writeLe32(out, VERSION_LE);
        writeLe32(out, 36);
        writeLe32(out, newFlags);
        writeLe32(out, folderCount);
        writeLe32(out, fileCount);
        writeLe32(out, totalFolderLen);
        writeLe32(out, totalFileLen);
        writeLe32(out, contentFlags);
        for (int i = 0; i < folderCount; i++) {
            Folder f = folders.get(i);
            writeLe64(out, f.hash);
            writeLe32(out, f.count);
            long stored = folderOffsets[i] + totalFileLen;
            if (stored > 0xFFFFFFFFL) throw new IOException("folder offset too large");
            writeLe32(out, stored);
        }
        for (int i = 0; i < folderCount; i++) {
            Folder f = folders.get(i);
            out.write(f.name.length + 1);
            out.write(f.name);
            out.write(0);
            for (int j = 0; j < f.count; j++) {
                Entry e = entries.get(f.fileIndex + j);
                writeLe64(out, e.hash);
                writeLe32(out, e.data.length);
                writeLe32(out, e.offset);
            }
        }
        for (Entry e : entries) {
            out.write(e.name);
            out.write(0);
        }
        for (Entry e : entries) out.write(e.data);
        out.flush();
    }

    /** Raw LZ4 block decompression (as used by BSA v105 files). */
    static byte[] lz4Decompress(byte[] src, int off, int len, int outLen) throws IOException {
        if (outLen < 0 || outLen > (128 << 20)) throw new IOException("bad LZ4 output size");
        byte[] dst = new byte[outLen];
        int ip = off, iend = off + len, op = 0;
        while (ip < iend) {
            int token = src[ip++] & 0xFF;
            int lit = token >>> 4;
            if (lit == 15) {
                int b;
                do {
                    if (ip >= iend) throw new IOException("LZ4 short literals");
                    b = src[ip++] & 0xFF;
                    lit += b;
                } while (b == 255);
            }
            if (lit < 0 || ip + lit > iend || op + lit > outLen)
                throw new IOException("LZ4 literals out of range");
            System.arraycopy(src, ip, dst, op, lit);
            ip += lit;
            op += lit;
            if (ip >= iend) break;
            if (ip + 2 > iend) throw new IOException("LZ4 short offset");
            int dist = (src[ip] & 0xFF) | ((src[ip + 1] & 0xFF) << 8);
            ip += 2;
            if (dist == 0 || dist > op) throw new IOException("LZ4 bad offset");
            int match = token & 15;
            if (match == 15) {
                int b;
                do {
                    if (ip >= iend) throw new IOException("LZ4 short match");
                    b = src[ip++] & 0xFF;
                    match += b;
                } while (b == 255);
            }
            match += 4;
            if (op + match > outLen) throw new IOException("LZ4 match out of range");
            for (int i = 0; i < match; i++) dst[op + i] = dst[op - dist + i];
            op += match;
        }
        if (op != outLen) throw new IOException("LZ4 size mismatch");
        return dst;
    }

    private static int readFully(InputStream in, byte[] buf, int len) throws IOException {
        int got = 0;
        while (got < len) {
            int n = in.read(buf, got, len - got);
            if (n < 0) break;
            got += n;
        }
        return got;
    }

    private static int le32(byte[] h, int off) {
        return (h[off] & 0xFF) | (h[off + 1] & 0xFF) << 8
                | (h[off + 2] & 0xFF) << 16 | (h[off + 3] & 0xFF) << 24;
    }

    private static long readLe32(RandomAccessFile in) throws IOException {
        int a = in.read(), b = in.read(), c = in.read(), d = in.read();
        if ((a | b | c | d) < 0) throw new IOException("EOF");
        return (a & 0xFFL) | ((b & 0xFFL) << 8) | ((c & 0xFFL) << 16) | ((d & 0xFFL) << 24);
    }

    private static long readLe64(RandomAccessFile in) throws IOException {
        long lo = readLe32(in);
        long hi = readLe32(in);
        return lo | (hi << 32);
    }

    private static void writeLe32(OutputStream out, long v) throws IOException {
        out.write((int) (v & 0xFF));
        out.write((int) ((v >> 8) & 0xFF));
        out.write((int) ((v >> 16) & 0xFF));
        out.write((int) ((v >> 24) & 0xFF));
    }

    private static void writeLe64(OutputStream out, long v) throws IOException {
        writeLe32(out, v);
        writeLe32(out, v >>> 32);
    }
}
