package com.danielbrownjr.pockethyrule;

import java.io.ByteArrayInputStream;
import java.io.FilterInputStream;
import java.io.IOException;
import java.io.InputStream;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.file.FileSystemException;
import java.nio.file.Files;
import java.nio.file.LinkOption;
import java.nio.file.NoSuchFileException;
import java.nio.file.Path;
import java.nio.file.attribute.PosixFilePermissions;
import java.security.MessageDigest;
import java.util.Arrays;
import java.util.HexFormat;
import java.util.concurrent.FutureTask;
import java.util.concurrent.TimeUnit;

public final class CharacterSpritesTest {
    private static final byte[] WREN = ZsprFixture.create(2);

    private static void require(boolean ok, String reason) {
        if (!ok) throw new AssertionError(reason);
    }

    private static String install(Path root, String name, byte[] bytes) throws IOException {
        return CharacterSprites.install(root.toFile(), name, new ByteArrayInputStream(bytes));
    }

    private static void fixtures(Path work) throws Exception {
        String input = System.getenv("HYRULE_TEST_ZSPR"), output = System.getenv("EXPORT_SPRITES");
        if (input == null) {
            require(output == null, "EXPORT_SPRITES requires HYRULE_TEST_ZSPR");
            System.out.println("SKIP private ZSPR fixture (set HYRULE_TEST_ZSPR)");
            return;
        }
        Path source = Path.of(input);
        require(Files.size(source) <= 33000, "Fixture is too large");
        byte[] sprite = Files.readAllBytes(source);
        String digest = HexFormat.of().formatHex(MessageDigest.getInstance("SHA-256").digest(sprite));
        require(digest.equals(System.getenv("HYRULE_TEST_ZSPR_SHA256")), "Private fixture digest mismatch");
        String file = source.getFileName().toString(), name = file.substring(0, file.length() - 5);
        Path root = output == null ? work.resolve("principal") : Path.of(output);
        if (Files.notExists(root)) Files.createDirectory(root);
        try (var entries = Files.list(root)) {
            require(entries.findAny().isEmpty(), "Use an empty fixture destination");
        }
        require(name.equals(install(root, file, sprite)), "Private fixture name");
        require("Wren".equals(install(root, "Wren.zspr", WREN)), "Wren name");
        require(name.equals(install(root, "Renamed.zspr", sprite)), "Stable private fixture");
        require(Arrays.equals(Files.readAllBytes(root.resolve("figuren/" + name + ".zspr")), sprite), "Private bytes");
        require(Arrays.equals(Files.readAllBytes(root.resolve("figuren/Wren.zspr")), WREN), "Wren bytes");
        System.out.println("PASS " + file + " " + sprite.length + " bytes " + digest + ", synthetic Wren, readback, reimport");
    }

    private interface Attempt { void run() throws IOException; }

    private static void reject(String reason, Attempt attempt) {
        try {
            attempt.run();
            throw new AssertionError("Accepted " + reason);
        } catch (CharacterSprites.Invalid expected) {
            require(!expected.getMessage().isEmpty(), reason);
        } catch (IOException unrelated) {
            throw new AssertionError("Unrelated I/O for " + reason, unrelated);
        }
    }

    private static void ioError(String reason, Attempt attempt) {
        try {
            attempt.run();
            throw new AssertionError("Expected I/O failure for " + reason);
        } catch (CharacterSprites.Invalid unrelated) {
            throw new AssertionError("Valid input misclassified for " + reason, unrelated);
        } catch (IOException expected) {
            // Provider failure, cancellation or filesystem error.
        }
    }

    private static void corrupt(Path root, String reason, java.util.function.Consumer<ByteBuffer> mutate) {
        byte[] data = WREN.clone();
        mutate.accept(ByteBuffer.wrap(data).order(ByteOrder.LITTLE_ENDIAN));
        ZsprFixture.checksum(data); // A bad checksum must not mask a missing format check.
        reject(reason, () -> install(root, "Wren.zspr", data));
    }

    private static void validation(Path root) throws IOException {
        Files.createDirectory(root);
        int palette = WREN.length - 124, pixels = palette - 0x7000;
        for (int n : new int[]{0, 4, 28, 29, pixels, palette, WREN.length - 1, WREN.length + 1}) {
            byte[] data = Arrays.copyOf(WREN, n);
            if (n > 8) ZsprFixture.checksum(data);
            reject("length " + n, () -> install(root, "Wren.zspr", data));
        }
        corrupt(root, "magic", b -> b.put(0, (byte) 'X'));
        corrupt(root, "version", b -> b.put(4, (byte) 2));
        corrupt(root, "type", b -> b.putShort(21, (short) 257));
        corrupt(root, "reserved", b -> b.put(28, (byte) 1));
        corrupt(root, "graphics length", b -> b.putShort(13, (short) 0x6fff));
        corrupt(root, "missing gloves", b -> b.putShort(19, (short) 120));
        corrupt(root, "oversized palette", b -> b.putShort(19, (short) 126));
        corrupt(root, "unsigned graphics offset", b -> b.putInt(9, -1));
        corrupt(root, "unsigned palette offset", b -> b.putInt(15, Integer.MIN_VALUE));
        corrupt(root, "graphics in header", b -> b.putInt(9, 13));
        corrupt(root, "palette overlap", b -> b.putInt(15, palette - 1));
        corrupt(root, "graphics overlap", b -> b.putInt(9, pixels + 1));
        corrupt(root, "malformed UTF-16", b -> b.putShort(29, (short) 0xd800));
        corrupt(root, "unterminated name", b -> b.putShort(37, (short) 65));
        corrupt(root, "non-ASCII credits", b -> b.put(pixels - 2, (byte) 0xff));
        corrupt(root, "truncated credits", b -> b.put(pixels - 1, (byte) 65));
        corrupt(root, "extra metadata", b -> b.put(pixels - 2, (byte) 0));
        corrupt(root, "invalid glove", b -> b.putShort(palette + 122, (short) 0x8000));
        corrupt(root, "invalid mail", b -> b.putShort(palette, (short) 0xffff));
        corrupt(root, "transparent", b -> Arrays.fill(b.array(), pixels, palette, (byte) 0));
        corrupt(root, "opaque", b -> {
            for (int tile = pixels; tile < palette; tile += 32) {
                for (int row = tile; row < tile + 16; row += 2) b.put(row + 17, (byte) 255);
            }
        });
        byte[] badSum = WREN.clone();
        badSum[pixels + 7] ^= 1;
        reject("bad checksum", () -> install(root, "Wren.zspr", badSum));
        byte[] badPair = WREN.clone();
        badPair[7] ^= 1;
        badPair[pixels + 8] += WREN[7] - badPair[7]; // Keep sum unchanged.
        reject("bad complement", () -> install(root, "Wren.zspr", badPair));
        require(Files.notExists(root.resolve("figuren")), "Rejected files changed private storage");

        // Both empty author fields and intentionally blank tiles are valid.
        byte[] sparse = WREN.clone();
        Arrays.fill(sparse, pixels, pixels + 32, (byte) 0);
        Arrays.fill(sparse, 29, pixels - 5, (byte) 65);
        Arrays.fill(sparse, pixels - 5, pixels, (byte) 0);
        ZsprFixture.checksum(sparse);
        require("Sparse".equals(install(root, "Sparse.zspr", sparse)), "empty tile / optional credits");
        System.out.println("PASS header, offsets, lengths, checksum and complement, metadata, BGR555, 4bpp");
    }

    private static void streams(Path root) throws IOException {
        Files.createDirectory(root);
        ioError("unavailable", () -> CharacterSprites.install(root.toFile(), "Wren.zspr", null));
        InputStream failed = new FilterInputStream(new ByteArrayInputStream(WREN)) {
            @Override public int read(byte[] b, int off, int len) throws IOException {
                if (off != 0) throw new IOException("Disconnected");
                return super.read(b, off, 10);
            }
        };
        ioError("read", () -> CharacterSprites.install(root.toFile(), "Wren.zspr", failed));
        InputStream noProgress = new ByteArrayInputStream(WREN) {
            @Override public int read(byte[] b, int off, int len) { return 0; }
        };
        ioError("no progress", () -> CharacterSprites.install(root.toFile(), "Wren.zspr", noProgress));
        InputStream badClose = new ByteArrayInputStream(WREN) {
            @Override public void close() throws IOException { throw new IOException("provider close"); }
        };
        ioError("close", () -> CharacterSprites.install(root.toFile(), "Wren.zspr", badClose));
        var large = new ByteArrayInputStream(new byte[100000]) {
            int consumed() { return pos; }
        };
        reject("oversize", () -> CharacterSprites.install(root.toFile(), "Wren.zspr", large));
        require(large.consumed() == 29 + 4096 + 0x7000 + 124 + 1, "read beyond one overflow byte");
        var job = new CharacterSprites.Import();
        InputStream cancelAtClose = new ByteArrayInputStream(WREN) {
            @Override public void close() { require(job.cancel(), "commit before close"); }
        };
        ioError("cancel before commit", () -> job.install(root.toFile(), "Wren.zspr", cancelAtClose));
        ioError("already cancelled", () -> job.install(root.toFile(), "Wren.zspr", new ByteArrayInputStream(WREN)));
        Thread.currentThread().interrupt();
        try {
            ioError("interrupted", () -> install(root, "Wren.zspr", WREN));
        } finally {
            Thread.interrupted();
        }
        require(Files.notExists(root.resolve("figuren")), "I/O error or cancellation published data");
        var ok = new CharacterSprites.Import();
        InputStream fragments = new ByteArrayInputStream(WREN) {
            @Override public int read(byte[] b, int off, int len) { return super.read(b, off, Math.min(7, len)); }
        };
        require("Wren".equals(ok.install(root.toFile(), "Wren.zspr", fragments)), "fragmented input");
        require(!ok.cancel(), "late cancel reported success");
        System.out.println("PASS bounded provider reads, disconnect, close failure, cancellation, interrupt, fragments");
    }

    private static long count(Path dir) throws IOException {
        try (var files = Files.list(dir)) { return files.count(); }
    }

    private static void identity(Path root) throws IOException {
        Files.createDirectory(root);
        for (String bad : new String[]{null, "", "Wren", ".zspr", "Wren.zip", "Wren.zspr.exe",
                "../Wren.zspr", "a/b.zspr", "a\\b.zspr", "a..b.zspr", "-bad.zspr", "bad .zspr",
                "bad  name.zspr", "bad\u0000name.zspr", "bad\u202ename.zspr", "0123456789012345.zspr",
                "Original.zspr", "NO FILES.zspr", "Link-blond.zspr"}) {
            reject("unsafe name", () -> install(root, bad, WREN));
        }
        require(count(root) == 0, "invalid names touched storage");
        require(CharacterSprites.id("Wren") == 1912446303, "native identity");
        require("Wren".equals(install(root, "Wren.ZsPr", WREN)), "suffix normalization");
        Path dir = root.resolve("figuren"), installed = dir.resolve("Wren.zspr");
        byte[] other = ZsprFixture.create(3);
        reject("exact conflict", () -> install(root, "Wren.zspr", other));
        reject("case conflict", () -> install(root, "WREN.zspr", other));
        require("Wren".equals(install(root, "wren.zspr", WREN)), "case-only duplicate");
        require("Wren".equals(install(root, "Alias.zspr", WREN)), "duplicate became a second file");
        reject("malformed after success", () -> install(root, "Wren.zspr", new byte[8]));
        require(count(dir) == 1 && Arrays.equals(Files.readAllBytes(installed), WREN), "clobbered original");
        require(CharacterSprites.id("costarring") == CharacterSprites.id("liquid"), "native ID fixture");
        install(root, "costarring.zspr", other);
        reject("native ID collision", () -> install(root, "liquid.zspr", ZsprFixture.create(4)));
        install(root, "A-B_C D.1234567.zspr", ZsprFixture.create(4));
        for (int i = 5; i <= 32; i++) install(root, "Bird" + i + ".zspr", ZsprFixture.create(i));
        reject("over capacity", () -> install(root, "Overflow.zspr", ZsprFixture.create(33)));
        require("Wren".equals(install(root, "Copy.zspr", WREN)), "duplicate at capacity");
        require(count(dir) == 31, "capacity");
        System.out.println("PASS filename policy, case and native ID conflicts, stable duplicates, 31-file limit");
    }

    private static void recovery(Path root) throws IOException {
        Files.createDirectory(root);
        Path dir = root.resolve("figuren"), stage = dir.resolve(".incoming");
        Path protectedFile = Files.write(root.resolve("protected"), WREN);
        Files.createSymbolicLink(dir, root);
        ioError("library symlink", () -> install(root, "Wren.zspr", WREN));
        Files.delete(dir);
        Files.createDirectory(dir);
        for (Path link : new Path[]{dir.resolve("Wren.zspr"), stage}) {
            Files.createSymbolicLink(link, protectedFile);
            ioError("entry symlink", () -> install(root, "Wren.zspr", WREN));
            require(Files.isSymbolicLink(link), "deleted unknown link");
            Files.delete(link);
        }
        require(Arrays.equals(Files.readAllBytes(protectedFile), WREN), "followed link");
        Files.createDirectory(stage);
        ioError("blocked stage", () -> install(root, "Wren.zspr", WREN));
        Files.delete(stage);
        var mode = Files.getPosixFilePermissions(dir);
        try {
            Files.setPosixFilePermissions(dir, PosixFilePermissions.fromString("r-x------"));
            if (!Files.isWritable(dir))
                ioError("read-only library", () -> install(root, "Wren.zspr", WREN));
            else System.out.println("SKIP read-only directory test (privileged account)");
        } finally {
            Files.setPosixFilePermissions(dir, mode);
        }
        require(count(dir) == 0, "failed write left a file");
        Files.write(stage, new byte[13]); // Process killed while writing.
        install(root, "Wren.zspr", WREN);
        Path installed = dir.resolve("Wren.zspr");
        // Older builds could leave a second link after publication. Keep that
        // recovery check where supported and also allow link-denied hosts.
        try {
            Files.createLink(stage, installed);
        } catch (UnsupportedOperationException | FileSystemException unavailable) {
            System.out.println("SKIP legacy hard-link fixture, testing a complete unpublished stage");
            Files.write(stage, WREN);
        }
        install(root, "Another.zspr", ZsprFixture.create(3));
        require(count(dir) == 2 && Files.notExists(stage), "stale stage");
        require(Arrays.equals(Files.readAllBytes(installed), WREN), "damaged committed inode");
        System.out.println("PASS link and storage failures, partial stage, restart after atomic publication");
    }

    private enum Boundary { FILE, DANGLING_LINK, CANCEL, INTERRUPT, MISSING_STAGE }

    private static void publication(Path root, Boundary fault) throws Exception {
        Files.createDirectory(root);
        install(root, "Existing.zspr", WREN);
        Path dir = root.resolve("figuren"), stage = dir.resolve(".incoming"), target = dir.resolve("New.zspr");
        var job = new CharacterSprites.Import();
        byte[] other = ZsprFixture.create(3);
        var task = new FutureTask<IOException>(() -> {
            try {
                job.install(root.toFile(), "New.zspr", new ByteArrayInputStream(other));
                throw new AssertionError("Unexpected publication for " + fault);
            } catch (IOException expected) {
                return expected;
            }
        });
        Thread writer = new Thread(task);
        // Hold the publication monitor until the real installer has finished
        // its inventory and readback. No timing guesses or production hooks.
        synchronized (job) {
            writer.start();
            long deadline = System.nanoTime() + TimeUnit.SECONDS.toNanos(10);
            while (writer.getState() != Thread.State.BLOCKED ||
                    Arrays.stream(writer.getStackTrace()).noneMatch(f -> f.getMethodName().equals("publish"))) {
                require(!task.isDone() && System.nanoTime() < deadline, "did not reach publication");
                writer.join(5);
            }
            require(Arrays.equals(Files.readAllBytes(stage), other), "staged bytes");
            switch (fault) {
                case FILE -> Files.write(target, WREN);
                case DANGLING_LINK -> Files.createSymbolicLink(target, Path.of("absent"));
                case CANCEL -> require(job.cancel(), "cancel refused before move");
                case INTERRUPT -> writer.interrupt();
                case MISSING_STAGE -> Files.delete(stage);
            }
        }
        IOException error = task.get(10, TimeUnit.SECONDS);
        require(!(error instanceof CharacterSprites.Invalid) && job.cancel(), "reported committed or invalid");
        require(Files.notExists(stage, LinkOption.NOFOLLOW_LINKS), "abandoned stage");
        require(Arrays.equals(Files.readAllBytes(dir.resolve("Existing.zspr")), WREN), "old sprite changed");
        if (fault == Boundary.FILE)
            require(Arrays.equals(Files.readAllBytes(target), WREN), "late destination replaced");
        else if (fault == Boundary.DANGLING_LINK)
            require(Files.readSymbolicLink(target).equals(Path.of("absent")), "dangling link replaced");
        else
            require(Files.notExists(target, LinkOption.NOFOLLOW_LINKS), "published after failure");
        if (fault == Boundary.MISSING_STAGE) {
            require(error instanceof NoSuchFileException, "expected move failure");
            require("New".equals(install(root, "New.zspr", other)), "retry after failed move");
            require(Arrays.equals(Files.readAllBytes(target), other), "retry bytes");
        }
        System.out.println("PASS publication boundary " + fault);
    }

    private static void isolation(Path root) throws IOException {
        Files.createDirectory(root);
        String[] profiles = {"vanilla", "qa-field", "qa-routes"};
        String[] files = {"sram.dat", "hd2d_settings.txt", "save0.sav"};
        for (String profile : profiles) {
            Path saves = Files.createDirectories(root.resolve("adventures/" + profile + "/saves"));
            for (String file : files) Files.writeString(saves.resolve(file), profile + file);
        }
        install(root, "Wren.zspr", WREN);
        for (String profile : profiles) {
            Path adventure = root.resolve("adventures/" + profile);
            require(count(adventure) == 1, "wrote an adventure copy");
            for (String file : files) {
                require(Files.readString(adventure.resolve("saves/" + file)).equals(profile + file),
                        "changed " + profile + "/" + file);
            }
        }
        System.out.println("PASS one library, untouched vanilla and both laboratory save/settings sentinels");
    }

    public static void main(String[] args) throws Exception {
        Path work = Path.of(args[0]);
        fixtures(work);
        validation(work.resolve("validation"));
        streams(work.resolve("streams"));
        identity(work.resolve("identity"));
        recovery(work.resolve("recovery"));
        for (Boundary fault : Boundary.values()) publication(work.resolve(fault.name()), fault);
        isolation(work.resolve("isolation"));
    }
}
