package com.danielbrownjr.pockethyrule;

import android.net.Uri;
import android.os.CancellationSignal;
import android.os.Handler;
import android.os.Looper;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

/** Retained across configuration changes. Only the loader thread touches private game data. */
final class LauncherWork {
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
    String session = "", graphics = "";
    AppStorage.AssetStatus status = AppStorage.AssetStatus.CHECKING;
    DiagnosticStore.Export pendingExport;
    GameImport.Stage stage;
    GameImport.Result result;

    LauncherWork(AppStorage storage) { this.storage = storage; }

    private void refresh() {
        if (render != null) render.run();
    }

    void check() {
        if (checking || stage != null || labJob != null) return;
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

    void importLab(Uri selection) {
        if (!laboratory || stage != null || labJob != null || checking) return;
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
        if (stage != null || labJob != null) return;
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
