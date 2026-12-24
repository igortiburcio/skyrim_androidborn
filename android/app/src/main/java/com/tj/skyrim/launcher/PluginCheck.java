package com.tj.skyrim.launcher;

import java.io.File;
import java.io.FileInputStream;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;
import java.util.ArrayList;
import java.util.List;

/**
 * Reads the TES4 header record of an .esm/.esp: the plugin's masters, its
 * header version (1.71 marks Special Edition plugins) and the light-master
 * flag. Only the first record is read, so scanning a large Data folder stays
 * fast. Damaged or non-TES4 files produce no masters and no error.
 */
final class PluginCheck {

    static final class Info {
        final List<String> masters = new ArrayList<>();
        float headerVersion;
        boolean specialEdition;
        boolean light;
    }

    private static final int MAX_DATA = 4 << 20;

    private PluginCheck() {}

    static Info inspect(File file) {
        Info info = new Info();
        byte[] head = new byte[24];
        try (FileInputStream in = new FileInputStream(file)) {
            if (readFully(in, head, 0, 24) < 24) return info;
            if (head[0] != 'T' || head[1] != 'E' || head[2] != 'S' || head[3] != '4')
                return info;
            ByteBuffer h = ByteBuffer.wrap(head).order(ByteOrder.LITTLE_ENDIAN);
            int dataSize = h.getInt(4);
            int flags = h.getInt(8);
            info.light = (flags & 0x200) != 0;
            int n = Math.max(0, Math.min(dataSize, MAX_DATA));
            byte[] data = new byte[n];
            int got = readFully(in, data, 0, n);
            int pos = 0;
            while (pos + 6 <= got) {
                String type = new String(data, pos, 4, StandardCharsets.ISO_8859_1);
                int size = (data[pos + 4] & 0xFF) | (data[pos + 5] & 0xFF) << 8;
                pos += 6;
                if (size < 0 || pos + size > got) size = got - pos;
                if (type.equals("MAST")) {
                    int len = 0;
                    while (len < size && data[pos + len] != 0) len++;
                    if (len > 0) info.masters.add(
                            new String(data, pos, len, StandardCharsets.UTF_8));
                } else if (type.equals("HEDR") && size >= 4) {
                    info.headerVersion = ByteBuffer.wrap(data, pos, 4)
                            .order(ByteOrder.LITTLE_ENDIAN).getFloat();
                    info.specialEdition = info.headerVersion > 1.705f;
                }
                pos += size;
            }
        } catch (Exception ignored) {
        }
        return info;
    }

    private static int readFully(FileInputStream in, byte[] buf, int off, int len)
            throws Exception {
        int total = 0;
        while (total < len) {
            int n = in.read(buf, off + total, len - total);
            if (n < 0) break;
            total += n;
        }
        return total;
    }
}
