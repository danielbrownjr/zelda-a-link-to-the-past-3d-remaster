package com.danielbrownjr.pockethyrule;

import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.nio.channels.FileChannel;
import java.nio.charset.StandardCharsets;
import java.nio.file.DirectoryIteratorException;
import java.nio.file.DirectoryStream;
import java.nio.file.FileVisitResult;
import java.nio.file.Files;
import java.nio.file.LinkOption;
import java.nio.file.NoSuchFileException;
import java.nio.file.Path;
import java.nio.file.SimpleFileVisitor;
import java.nio.file.StandardCopyOption;
import java.nio.file.StandardOpenOption;
import java.nio.file.attribute.BasicFileAttributes;

/** The launcher creates the native working directory before starting the engine process. */
final class AdventureStore {
    private static final String VANILLA = "vanilla";
    private static final String METADATA =
            "{\"schemaVersion\":1,\"id\":\"vanilla\",\"kind\":\"vanilla\",\"name\":\"Vanilla\"}\n";

    private AdventureStore() {}

    static synchronized void prepare(File filesDir) throws IOException {
        Path files = filesDir.toPath();
        if (!directoryExists(files)) throw new IOException("Application storage is unavailable");
        Path adventures = files.resolve("adventures");
        if (!directoryExists(adventures)) Files.createDirectory(adventures);

        // Only this dedicated staging directory can be discarded after an interrupted migration.
        Path stage = adventures.resolve(".vanilla-incoming");
        if (directoryExists(stage)) discard(stage);
        Path profile = adventures.resolve(VANILLA);
        if (directoryExists(profile)) {
            checkOrCopyTree(profile, null);
            return;
        }

        Files.createDirectory(stage);
        boolean published = false;
        try {
            Path legacy = files.resolve("engine");
            Path saves = stage.resolve("saves");
            if (directoryExists(legacy)) {
                if (directoryExists(legacy.resolve("saves"))) {
                    checkOrCopyTree(legacy.resolve("saves"), saves);
                }
                try (DirectoryStream<Path> configs = Files.newDirectoryStream(legacy, "zelda3*.ini")) {
                    for (Path config : configs) {
                        copyFile(config, stage.resolve(config.getFileName()),
                                Files.readAttributes(config, BasicFileAttributes.class, LinkOption.NOFOLLOW_LINKS));
                    }
                } catch (DirectoryIteratorException error) {
                    throw error.getCause();
                }
            }
            if (!directoryExists(saves)) Files.createDirectory(saves);
            Files.write(stage.resolve("adventure.json"), METADATA.getBytes(StandardCharsets.UTF_8),
                    StandardOpenOption.CREATE_NEW, StandardOpenOption.SYNC);
            if (directoryExists(profile)) throw new IOException("Adventure already exists");
            Files.move(stage, profile, StandardCopyOption.ATOMIC_MOVE);
            published = true;
        } finally {
            if (!published) discard(stage);
        }
    }

    static boolean hasSave(File filesDir) {
        Path parent = filesDir.toPath();
        try {
            for (String name : new String[]{"adventures", VANILLA, "saves", "sram.dat"}) {
                if (!directoryExists(parent)) return false;
                parent = parent.resolve(name);
            }
            BasicFileAttributes sram = Files.readAttributes(parent, BasicFileAttributes.class,
                    LinkOption.NOFOLLOW_LINKS);
            // ZeldaReadSram consumes the first 8192 bytes, including from padded files.
            return sram.isRegularFile() && sram.size() >= 8192 && Files.isReadable(parent);
        } catch (IOException | SecurityException error) {
            return false;
        }
    }

    private static boolean directoryExists(Path path) throws IOException {
        try {
            if (!Files.readAttributes(path, BasicFileAttributes.class, LinkOption.NOFOLLOW_LINKS).isDirectory())
                throw new IOException("Expected a private directory");
            return true;
        } catch (NoSuchFileException missing) {
            return false;
        }
    }

    // A null destination checks an existing adventure without modifying it.
    private static void checkOrCopyTree(Path source, Path destination) throws IOException {
        Files.walkFileTree(source, new SimpleFileVisitor<Path>() {
            @Override
            public FileVisitResult preVisitDirectory(Path dir, BasicFileAttributes attrs) throws IOException {
                if (destination != null) Files.createDirectory(destination.resolve(source.relativize(dir)));
                return FileVisitResult.CONTINUE;
            }

            @Override
            public FileVisitResult visitFile(Path file, BasicFileAttributes attrs) throws IOException {
                if (!attrs.isRegularFile()) throw new IOException("Unexpected adventure entry");
                if (destination != null) copyFile(file, destination.resolve(source.relativize(file)), attrs);
                return FileVisitResult.CONTINUE;
            }
        });
    }

    private static void copyFile(Path file, Path destination, BasicFileAttributes attrs) throws IOException {
        if (!attrs.isRegularFile()) throw new IOException("Expected a regular file");
        try (InputStream in = Files.newInputStream(file, LinkOption.NOFOLLOW_LINKS)) {
            if (Files.copy(in, destination) != attrs.size()) throw new IOException("Incomplete profile copy");
        }
        try (FileChannel copy = FileChannel.open(destination, StandardOpenOption.WRITE)) {
            copy.force(true);
        }
    }

    private static void discard(Path stage) throws IOException {
        Files.walkFileTree(stage, new SimpleFileVisitor<Path>() {
            @Override
            public FileVisitResult visitFile(Path file, BasicFileAttributes attrs) throws IOException {
                Files.delete(file);
                return FileVisitResult.CONTINUE;
            }

            @Override
            public FileVisitResult postVisitDirectory(Path dir, IOException error) throws IOException {
                if (error != null) throw error;
                Files.delete(dir);
                return FileVisitResult.CONTINUE;
            }
        });
    }
}
