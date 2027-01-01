package com.danielbrownjr.pockethyrule;

import android.content.Context;
import android.net.Uri;
import android.os.CancellationSignal;
import android.os.ParcelFileDescriptor;
import com.chaquo.python.Python;
import com.chaquo.python.android.AndroidPlatform;
import java.io.File;
import java.io.FileInputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.util.function.Consumer;

/** Only the selected document crosses the app-private storage boundary. */
final class AppStorage {
    enum AssetStatus { CHECKING, MISSING, INVALID, READY, UNAVAILABLE }

    private final Context app;
    private final File engineRoot;
    private final File files;

    AppStorage(Context context) {
        app = context.getApplicationContext();
        files = app.getFilesDir();
        engineRoot = new File(files, "engine");
    }

    AssetStatus validate() {
        try {
            GameImport.cleanup(engineRoot);
            AdventureStore.prepare(files);
            return validate(new File(engineRoot, "zelda3_assets.dat"));
        } catch (IOException | SecurityException error) {
            return AssetStatus.UNAVAILABLE;
        }
    }

    private static AssetStatus validate(File asset) {
        if (!asset.exists()) return AssetStatus.MISSING;
        try {
            System.loadLibrary("pocket_hyrule");
            return switch (validateAssets(asset.getAbsolutePath())) {
                case 0 -> AssetStatus.MISSING;
                case 1 -> AssetStatus.INVALID;
                case 2 -> AssetStatus.READY;
                default -> AssetStatus.UNAVAILABLE;
            };
        } catch (LinkageError error) {
            return AssetStatus.UNAVAILABLE;
        }
    }

    GameImport.Result install(Uri uri, CancellationSignal signal, Consumer<GameImport.Stage> progress) {
        if (!"content".equals(uri.getScheme())) return GameImport.Result.READ_FAILED;
        return GameImport.install(engineRoot, () -> {
            ParcelFileDescriptor file = app.getContentResolver().openFileDescriptor(uri, "r", signal);
            return file == null ? null : new ParcelFileDescriptor.AutoCloseInputStream(file);
        }, stage -> {
            if (!Python.isStarted()) Python.start(new AndroidPlatform(app));
            Python.getInstance().getModule("prepare_game").callAttr("prepare",
                    stage.getAbsolutePath(), Thread.currentThread());
            if (signal.isCanceled()) throw new InterruptedException();
        }, output -> validate(output) == AssetStatus.READY, stage -> {
            if (signal.isCanceled()) Thread.currentThread().interrupt();
            progress.accept(stage);
        });
    }

    boolean installed(LabBank bank) { return bank.ready(files); }

    String importLab(Uri uri, LabBank.Import job, CancellationSignal signal) {
        if (!"content".equals(uri.getScheme())) return "Choose a document from Android Files.";
        return job.run(files, () -> {
            ParcelFileDescriptor file = app.getContentResolver().openFileDescriptor(uri, "r", signal);
            return file == null ? null : new ParcelFileDescriptor.AutoCloseInputStream(file);
        });
    }

    boolean hasSave() {
        return AdventureStore.hasSave(files);
    }

    String lastSession() {
        return log("last-session.txt", "No native session recorded.");
    }

    String graphicsResult() {
        return log("graphics-check.txt", "No graphics check recorded yet.");
    }

    private String log(String name, String empty) {
        File log = new File(engineRoot, "logs/" + name);
        if (!log.isFile()) return empty;
        try (FileInputStream stream = new FileInputStream(log)) {
            byte[] bytes = new byte[8704];
            int length = 0, count;
            while (length < bytes.length &&
                    (count = stream.read(bytes, length, bytes.length - length)) > 0) {
                length += count;
            }
            return length > 0 ? new String(bytes, 0, length, StandardCharsets.UTF_8).trim() : empty;
        } catch (IOException error) {
            return "The diagnostic record could not be read.";
        }
    }

    private static native int validateAssets(String absolutePath);
}
