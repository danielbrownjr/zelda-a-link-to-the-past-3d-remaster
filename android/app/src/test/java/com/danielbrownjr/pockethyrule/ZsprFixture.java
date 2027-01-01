package com.danielbrownjr.pockethyrule;

import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.StandardCharsets;

/** Synthetic 4bpp pattern for import and rendering tests. No game data required. */
final class ZsprFixture {
    private ZsprFixture() {}

    static byte[] create(int seed) {
        byte[] title = "Wren\0Host tests\0".getBytes(StandardCharsets.UTF_16LE);
        byte[] credit = "TEST\0".getBytes(StandardCharsets.US_ASCII);
        int pixels = 29 + title.length + credit.length;
        int colours = pixels + 896 * 32;
        ByteBuffer b = ByteBuffer.allocate(colours + 62 * 2).order(ByteOrder.LITTLE_ENDIAN);
        b.put("ZSPR".getBytes(StandardCharsets.US_ASCII)).put((byte) 1);
        b.position(9);
        b.putInt(pixels).putShort((short) (896 * 32));
        b.putInt(colours).putShort((short) 124).putShort((short) 1);
        b.position(29);
        b.put(title).put(credit);
        // Diamond masks with a transparent border. Vary the interior colour by tile.
        int[] rows = {0, 0x18, 0x3c, 0x7e, 0x7e, 0x3c, 0x18, 0};
        for (int tile = 0; tile < 896; tile++) {
            int ink = 1 + (seed + tile) % 15;
            for (int pair = 0; pair < 4; pair += 2) {
                for (int row : rows) {
                    b.put((byte) (((ink >> pair) & 1) == 0 ? 0 : row));
                    b.put((byte) (((ink >> (pair + 1)) & 1) == 0 ? 0 : row));
                }
            }
        }
        for (int i = 0; i < 62; i++) b.putShort((short) ((seed * 263 + i * 1103) & 0x7fff));
        checksum(b.array());
        return b.array();
    }

    static void checksum(byte[] bytes) {
        int sum = 0x1fe; // Two pairs of complementary bytes.
        for (int i = 0; i < bytes.length; i++) {
            if (i < 5 || i > 8) sum += bytes[i] & 0xff;
        }
        ByteBuffer b = ByteBuffer.wrap(bytes).order(ByteOrder.LITTLE_ENDIAN);
        b.putShort(5, (short) sum).putShort(7, (short) ~sum);
    }
}
