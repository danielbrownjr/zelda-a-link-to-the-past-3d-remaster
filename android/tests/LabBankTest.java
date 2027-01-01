package com.danielbrownjr.pockethyrule;

import java.io.ByteArrayInputStream;
import java.io.IOException;
import java.io.InputStream;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.Arrays;
import java.util.List;

public final class LabBankTest {
    private static void check(boolean value) {
        if (!value) throw new AssertionError();
    }

    private static void rejected(byte[] data, String text) throws IOException {
        try {
            LabBank.identify(data);
            throw new AssertionError("Accepted " + text);
        } catch (IOException error) {
            check(error.getMessage().contains(text));
        }
    }

    private static String install(Path files, byte[] data) {
        return new LabBank.Import().run(files.toFile(), () -> new ByteArrayInputStream(data));
    }

    private static void malformed(Path files) throws IOException {
        check(LabBank.named("qa-field") == LabBank.FIELD && LabBank.named("qa-routes") == LabBank.ROUTES);
        check(LabBank.named(null) == null);
        for (String id : List.of("vanilla", "qa-FIELD", "", "qa-field/../vanilla", "/qa-routes", "qa-field "))
            check(LabBank.named(id) == null);
        for (int n : new int[]{0,8191,8193}) {
            rejected(new byte[n], "8,192");
            check(install(files, new byte[n]).contains("8,192"));
        }
        // A valid slot checksum and marker alone cannot authorize publication.
        byte[] data = new byte[8192];
        data[0] = 1;
        rejected(data,"Recovery");
        data[0xf00] = 1;
        rejected(data,"marker");
        data[0] = data[0xf00] = 0;
        data[0x3e5] = data[0x12e5] = (byte)0xaa;
        data[0x3e6] = data[0x12e6] = 0x55;
        rejected(data, "checksum");
        int fix = (0x5a5a - 0xaa55) & 0xffff;
        data[0x4fe] = (byte)fix;
        data[0x4ff] = (byte)(fix >> 8);
        for (int offset : new int[]{0x500,0xf00,0x1400}) System.arraycopy(data,0,data,offset,0x500);
        data[0x1ffe] = 2;
        rejected(data,"unchanged");
        System.arraycopy(data,0, data,0xa00,0x500);
        System.arraycopy(data,0, data,0x1900,0x500);
        Arrays.fill(data,0x500,0xa00,(byte)0);
        Arrays.fill(data,0x1400,0x1900,(byte)0);
        rejected(data,"order");
        check(install(files,data).contains("marker"));
        check(new LabBank.Import().run(files.toFile(), () -> null).contains("read"));
        check(new LabBank.Import().run(files.toFile(), () -> { throw new IOException(); }).contains("read"));
        LabBank.Import job = new LabBank.Import();
        int[] total = {0};
        String result = job.run(files.toFile(), () -> new InputStream() {
            public int read() { total[0]++; return 1; }
        });
        check(total[0] == 8193 && result.contains("8,192"));
        System.out.println("PASS unknown IDs, size, marker, checksum, mirror, blank order, foreign digest, bounded read");
    }

    private static void interruptions(Path files, Path root) throws IOException {
        LabBank.Import job = new LabBank.Import();
        String result = job.run(files.toFile(), () -> new InputStream() {
            public int read() { throw new AssertionError(); }
            @Override public int read(byte[] b, int offset, int size) {
                job.cancel();
                return 17;
            }
        });
        check(result.contains("cancelled"));
        Path stage = Files.createDirectory(root.resolve(".qa-01-incoming"));
        Files.createDirectory(stage.resolve("saves"));
        Files.write(stage.resolve("saves/sram.dat"),new byte[777]);
        Path target = root.resolve("qa-field");
        try {
            job.publish(stage,target);
            throw new AssertionError("Published after cancellation");
        } catch (IOException expected) {
            check(Files.notExists(target));
        }
        for (LabBank bank : LabBank.values()) check(!bank.ready(files.toFile()));
        Path conflict = Files.createDirectory(files.resolve("empty-target"));
        try {
            new LabBank.Import().publish(stage,conflict);
            throw new AssertionError("Replaced an existing directory");
        } catch (IOException expected) {
            check(Files.exists(stage) && Files.isDirectory(conflict));
        }
        System.out.println("PASS mid-read cancellation, cancel at commit, occupied destination, orphan staging invisible");
    }

    private static void original(Path files, Path root, Path kit, LabBank bank) throws IOException {
        byte[] bytes = Files.readAllBytes(kit.resolve(bank == LabBank.FIELD ?
                "field/saves/sram.dat" : "routes/saves/sram.dat"));
        check(LabBank.identify(bytes) == bank);
        byte[] bad = bytes.clone();
        bad[0x1ffe] = 4;
        rejected(bad, "unchanged");
        check(!bank.ready(files.toFile()));
        Path target = root.resolve(bank.id);
        Files.createSymbolicLink(target,root.resolve("vanilla"));
        check(!bank.ready(files.toFile()) && install(files,bytes).contains("exists"));
        Files.delete(target);  // test-created link only
        check(install(files,bytes).contains("installed"));
        check(bank.ready(files.toFile()) && Files.notExists(root.resolve(".qa-01-incoming")));
        Path data = target.resolve("saves/sram.dat");
        check(Arrays.equals(Files.readAllBytes(data),bytes));
        Files.write(data,bad); // emulate change of selected file on the disposable QA copy
        check(install(files,bytes).contains("exists"));
        check(Arrays.equals(Files.readAllBytes(data),bad) && bank.ready(files.toFile()));
        Files.write(target.resolve("adventure.json"),(bank==LabBank.FIELD ?
                LabBank.ROUTES : LabBank.FIELD).metadata());
        check(!bank.ready(files.toFile()) && install(files,bytes).contains("exists"));
        System.out.println("PASS exact " + bank.id + " publication, orphan recovery, wrong metadata, linked target and duplicate protection");
    }

    public static void main(String[] args) throws IOException {
        Path files = Files.createDirectory(Path.of(args[0],"synthetic-files"));
        AdventureStore.prepare(files.toFile());
        Path root = files.resolve("adventures"), personal = root.resolve("vanilla/saves/sram.dat");
        byte[] sentinel = new byte[8192];
        Arrays.fill(sentinel,(byte)0x61);
        Files.write(personal,sentinel);
        malformed(files);
        interruptions(files,root);
        if (args.length == 2) {
            for (LabBank bank : LabBank.values()) original(files,root,Path.of(args[1]),bank);
        } else {
            System.out.println("Private QA-01 inputs omitted. Pass the unpacked profiles directory for exact import.");
        }
        check(Arrays.equals(Files.readAllBytes(personal),sentinel));
        System.out.println("PASS synthetic vanilla unchanged");
    }
}
