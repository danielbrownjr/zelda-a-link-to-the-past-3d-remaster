package com.danielbrownjr.pockethyrule;

import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.charset.CharacterCodingException;
import java.nio.charset.StandardCharsets;
import java.nio.file.DirectoryStream;
import java.nio.file.Files;
import java.nio.file.LinkOption;
import java.nio.file.Path;
import java.nio.file.StandardCopyOption;
import java.nio.file.StandardOpenOption;
import java.util.Arrays;
import java.util.Locale;

/** App-private ZSPR library shared by sessions. Only Look of Link changes a save's choice. */
final class CharacterSprites {
    private static final int HEADER = 29, PIXELS = 0x7000, PALETTE = 124;
    private static final int LIMIT = HEADER + 4096 + PIXELS + PALETTE;
    private static final int CAPACITY = 31; // hd2d/figures.c reserves the first entry for Original.

    private CharacterSprites() {}

    /** Only these messages (never provider exceptions or file paths) are for display. */
    static final class Invalid extends IOException {
        private static final long serialVersionUID = 1L;
        Invalid(String message) { super(message); }
    }

    static String install(File filesDir, String displayName, InputStream stream) throws IOException {
        return new Import().install(filesDir, displayName, stream);
    }

    static final class Import {
        private volatile boolean cancelled;
        private boolean committed;

        synchronized boolean cancel() {
            if (committed) return false;
            cancelled = true;
            return true;
        }

        private void check() throws IOException {
            if (cancelled || Thread.currentThread().isInterrupted()) throw new IOException("Cancelled");
        }

        // Take ownership immediately. Even a provider close error must precede publication.
        String install(File filesDir, String displayName, InputStream stream) throws IOException {
            String name;
            byte[] data;
            try (InputStream in = stream) {
                check();
                if (in == null) throw new IOException("Unavailable document");
                name = stem(displayName);
                data = read(in);
            }
            check();
            validate(data);
            return store(filesDir.toPath(), name, data, this);
        }

        private byte[] read(InputStream in) throws IOException {
            byte[] bytes = new byte[LIMIT + 1];
            int used = 0;
            while (used < bytes.length) {
                check();
                int n = in.read(bytes, used, bytes.length - used);
                if (n == -1) return Arrays.copyOf(bytes, used);
                if (n <= 0 || n > bytes.length - used) throw new IOException("Incomplete read");
                used += n;
            }
            throw new Invalid("The sprite is too large. Choose one unpacked player ZSPR.");
        }

        private synchronized void publish(Path stage, Path destination) throws IOException {
            check();
            // ATOMIC_MOVE can replace a target. The launcher is the sole writer
            // and holds the store lock through this final check and the move.
            if (!Files.notExists(destination, LinkOption.NOFOLLOW_LINKS))
                throw new IOException("Destination exists");
            Files.move(stage, destination, StandardCopyOption.ATOMIC_MOVE);
            committed = true;
        }
    }

    // The widest translated label takes 18 of 38 menu cells. Leave four for
    // "< ... >" and a gap. Use glyphs the native upper-case font can display.
    private static String stem(String filename) throws Invalid {
        if (filename == null || filename.length() > 20 ||
                !filename.matches("[A-Za-z0-9]+([ ._-][A-Za-z0-9]+)*\\.(?i:zspr)"))
            throw new Invalid("Use a .zspr name with 1–15 letters A–Z or digits. Separate words with a single space, dot, hyphen or underscore.");
        String name = filename.substring(0, filename.length() - 5);
        // FigureName() translates specific desktop filenames. Reserve those
        // aliases and the ASCII labels used for the empty and original entries.
        switch (name.toUpperCase(Locale.ROOT)) {
            case "ORIGINAL": case "NO FILES": case "KEINE DATEIEN": case "AUCUN FICHIER":
            case "SIN ARCHIVOS": case "NESSUN FILE": case "SEM FICHEIROS": case "GEEN BESTANDEN":
            case "LINK-BLOND": case "LINK-DUNKELBLOND": case "LINK-ROTBLOND": case "LINK-ROTBRAUN":
                throw new Invalid("This name is reserved by Look of Link. Rename the file and retry.");
            default:
                return name;
        }
    }

    // Same ASCII filename identity as LinkFigures_Id(), including its zero remap.
    static int id(String name) {
        int hash = 0x811c9dc5;
        for (int i = 0; i < name.length(); i++) hash = (hash ^ name.charAt(i)) * 16777619;
        return Math.max(1, hash & 0x7fffffff);
    }

    private static void validate(byte[] data) throws Invalid {
        ByteBuffer b = ByteBuffer.wrap(data).order(ByteOrder.LITTLE_ENDIAN);
        if (data.length < HEADER || b.getInt(0) != 0x5250535a || data[4] != 1 ||
                b.getShort(21) != 1 || b.getInt(23) != 0 || b.getShort(27) != 0)
            throw new Invalid("Choose a ZSPR version 1 player sprite.");
        // Derive both offsets from the bounded file size, never add untrusted lengths.
        int palette = data.length - PALETTE, pixels = palette - PIXELS;
        if (pixels < HEADER + 5 || b.getInt(9) != pixels || b.getShort(13) != PIXELS ||
                b.getInt(15) != palette || b.getShort(19) != PALETTE)
            throw new Invalid("Expected a complete ZSPR with 28,672 graphic bytes and 124 palette bytes.");
        int sum = 0;
        for (byte value : data) sum += value & 255;
        if (b.getShort(5) != (short) sum || b.getShort(7) != (short) ~sum)
            throw new Invalid("The sprite checksum is invalid. Try another copy.");
        metadata(b, pixels);
        for (int i = palette; i < data.length; i += 2) {
            if (b.getShort(i) < 0) throw new Invalid("The sprite needs a 15-bit colour palette.");
        }
        // SNES 4bpp. OR each row's four bitplanes to find nonzero pixel indices.
        // Individual tiles (including intentionally unused poses) may be blank.
        boolean visible = false, transparent = false;
        for (int tile = pixels; tile < palette; tile += 32) {
            for (int i = tile; i < tile + 16; i += 2) {
                int mask = (data[i] | data[i + 1] | data[i + 16] | data[i + 17]) & 255;
                visible |= mask != 0;
                transparent |= mask != 255;
            }
        }
        if (!visible || !transparent)
            throw new Invalid("The sprite needs both visible and transparent pixels.");
    }

    private static void metadata(ByteBuffer b, int end) throws Invalid {
        Invalid bad = new Invalid("The sprite has incomplete or invalid credits.");
        int p = HEADER;
        for (int field = 0; field < 2; field++) { // UTF-16LE name and author
            int start = p;
            while (p + 1 < end && b.getShort(p) != 0) {
                if (Character.isISOControl(b.getChar(p))) throw bad;
                p += 2;
            }
            if (p + 1 >= end) throw bad;
            try {
                StandardCharsets.UTF_16LE.newDecoder().decode(ByteBuffer.wrap(b.array(), start, p - start));
            } catch (CharacterCodingException malformed) {
                throw bad;
            }
            p += 2;
        }
        // Optional credit text, mandatory ASCII terminator immediately before graphics.
        for (; p < end - 1; p++) if (b.get(p) < 32 || b.get(p) > 126) throw bad;
        if (p != end - 1 || b.get(p) != 0) throw bad;
    }

    // Serialize all writers in the single launcher process, including duplicate checks.
    private static synchronized String store(Path files, String name, byte[] data, Import job) throws IOException {
        job.check();
        if (!Files.isDirectory(files, LinkOption.NOFOLLOW_LINKS)) throw new IOException("Missing private storage");
        Path dir = files.resolve("figuren");
        if (Files.notExists(dir, LinkOption.NOFOLLOW_LINKS)) Files.createDirectory(dir);
        if (!Files.isDirectory(dir, LinkOption.NOFOLLOW_LINKS)) throw new IOException("Unsafe library");
        Path stage = dir.resolve(".incoming");
        String duplicate = null;
        int count = 0;
        try (DirectoryStream<Path> entries = Files.newDirectoryStream(dir)) {
            for (Path path : entries) {
                job.check();
                if (!Files.isRegularFile(path, LinkOption.NOFOLLOW_LINKS)) throw new IOException("Unsafe entry");
                if (path.equals(stage)) continue;
                if (++count > CAPACITY) throw new IOException("Unexpected library size");
                String old = stem(path.getFileName().toString());
                if (same(path, data, job)) {
                    duplicate = old;
                } else if (old.equalsIgnoreCase(name) || id(old) == id(name)) {
                    throw new Invalid("This name conflicts with another character. Rename the file and retry.");
                }
            }
        }
        job.check();
        if (duplicate != null) return duplicate;
        if (count == CAPACITY) throw new Invalid("Look of Link already has its maximum of 31 custom characters.");

        // Discard an interrupted stage before creating a fresh file.
        Files.deleteIfExists(stage);
        try {
            Files.write(stage, data, StandardOpenOption.CREATE_NEW, StandardOpenOption.SYNC);
            if (!same(stage, data, job)) throw new IOException("Staging mismatch");
            job.publish(stage, dir.resolve(name + ".zspr"));
            return name;
        } finally {
            // A failed move may leave a stage. Preserve the original error if cleanup fails.
            try { Files.deleteIfExists(stage); } catch (IOException | SecurityException ignored) {}
        }
    }

    private static boolean same(Path path, byte[] data, Import job) throws IOException {
        try (InputStream in = Files.newInputStream(path, LinkOption.NOFOLLOW_LINKS)) {
            return Arrays.equals(data, job.read(in));
        }
    }
}
