package com.danielbrownjr.pockethyrule;

import java.nio.file.Files;
import java.nio.file.Path;

/** Invoked by run-lab-persistence.py only inside its disposable working directory. */
public final class LabPersistence {
    public static void main(String[] args) throws Exception {
        Path root = Path.of("files");
        if (args.length == 1 && args[0].equals("install")) {
            if (!Files.isRegularFile(Path.of(".lab-test"))) throw new AssertionError("scratch marker");
            for (LabBank bank : LabBank.values())
                if (Files.exists(root.resolve("adventures").resolve(bank.id)))
                    throw new AssertionError("fresh lab required");
            AdventureStore.prepare(root.toFile());
            for (LabBank bank : LabBank.values()) {
                Path input = Path.of("input-" + bank.id);
                String result = new LabBank.Import().run(root.toFile(), () -> Files.newInputStream(input));
                Path data = root.resolve("adventures").resolve(bank.id).resolve("saves/sram.dat");
                if (Files.mismatch(input, data) != -1) throw new AssertionError(result);
            }
        }
        for (LabBank bank : LabBank.values()) {
            if (!bank.ready(root.toFile())) throw new AssertionError("not launchable: " + bank.id);
        }
    }
}
