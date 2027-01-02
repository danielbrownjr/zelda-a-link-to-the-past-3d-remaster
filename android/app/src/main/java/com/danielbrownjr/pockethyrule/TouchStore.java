package com.danielbrownjr.pockethyrule;

import java.io.File;
import java.io.IOException;
import java.nio.ByteBuffer;
import java.nio.channels.FileChannel;
import java.nio.channels.FileLock;
import java.nio.file.Files;
import java.nio.file.LinkOption;
import java.nio.file.Path;
import java.nio.file.StandardCopyOption;
import java.nio.file.StandardOpenOption;
import java.nio.file.attribute.BasicFileAttributes;
import java.util.Arrays;
import java.util.UUID;
import java.util.zip.CRC32;

/** App-wide settings. Call on a background worker in both launcher and engine processes. */
final class TouchStore {
    private static final Object MUTEX = new Object();
    private static final int MAGIC = 0x50544843; // PTHC
    private static final int SCHEMA = 2;
    private static final int V1_COUNT = 9, V1_SIZE = 353;
    // Big endian. Header, revision, five option bytes, four group opacities,
    // four profiles of ten (scale, horizontal travel, vertical travel), CRC32.
    private static final int SIZE = 8 + 8 + 5 + 4 + 4 * TouchConfig.COUNT * 9 + 4;
    private final Path file, previous, lock;

    static final class Result {
        final TouchConfig config;
        final String warning;
        final boolean usable;

        private Result(TouchConfig config, String warning, boolean usable) {
            this.config = config;
            this.warning = warning;
            this.usable = usable;
        }
    }

    TouchStore(File filesDir) {
        Path root = filesDir.toPath();
        // Keep the same record, revision sequence and lock across schema upgrades.
        file = root.resolve("touch-controls-v1.bin");
        previous = root.resolve("touch-controls-v1.previous");
        lock = root.resolve("touch-controls.lock");
    }

    Result read() {
        try {
            return transact(null, null, false);
        } catch (IOException | SecurityException e) {
            return new Result(new TouchConfig(), "Cannot read touch controls. Touch is off. Reopen to retry.", false);
        }
    }

    Result apply(TouchConfig draft, TouchGeometry.Area area, boolean explicitRestore) throws IOException {
        if (draft == null || !draft.valid()) throw new Invalid("Check control values or reset the layout.");
        try {
            return transact(draft.copy(), area, explicitRestore);
        } catch (Invalid e) {
            throw e;
        } catch (IOException | SecurityException e) {
            throw new IOException("Could not save controls. Check storage and retry.", e);
        }
    }

    private static final class Invalid extends IOException {
        private static final long serialVersionUID = 1L;
        Invalid(String message) { super(message); }
    }

    private Result transact(TouchConfig draft, TouchGeometry.Area area, boolean restore) throws IOException {
        // Keep the lock on a stable sibling inode across replacement. The local mutex
        // prevents OverlappingFileLockException when two workers share a JVM.
        synchronized (MUTEX) {
            try (FileChannel channel = FileChannel.open(lock, StandardOpenOption.CREATE,
                    StandardOpenOption.WRITE, LinkOption.NOFOLLOW_LINKS);
                    FileLock held = channel.lock()) {
                if (!held.isValid()) throw new IOException("Lock unavailable");
                byte[] raw = bytes(file);
                Result saved = load(raw);
                if (draft == null) return saved;
                if (draft.revision != saved.config.revision)
                    throw new Invalid("Controls changed in another window. Reload before applying.");
                if (!saved.usable && !restore)
                    throw new Invalid("Restore the controls explicitly before applying.");
                validateChanges(saved.config, draft, area);
                if (saved.usable) {
                    if (draft.revision >= Long.MAX_VALUE - 1)
                        throw new Invalid("No more revisions available. Keep the current settings.");
                    if (draft.revision != 0) publish(previous, raw);
                    draft.revision++;
                } else {
                    // Recovery is explicit. Preserve even unknown, longer future files.
                    if (!Files.notExists(file, LinkOption.NOFOLLOW_LINKS)) {
                        Path archive = file.resolveSibling("touch-controls-preserved-" + UUID.randomUUID() + ".bin");
                        Files.copy(file, archive, LinkOption.NOFOLLOW_LINKS);
                        try (FileChannel out = FileChannel.open(archive, StandardOpenOption.WRITE)) {
                            out.force(true);
                        }
                    }
                    TouchConfig old = decode(bytes(previous));
                    draft.revision = Math.max(System.currentTimeMillis(), old == null ? 1 : old.revision + 2);
                }
                return new Result(publish(file, encode(draft)), null, true);
            }
        }
    }

    private static void validateChanges(TouchConfig saved, TouchConfig draft, TouchGeometry.Area area)
            throws IOException {
        String error = TouchGeometry.solve(draft, area).error;
        if (error != null) throw new Invalid(error);
        // Changing profile in the editor must not smuggle an invalid earlier edit
        // into a different profile. Unchanged layouts are reflowed on activation.
        TouchConfig check = draft.copy();
        for (int i = 0; i < draft.sizes.length; i++) {
            if (Arrays.equals(saved.sizes[i], draft.sizes[i]) &&
                    Arrays.equals(saved.anchors[i], draft.anchors[i])) continue;
            check.preset = i / 2;
            check.left = (i & 1) != 0;
            error = TouchGeometry.solve(check, area).error;
            if (error != null) throw new Invalid((check.left ? "Left" : "Right") +
                    (check.preset == 0 ? " phone" : " tablet") + " layout. " + error);
        }
    }

    private Result load(byte[] raw) throws IOException {
        TouchConfig c = decode(raw);
        if (c != null) return new Result(c, null, true);
        byte[] backup = bytes(previous);
        if (raw == null && backup == null) return new Result(new TouchConfig(), null, true);
        c = decode(backup);
        boolean future = raw != null && raw.length >= 8 &&
                ByteBuffer.wrap(raw).getInt() == MAGIC && ByteBuffer.wrap(raw).getInt(4) > SCHEMA;
        String warning = future ? "Newer touch settings found." : "Saved touch settings are damaged.";
        if (c == null) c = new TouchConfig();
        else warning += " The previous layout is shown.";
        // A recovery draft never shares an expected revision with a normal draft.
        // Recheck damaged contents too, e.g. after an external file repair.
        c.revision = -1L - Integer.toUnsignedLong(Arrays.hashCode(raw));
        return new Result(c, warning + " Touch is off. Restore and Apply to save a new copy.", false);
    }

    private static byte[] bytes(Path path) throws IOException {
        if (Files.notExists(path, LinkOption.NOFOLLOW_LINKS)) return null;
        BasicFileAttributes attr = Files.readAttributes(path, BasicFileAttributes.class, LinkOption.NOFOLLOW_LINKS);
        if (!attr.isRegularFile()) throw new IOException("Not a settings file");
        // Read at most one byte beyond the known schema even for malformed files.
        ByteBuffer b = ByteBuffer.allocate(SIZE + 1);
        try (FileChannel ch = FileChannel.open(path, StandardOpenOption.READ, LinkOption.NOFOLLOW_LINKS)) {
            while (b.hasRemaining() && ch.read(b) > 0) { }
        }
        return Arrays.copyOf(b.array(), b.position());
    }

    private static int checksum(byte[] raw) {
        CRC32 crc = new CRC32();
        crc.update(raw, 0, raw.length - 4);
        return (int) crc.getValue();
    }

    private static byte[] encode(TouchConfig c) {
        ByteBuffer b = ByteBuffer.allocate(SIZE);
        b.putInt(MAGIC).putInt(SCHEMA).putLong(c.revision);
        b.put((byte) c.mode).put((byte) c.theme).put((byte) c.opacity).put((byte) c.preset);
        b.put((byte) ((c.left ? 1 : 0) | (c.analog ? 2 : 0) | (c.autoHide ? 4 : 0) |
                (c.haptics ? 8 : 0) | (c.contrast ? 16 : 0) | (c.reducedMotion ? 32 : 0) |
                (c.tapSelect ? 64 : 0)));
        for (int opacity : c.groupOpacity) b.put((byte) opacity);
        for (int i = 0; i < c.sizes.length; i++) {
            for (int j = 0; j < TouchConfig.COUNT; j++) {
                b.put((byte) c.sizes[i][j]).putFloat(c.anchors[i][2 * j]).putFloat(c.anchors[i][2 * j + 1]);
            }
        }
        b.putInt(checksum(b.array()));
        return b.array();
    }

    private static TouchConfig decode(byte[] raw) {
        if (raw == null || (raw.length != SIZE && raw.length != V1_SIZE)) return null;
        ByteBuffer b = ByteBuffer.wrap(raw);
        boolean legacy = raw.length == V1_SIZE;
        if (b.getInt() != MAGIC || b.getInt() != (legacy ? 1 : SCHEMA) ||
                b.getInt(raw.length - 4) != checksum(raw)) return null;
        // A v1 read leaves the new QD target on automatic placement in each profile.
        // Only Apply writes v2, keeping the original bytes in the previous record.
        int count = legacy ? V1_COUNT : TouchConfig.COUNT;
        TouchConfig c = new TouchConfig();
        c.revision = b.getLong();
        if (c.revision < 1 || c.revision >= Long.MAX_VALUE - 1) return null;
        c.mode = b.get() & 255;
        c.theme = b.get() & 255;
        c.opacity = b.get() & 255;
        c.preset = b.get() & 255;
        int flags = b.get() & 255;
        if (flags > (legacy ? 63 : 127)) return null;
        c.left = (flags & 1) != 0;
        c.analog = (flags & 2) != 0;
        c.autoHide = (flags & 4) != 0;
        c.haptics = (flags & 8) != 0;
        c.contrast = (flags & 16) != 0;
        c.reducedMotion = (flags & 32) != 0;
        c.tapSelect = (flags & 64) != 0;
        for (int i = 0; i < c.groupOpacity.length; i++) c.groupOpacity[i] = b.get() & 255;
        for (int i = 0; i < c.sizes.length; i++) {
            for (int j = 0; j < count; j++) {
                c.sizes[i][j] = b.get() & 255;
                c.anchors[i][2 * j] = b.getFloat();
                c.anchors[i][2 * j + 1] = b.getFloat();
            }
        }
        return c.valid() ? c : null;
    }

    private static TouchConfig publish(Path destination, byte[] raw) throws IOException {
        Path stage = Files.createTempFile(destination.getParent(), ".touch-", ".tmp");
        try {
            try (FileChannel out = FileChannel.open(stage, StandardOpenOption.WRITE, LinkOption.NOFOLLOW_LINKS)) {
                ByteBuffer b = ByteBuffer.wrap(raw);
                while (b.hasRemaining()) out.write(b);
                out.force(true);
            }
            // Verify the exact staged inode before its sole publication point. No
            // non-atomic fallback and no unchecked data can replace the live file.
            byte[] reread = bytes(stage);
            TouchConfig result = decode(reread);
            if (result == null || !Arrays.equals(raw, reread)) throw new IOException("Write verification failed");
            Files.move(stage, destination, StandardCopyOption.ATOMIC_MOVE, StandardCopyOption.REPLACE_EXISTING);
            return result;
        } finally {
            Files.deleteIfExists(stage);
        }
    }
}
