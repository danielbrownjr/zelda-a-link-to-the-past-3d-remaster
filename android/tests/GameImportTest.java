package com.danielbrownjr.pockethyrule;

import java.io.ByteArrayInputStream;
import java.io.File;
import java.io.IOException;
import java.io.InputStream;
import java.lang.reflect.Method;
import java.nio.file.Files;
import java.nio.file.Path;
import java.security.MessageDigest;
import java.util.ArrayList;
import java.util.Arrays;
import java.util.HexFormat;
import java.util.List;
import java.util.function.Consumer;

import com.danielbrownjr.pockethyrule.GameImport.Result;
import com.danielbrownjr.pockethyrule.GameImport.Stage;

/** Host-only fixtures. No game, provider, JNI or Android runtime required. */
public final class GameImportTest {
    private static final byte[] GAME = new byte[1024 * 1024];
    private static final String DATA = "zelda3_assets.dat";
    private static final GameImport.Source SOURCE = () -> new ByteArrayInputStream(GAME);
    private static final GameImport.Compiler COMPILE = stage -> {
        require(Arrays.equals(GAME, Files.readAllBytes(stage.toPath().resolve("input.sfc"))),
                "incorrect header normalization");
        Files.writeString(stage.toPath().resolve(DATA), "synthetic result");
    };
    private static final GameImport.Validator ACCEPT = file -> file.length() == 16;

    private static void require(boolean ok, String message) {
        if (!ok) throw new AssertionError(message);
    }

    // Only this host harness can supply a fixture fingerprint. The app's entry point always
    // identifies the one supported revision, which is tested independently below.
    private static Result fixture(Path root, GameImport.Source source, GameImport.Compiler compiler,
                                  GameImport.Validator validator, Consumer<Stage> progress) throws Exception {
        Method method = GameImport.class.getDeclaredMethod("transact", File.class, GameImport.Source.class,
                GameImport.Compiler.class, GameImport.Validator.class, Consumer.class, String.class);
        method.setAccessible(true);
        String fingerprint = HexFormat.of().formatHex(MessageDigest.getInstance("SHA-1").digest(GAME));
        return (Result) method.invoke(null, root.toFile(), source, compiler, validator, progress, fingerprint);
    }

    private static void rejectedSources(Path root) throws Exception {
        GameImport.Compiler forbidden = stage -> { throw new AssertionError("unexpected compiler call"); };
        for (int length : new int[]{0, GAME.length - 1, GAME.length, GAME.length + 1,
                GAME.length + 511, GAME.length + 512, GAME.length + 513}) {
            byte[] input = Arrays.copyOf(GAME, length);
            Result result = GameImport.install(root.toFile(), () -> new ByteArrayInputStream(input),
                    forbidden, ACCEPT, stage -> {});
            require(result == Result.INVALID_INPUT, "invalid revision or length accepted");
        }
        ByteArrayInputStream oversized = new ByteArrayInputStream(Arrays.copyOf(GAME, GAME.length + 1024));
        require(fixture(root, () -> oversized, forbidden, ACCEPT, stage -> {}) == Result.INVALID_INPUT &&
                oversized.available() == 511, "oversize stream was not bounded");
        for (GameImport.Source bad : List.<GameImport.Source>of(
                () -> null,
                () -> { throw new SecurityException("grant lost"); },
                () -> new InputStream() {
                    public int read() throws IOException { throw new IOException("provider failed"); }
                },
                () -> new ByteArrayInputStream(GAME) {
                    public void close() throws IOException { throw new IOException("close failed"); }
                })) {
            require(GameImport.install(root.toFile(), bad, forbidden, ACCEPT, stage -> {}) == Result.READ_FAILED,
                    "provider failure ignored");
        }
    }

    private static void interruptedOrFailed(Path root) throws Exception {
        for (Stage cancel : Stage.values()) {
            Result result = fixture(root, SOURCE, COMPILE, ACCEPT, stage -> {
                if (stage == cancel) Thread.currentThread().interrupt();
            });
            require(Thread.interrupted() && result == Result.CANCELLED, "cancellation at " + cancel);
        }
        Result interrupted = fixture(root, SOURCE, stage -> {
            COMPILE.prepare(stage);
            throw new InterruptedException();
        }, ACCEPT, stage -> {});
        require(Thread.interrupted() && interrupted == Result.CANCELLED, "interrupted preparation");
        Result partial = fixture(root, SOURCE, stage -> {
            COMPILE.prepare(stage);
            throw new IOException("compiler stopped after output");
        }, ACCEPT, stage -> {});
        require(partial == Result.PREPARATION_FAILED, "compiler error ignored");
        require(fixture(root, SOURCE, stage -> {}, ACCEPT, stage -> {}) == Result.VALIDATION_FAILED,
                "missing output accepted");
        require(fixture(root, SOURCE, COMPILE, file -> false, stage -> {}) == Result.VALIDATION_FAILED,
                "invalid output accepted");
        require(fixture(root, SOURCE, COMPILE, file -> { throw new UnsatisfiedLinkError(); }, stage -> {})
                == Result.VALIDATION_FAILED, "missing validator ignored");
        require(fixture(root, SOURCE, COMPILE, file -> file.delete(), stage -> {}) == Result.STORAGE_FAILED,
                "missing file during installation changed destination");
        require(!Files.exists(root.resolve(".game-import")), "leftover work after failure");
    }

    public static void main(String[] args) throws Exception {
        for (int i = 0; i < GAME.length; i++) GAME[i] = (byte) (i * 31 + i / 257);
        Path root = Files.createTempDirectory(Path.of(args[0]), "engine-");
        Path installed = root.resolve(DATA);
        Path save = Files.createDirectory(root.resolve("saves")).resolve("sram.dat");
        Files.writeString(save, "prior save");
        Files.writeString(installed, "prior data");
        Path stale = Files.createDirectories(root.resolve(".game-import/subdirectory"));
        Files.writeString(stale.resolve("partial"), "partial");
        Files.createSymbolicLink(stale.resolve("external"), save.getParent());
        GameImport.cleanup(root.toFile());
        require(!Files.exists(stale.getParent()), "interrupted staging not cleaned up");
        rejectedSources(root);
        interruptedOrFailed(root);
        require(Files.readString(installed).equals("prior data"), "failed import replaced prior data");
        Files.delete(installed);
        Files.createSymbolicLink(installed, save);
        require(fixture(root, SOURCE, COMPILE, ACCEPT, stage -> {}) == Result.STORAGE_FAILED &&
                Files.isSymbolicLink(installed), "destination symlink replaced");
        Files.delete(installed);

        for (int prefix : new int[]{0, 512}) {
            byte[] input = new byte[GAME.length + prefix];
            System.arraycopy(GAME, 0, input, prefix, GAME.length);
            List<Stage> seen = new ArrayList<>();
            GameImport.Source fragmented = () -> new ByteArrayInputStream(input) {
                public synchronized int read(byte[] data, int off, int length) {
                    return super.read(data, off, Math.min(length, 313));
                }
            };
            if (prefix != 0) Files.writeString(installed, "prior data");
            Result result = fixture(root, fragmented, COMPILE, ACCEPT, stage -> {
                seen.add(stage);
                require(Files.exists(installed) == (prefix != 0), "destination changed before commit");
            });
            require(result == Result.SUCCESS && seen.equals(List.of(Stage.values())), "install sequence");
            require(Files.readString(installed).equals("synthetic result"), "wrong installed output");
            require(!Files.exists(stale.getParent()), "staging directory left behind");
        }
        require(Files.readString(save).equals("prior save"), "save changed");
        System.out.println("PASS bounded import, header normalization, cancellation, recovery and atomic installation");
    }
}
