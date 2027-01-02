package com.danielbrownjr.pockethyrule;

import android.content.ContentResolver;
import android.content.Context;
import android.database.Cursor;
import android.net.Uri;
import android.os.CancellationSignal;
import android.os.Handler;
import android.os.Looper;
import android.os.ParcelFileDescriptor;
import android.provider.OpenableColumns;
import java.io.File;
import java.io.IOException;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

/** Retained across configuration changes. Only the loader thread touches private game data. */
final class LauncherWork {
    // Retained across configuration changes only. Never write a draft to disk.
    TouchConfig touchDraft;
    static final String SPRITE_CANCELLED = "Sprite import cancelled. Your files are unchanged.";
    private final ExecutorService executor = Executors.newSingleThreadExecutor();
    private final Handler ui = new Handler(Looper.getMainLooper());
    private final AppStorage storage;
    private volatile Thread importer;
    private CancellationSignal signal;
    Runnable render;
    boolean checking, hasSave;
    boolean laboratory, field, routes;
    String labMessage;
    LabBank.Import labJob;
    String spriteMessage;
    CharacterSprites.Import spriteJob;
    String session = "", graphics = "";
    AppStorage.AssetStatus status = AppStorage.AssetStatus.CHECKING;
    DiagnosticStore.Export pendingExport;
    GameImport.Stage stage;
    GameImport.Result result;

    LauncherWork(AppStorage storage) { this.storage = storage; }

    private void refresh() {
        if (render != null) render.run();
    }

    boolean importing() { return stage != null || labJob != null || spriteJob != null; }

    void check() {
        if (checking || importing()) return;
        checking = true;
        executor.execute(() -> load(null));
    }

    private void load(GameImport.Result outcome) {
        AppStorage.AssetStatus current = storage.validate();
        boolean saved = storage.hasSave();
        boolean fieldReady = storage.installed(LabBank.FIELD);
        boolean routesReady = storage.installed(LabBank.ROUTES);
        String log = storage.lastSession();
        String report = storage.graphicsResult();
        ui.post(() -> {
            status = current;
            hasSave = saved;
            field = fieldReady;
            routes = routesReady;
            labJob = null;
            session = log;
            graphics = report;
            if (outcome != null) result = outcome;
            checking = false;
            stage = null;
            signal = null;
            refresh();
        });
    }

    boolean ready(LabBank bank) { return bank == LabBank.FIELD ? field : routes; }

    void importSprite(Context app, Uri selection) {
        if (laboratory || importing() || checking) return;
        CharacterSprites.Import job = new CharacterSprites.Import();
        CancellationSignal stop = new CancellationSignal();
        spriteJob = job;
        signal = stop;
        refresh();
        executor.execute(() -> {
            importer = Thread.currentThread();
            String message = readSprite(app, selection, job, stop);
            importer = null;
            Thread.interrupted();
            ui.post(() -> {
                spriteMessage = stop.isCanceled() ? SPRITE_CANCELLED : message;
                spriteJob = null;
                signal = null;
                // Only a fresh process restored with the picker open still needs its initial check.
                if (render != null && status == AppStorage.AssetStatus.CHECKING) check();
                refresh();
            });
        });
    }

    private static String readSprite(Context app, Uri uri, CharacterSprites.Import job, CancellationSignal stop) {
        try {
            if (!ContentResolver.SCHEME_CONTENT.equals(uri.getScheme()) ||
                    uri.getAuthority() == null || uri.getAuthority().isEmpty())
                return "Choose a .zspr document from Android Files.";
            File files = app.getFilesDir();
            ContentResolver resolver = app.getContentResolver();
            String column = OpenableColumns.DISPLAY_NAME;
            String name;
            try (Cursor cursor = resolver.query(uri, new String[]{column}, null, null, null, stop)) {
                if (cursor == null || !cursor.moveToFirst()) return "No filename available. Try a local .zspr copy.";
                name = cursor.getString(cursor.getColumnIndexOrThrow(column));
            }
            stop.throwIfCanceled();
            ParcelFileDescriptor file = resolver.openFileDescriptor(uri, "r", stop);
            if (file == null) throw new IOException();
            // The installer closes the document before committing any file.
            String stem = job.install(files, name, new ParcelFileDescriptor.AutoCloseInputStream(file));
            return stem + " is available. Your saves are unchanged. Reopen your adventure, load a save and choose "
                    + stem + " in Settings > Ground, Link > Look of Link. Choose Original to switch back.";
        } catch (CharacterSprites.Invalid error) {
            return error.getMessage();
        } catch (IOException | RuntimeException error) {
            return "Sprite import failed. Try a local .zspr copy and check free space.";
        }
    }

    void importLab(Uri selection) {
        if (!laboratory || importing() || checking) return;
        LabBank.Import job = new LabBank.Import();
        CancellationSignal stop = new CancellationSignal();
        labJob = job;
        signal = stop;
        refresh();
        executor.execute(() -> {
            importer = Thread.currentThread();
            String message = storage.importLab(selection, job, stop);
            importer = null;
            Thread.interrupted();
            ui.post(() -> labMessage = message);
            load(null);
        });
    }

    void install(Uri selection) {
        if (importing()) return;
        result = null;
        stage = GameImport.Stage.READING;
        CancellationSignal job = new CancellationSignal();
        signal = job;
        refresh();
        executor.execute(() -> {
            importer = Thread.currentThread();
            GameImport.Result outcome = storage.install(selection, job, next -> ui.post(() -> {
                stage = next;
                refresh();
            }));
            importer = null;
            Thread.interrupted(); // Consume the cancellation before accessing NIO again.
            load(outcome);
        });
    }

    boolean cancelling() { return signal != null && signal.isCanceled(); }

    void cancel() {
        if (signal == null || stage == GameImport.Stage.INSTALLING) return;
        if (labJob != null && !labJob.cancel()) return;
        if (spriteJob != null && !spriteJob.cancel()) return;
        signal.cancel();
        Thread thread = importer;
        if (thread != null) thread.interrupt();
        refresh();
    }

    void close() {
        render = null;
        cancel();
        executor.shutdown();
    }
}
