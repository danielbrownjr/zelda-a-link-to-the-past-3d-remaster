package com.danielbrownjr.pockethyrule;

import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.io.OutputStream;
import java.math.BigInteger;
import java.nio.channels.FileChannel;
import java.nio.file.DirectoryStream;
import java.nio.file.Files;
import java.nio.file.LinkOption;
import java.nio.file.Path;
import java.nio.file.StandardCopyOption;
import java.nio.file.StandardOpenOption;
import java.security.MessageDigest;
import java.util.Locale;
import java.util.function.Consumer;

/** One launcher worker at a time, including across activity recreation. */
final class GameImport {
    enum Stage { READING, PREPARING, VALIDATING, INSTALLING }
    enum Result {
        SUCCESS, CANCELLED, INVALID_INPUT, READ_FAILED, STORAGE_FAILED,
        PREPARATION_FAILED, VALIDATION_FAILED
    }

    interface Source { InputStream open() throws IOException; }
    interface Compiler { void prepare(File stage) throws Exception; }
    interface Validator { boolean valid(File output); }

    // Match assets/util.py. This identifies the supported revision, not the source's origin.
    private static final String USA_SHA1 = "6d4f10a8b10e10dbe624cb23cf03b88bb8252973";
    private static final int GAME_SIZE = 1024 * 1024;
    private static final int HEADER_SIZE = 512;
    private static final String STAGING = ".game-import";
    private static final String DATA = "zelda3_assets.dat";

    private GameImport() {}

    static synchronized Result install(File engineRoot, Source source, Compiler compiler,
                                       Validator validator, Consumer<Stage> progress) {
        return transact(engineRoot, source, compiler, validator, progress, USA_SHA1);
    }

    private static Result transact(File engineRoot, Source source, Compiler compiler,
                                   Validator validator, Consumer<Stage> progress, String expected) {
        Result failure = Result.READ_FAILED;
        Path stage = null;
        try {
            progress.accept(Stage.READING);
            checkCancelled();
            // One extra byte detects oversized streams even when the provider has no length.
            byte[] bytes = new byte[GAME_SIZE + HEADER_SIZE + 1];
            int size = 0;
            try (InputStream input = source.open()) {
                if (input == null) return Result.READ_FAILED;
                while (size < bytes.length) {
                    checkCancelled();
                    int n = input.read(bytes, size, Math.min(65536, bytes.length - size));
                    if (n < 0) break;
                    if (n == 0) return Result.READ_FAILED;
                    size += n;
                }
            }
            checkCancelled();
            int offset = size - GAME_SIZE;
            if (offset != 0 && offset != HEADER_SIZE) return Result.INVALID_INPUT;
            MessageDigest sha1 = MessageDigest.getInstance("SHA-1");
            sha1.update(bytes, offset, GAME_SIZE);
            String fingerprint = String.format(Locale.ROOT, "%040x", new BigInteger(1, sha1.digest()));
            if (!expected.equals(fingerprint)) return Result.INVALID_INPUT;

            failure = Result.STORAGE_FAILED;
            Path root = engineRoot.toPath();
            Files.createDirectories(root);
            cleanup(engineRoot);
            stage = Files.createDirectory(root.resolve(STAGING));
            try (OutputStream input = Files.newOutputStream(stage.resolve("input.sfc"),
                    StandardOpenOption.CREATE_NEW)) {
                input.write(bytes, offset, GAME_SIZE);
            }

            failure = Result.PREPARATION_FAILED;
            progress.accept(Stage.PREPARING);
            checkCancelled();
            compiler.prepare(stage.toFile());
            checkCancelled();
            failure = Result.VALIDATION_FAILED;
            progress.accept(Stage.VALIDATING);
            checkCancelled();
            Path output = stage.resolve(DATA);
            if (!Files.isRegularFile(output, LinkOption.NOFOLLOW_LINKS)) return failure;
            long length = Files.size(output);
            if (length == 0 || length > 64L * 1024 * 1024 ||
                    !validator.valid(output.toFile())) return failure;

            failure = Result.STORAGE_FAILED;
            progress.accept(Stage.INSTALLING);
            checkCancelled();
            Path installed = root.resolve(DATA);
            if (Files.exists(installed, LinkOption.NOFOLLOW_LINKS) &&
                    !Files.isRegularFile(installed, LinkOption.NOFOLLOW_LINKS)) return failure;
            try (FileChannel data = FileChannel.open(output, StandardOpenOption.WRITE)) {
                data.force(true);
            }
            checkCancelled();
            // The only operation that changes installed data. Never fall back to copying.
            Files.move(output, installed, StandardCopyOption.ATOMIC_MOVE, StandardCopyOption.REPLACE_EXISTING);
            return Result.SUCCESS;
        } catch (InterruptedException cancelled) {
            Thread.currentThread().interrupt();
            return Result.CANCELLED;
        } catch (Exception | LinkageError error) {
            return Thread.currentThread().isInterrupted() ? Result.CANCELLED : failure;
        } finally {
            if (stage != null) {
                try {
                    removeStage(stage);
                } catch (IOException | SecurityException ignored) {
                    // Startup cleanup retries an interrupted or incomplete removal.
                }
            }
        }
    }

    private static void checkCancelled() throws InterruptedException {
        if (Thread.currentThread().isInterrupted()) throw new InterruptedException();
    }

    static synchronized void cleanup(File engineRoot) throws IOException {
        Path root = engineRoot.toPath();
        if (Files.isSymbolicLink(root)) throw new IOException("Invalid engine directory");
        removeStage(root.resolve(STAGING));
    }

    private static void removeStage(Path path) throws IOException {
        if (Files.isDirectory(path, LinkOption.NOFOLLOW_LINKS)) {
            try (DirectoryStream<Path> children = Files.newDirectoryStream(path)) {
                for (Path child : children) removeStage(child);
            }
        }
        Files.deleteIfExists(path);
    }
}
