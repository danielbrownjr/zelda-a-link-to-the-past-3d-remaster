package com.danielbrownjr.pockethyrule;

import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.math.BigInteger;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.LinkOption;
import java.nio.file.Path;
import java.nio.file.StandardCopyOption;
import java.nio.file.StandardOpenOption;
import java.security.MessageDigest;
import java.security.NoSuchAlgorithmException;
import java.util.Arrays;
import java.util.Locale;

/** Fixed QA-01 identities. No document-supplied name or destination enters storage. */
enum LabBank {
    FIELD("qa-field", "Field Tests", 3,
          "8c0b24de7b0aca33f798eb179d54c530f46f274a06f0ac4682af916c8417f24d"),
    ROUTES("qa-routes", "Graphical Routes", 2,
           "7171c065ea2991ad5b857b3ce831ba2444c3234066a6ea7db97b085903307b46");

    static final int SIZE = 8192;
    private static final int SLOT = 0x500, MIRROR = 3 * SLOT;
    final String id, title;
    private final String digest;
    private final int occupied;

    LabBank(String id, String title, int occupied, String digest) {
        this.id = id;
        this.title = title;
        this.occupied = occupied;
        this.digest = digest;
    }

    static LabBank named(String id) {
        for (LabBank bank : values()) if (bank.id.equals(id)) return bank;
        return null;
    }

    // Pins the source of this adventure. Gameplay is free to update its own SRAM.
    byte[] metadata() {
        return ("{\"schemaVersion\":1,\"kind\":\"qa-01\",\"id\":\"" + id +
                "\",\"sha256\":\"" + digest + "\"}\n").getBytes(StandardCharsets.US_ASCII);
    }

    private static int word(byte[] data, int at) {
        return (data[at] & 255) | (data[at + 1] & 255) << 8;
    }

    static LabBank identify(byte[] data) throws IOException {
        if (data.length != SIZE) throw new IOException("Expected exactly 8,192 bytes.");
        int used = 0;
        for (int base = 0; base < MIRROR; base += SLOT) {
            int sum = 0;
            boolean blank = true;
            for (int pos = base; pos < base + SLOT; pos += 2) {
                int value = word(data, pos);
                if (value != word(data, MIRROR + pos))
                    throw new IOException("Recovery copy mismatch.");
                if (value != 0) blank = false;
                sum += value;
            }
            if (blank) continue;
            if (base != used * SLOT || word(data, base + 0x3e5) != 0x55aa)
                throw new IOException("Invalid file order or marker.");
            if ((sum & 0xffff) != 0x5a5a) throw new IOException("Save checksum mismatch.");
            used++;
        }
        // Also pins every slot label, unused byte, reserved tail and selector.
        try {
            byte[] hash = MessageDigest.getInstance("SHA-256").digest(data);
            String hex = String.format(Locale.ROOT, "%064x", new BigInteger(1, hash));
            for (LabBank bank : values())
                if (bank.occupied == used && bank.digest.equals(hex)) return bank;
        } catch (NoSuchAlgorithmException unavailable) {
            throw new IOException("Cannot verify QA-01 identity.");
        }
        throw new IOException("Expected an unchanged Field Tests or Graphical Routes bank.");
    }

    private static boolean directory(Path path) {
        return Files.isDirectory(path, LinkOption.NOFOLLOW_LINKS);
    }

    boolean ready(File files) {
        Path root = files.toPath().resolve("adventures");
        Path profile = root.resolve(id);
        Path saves = profile.resolve("saves");
        Path data = saves.resolve("sram.dat");
        Path identity = profile.resolve("adventure.json");
        byte[] meta = metadata();
        try {
            return directory(root) && directory(profile) && directory(saves) &&
                    Files.isRegularFile(data, LinkOption.NOFOLLOW_LINKS) && Files.size(data) == SIZE &&
                    Files.isRegularFile(identity, LinkOption.NOFOLLOW_LINKS) &&
                    Files.size(identity) == meta.length && Arrays.equals(meta, Files.readAllBytes(identity));
        } catch (IOException | SecurityException unavailable) {
            return false;
        }
    }

    interface Source { InputStream open() throws IOException; }

    // Cancellation and publication have a single ordering, even when Back is
    // delivered while the worker is finishing a write or opening a provider.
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

        String run(File files, Source source) {
            String error = "Could not read the document. Choose a local copy.";
            try {
                check();
                byte[] data = new byte[SIZE];
                try (InputStream in = source.open()) {
                    if (in == null) return error;
                    int offset = 0;
                    while (offset < SIZE) {
                        check();
                        int count = in.read(data, offset, SIZE - offset);
                        if (count <= 0) break;
                        offset += count;
                    }
                    check();
                    if (offset != SIZE || in.read() != -1)
                        return "Choose one unpacked QA-01 sram.dat file of exactly 8,192 bytes.";
                }
                check();
                LabBank bank;
                try {
                    bank = identify(data);
                } catch (IOException invalid) {
                    return invalid.getMessage() + " Use an original QA-01 file.";
                }
                error = "Cannot install the bank. Check private storage and retry.";
                return bank.install(files, data, this);
            } catch (IOException | RuntimeException failure) {
                return cancelled ? "Import cancelled. No bank installed." : error;
            }
        }

        synchronized void publish(Path stage, Path destination) throws IOException {
            check();
            // The app has a single launcher process. All installs hold the same
            // class lock. Never request replacement, even for an empty directory.
            if (!Files.notExists(destination, LinkOption.NOFOLLOW_LINKS))
                throw new IOException("Destination exists");
            Files.move(stage, destination, StandardCopyOption.ATOMIC_MOVE);
            committed = true;
        }
    }

    private String install(File files, byte[] data, Import job) throws IOException {
        synchronized (LabBank.class) {
            job.check();
            Path root = files.toPath().resolve("adventures");
            if (!directory(root)) throw new IOException("Adventure storage unavailable");
            Path target = root.resolve(id);
            if (!Files.notExists(target, LinkOption.NOFOLLOW_LINKS))
                return title + " already exists. Nothing replaced.";
            Path stage = root.resolve(".qa-01-incoming");
            clearStage(stage);
            Files.createDirectory(stage);
            try {
                Path saves = Files.createDirectory(stage.resolve("saves"));
                Path save = saves.resolve("sram.dat");
                Files.write(save, data, StandardOpenOption.CREATE_NEW, StandardOpenOption.SYNC);
                if (identify(Files.readAllBytes(save)) != this) throw new IOException("Staging mismatch");
                Files.write(stage.resolve("adventure.json"), metadata(),
                        StandardOpenOption.CREATE_NEW, StandardOpenOption.SYNC);
                job.publish(stage, target);
                return title + " installed. Original game data and vanilla are unchanged.";
            } finally {
                if (directory(stage)) clearStage(stage);
            }
        }
    }

    // A terminated process may leave this one unpublished tree. Never follow
    // links or recursively erase unknown files, even in the staging directory.
    private static void clearStage(Path stage) throws IOException {
        if (!directory(stage)) return;
        Path saves = stage.resolve("saves");
        if (directory(saves)) {
            Files.deleteIfExists(saves.resolve("sram.dat"));
            Files.delete(saves);
        }
        Files.deleteIfExists(stage.resolve("adventure.json"));
        Files.delete(stage);
    }
}
