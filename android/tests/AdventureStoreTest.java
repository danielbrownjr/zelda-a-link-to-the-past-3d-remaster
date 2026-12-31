package com.danielbrownjr.pockethyrule;

import java.io.IOException;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.Arrays;

/** Exercises private-directory migration with temporary synthetic saves. */
public final class AdventureStoreTest {
    private static void require(boolean expected, String condition) {
        if (!expected) throw new AssertionError(condition);
    }

    private static void expectFailure(Path files) throws IOException {
        try {
            AdventureStore.prepare(files.toFile());
            throw new AssertionError("unsafe migration was accepted");
        } catch (IOException expected) {
            require(!AdventureStore.hasSave(files.toFile()), "unsafe save shown");
        }
    }

    private static void firstLaunch(Path work) throws IOException {
        Path files = Files.createTempDirectory(work, "first-");
        Path profile = files.resolve("adventures/vanilla");
        require(!AdventureStore.hasSave(files.toFile()), "save before first launch");
        AdventureStore.prepare(files.toFile());
        require(Files.isDirectory(profile.resolve("saves")), "missing save directory");
        String metadata = Files.readString(profile.resolve("adventure.json"));
        require(metadata.contains("\"id\":\"vanilla\"") && metadata.contains("\"schemaVersion\":1"),
                "missing vanilla metadata");
        require(!Files.exists(files.resolve("engine")), "new profile touched shared files");
        Path sram = profile.resolve("saves/sram.dat");
        for (int length : new int[]{0, 1, 8191, 8192, 8193, 32768}) {
            Files.write(sram, new byte[length]);
            require(AdventureStore.hasSave(files.toFile()) == (length >= 8192), "SRAM length " + length);
        }
        Files.delete(sram);
        Files.createSymbolicLink(sram, Files.write(files.resolve("other"), new byte[8192]));
        expectFailure(files);
    }

    private static void migrate(Path work) throws IOException {
        Path files = Files.createTempDirectory(work, "migration-");
        Path legacy = Files.createDirectory(files.resolve("engine"));
        Path profile = files.resolve("adventures/vanilla");
        Path other = Files.createDirectories(files.resolve("adventures/other"));
        Files.writeString(other.resolve("existing"), "other profile");
        Files.createDirectories(legacy.resolve("saves/sram-recovery.1"));
        byte[] save = new byte[8192];
        Arrays.fill(save, (byte) 0x37);
        Files.write(legacy.resolve("saves/sram.dat"), save);
        String[] paths = {"saves/sram.bak", "saves/save7.sav", "saves/sram-recovery.1/sram.dat",
                "saves/hd2d_settings.txt", "saves/hd2d_time.txt", "zelda3.ini", "zelda3.user.ini"};
        for (String path : paths) Files.writeString(legacy.resolve(path), path);
        Files.writeString(legacy.resolve("zelda3_assets.dat"), "synthetic shared data");
        Files.writeString(legacy.resolve("other.ini"), "unrelated");
        Files.createDirectory(legacy.resolve("logs"));
        Path stale = Files.createDirectories(files.resolve("adventures/.vanilla-incoming/saves"));
        Files.writeString(stale.resolve("partial"), "interrupted");
        Files.createSymbolicLink(stale.resolve("outside"), other);

        AdventureStore.prepare(files.toFile());
        require(AdventureStore.hasSave(files.toFile()), "missing migrated SRAM");
        require(Arrays.equals(save, Files.readAllBytes(profile.resolve("saves/sram.dat"))), "SRAM changed");
        require(!Files.exists(stale.getParent()) && !Files.exists(profile.resolve("saves/partial")),
                "interrupted staging reused");
        for (String path : paths) {
            require(Files.readString(profile.resolve(path)).equals(path), "profile missing " + path);
            require(Files.readString(legacy.resolve(path)).equals(path), "legacy changed " + path);
        }
        for (String path : new String[]{"zelda3_assets.dat", "other.ini", "logs"}) {
            require(!Files.exists(profile.resolve(path)), "unrelated file migrated " + path);
        }

        Files.writeString(profile.resolve("adventure.json"), "new metadata");
        Files.writeString(profile.resolve("saves/save7.sav"), "new snapshot");
        Files.delete(profile.resolve("saves/sram.dat"));
        AdventureStore.prepare(files.toFile());
        require(!AdventureStore.hasSave(files.toFile()), "resurrected stale SRAM");
        require(Arrays.equals(save, Files.readAllBytes(legacy.resolve("saves/sram.dat"))), "legacy SRAM changed");
        require(Files.readString(profile.resolve("adventure.json")).equals("new metadata"), "metadata overwritten");
        require(Files.readString(profile.resolve("saves/save7.sav")).equals("new snapshot"), "snapshot overwritten");
        require(Files.readString(legacy.resolve("saves/save7.sav")).equals("saves/save7.sav"), "aliased save");
        require(Files.readString(other.resolve("existing")).equals("other profile"), "other profile touched");
    }

    private static void failureAndRetry(Path work) throws IOException {
        Path files = Files.createTempDirectory(work, "retry-");
        Path saves = Files.createDirectories(files.resolve("engine/saves"));
        Files.write(saves.resolve("sram.dat"), new byte[8192]);
        Path external = Files.writeString(files.resolve("outside"), "untouched");
        Path invalid = Files.createSymbolicLink(files.resolve("engine/zelda3.user.ini"), external);
        expectFailure(files);
        require(!Files.exists(files.resolve("adventures/vanilla")), "partial profile installed");
        require(!Files.exists(files.resolve("adventures/.vanilla-incoming")), "partial migration left behind");
        Files.delete(invalid);
        Path nested = Files.createSymbolicLink(saves.resolve("other"), external);
        expectFailure(files);
        Files.delete(nested);
        AdventureStore.prepare(files.toFile());
        require(AdventureStore.hasSave(files.toFile()), "retry failed");
        require(Files.readString(external).equals("untouched"), "followed external link");
    }

    public static void main(String[] args) throws IOException {
        Path work = Path.of(args[0]);
        firstLaunch(work);
        migrate(work);
        failureAndRetry(work);
        for (String name : new String[]{"engine", "engine/saves", "adventures", "adventures/vanilla",
                "adventures/.vanilla-incoming", "adventures/vanilla/saves"}) {
            Path files = Files.createTempDirectory(work, "link-");
            Path link = files.resolve(name);
            Files.createDirectories(link.getParent());
            Path outside = Files.createDirectory(files.resolve("external"));
            Files.write(outside.resolve("sram.dat"), new byte[8192]);
            Files.createSymbolicLink(link, outside);
            expectFailure(files);
            require(Files.isSymbolicLink(link) && Files.exists(outside.resolve("sram.dat")), "followed " + name);
        }
        System.out.println("PASS vanilla creation, legacy migration, preservation, retry and save detection");
    }
}
