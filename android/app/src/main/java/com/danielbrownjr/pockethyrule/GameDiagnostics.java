package com.danielbrownjr.pockethyrule;

import android.app.Activity;
import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Typeface;
import android.os.Handler;
import android.os.Looper;
import android.os.SystemClock;
import android.view.Display;
import android.view.Gravity;
import android.view.View;
import android.widget.FrameLayout;
import android.widget.TextView;
import java.util.Locale;
import java.util.concurrent.ScheduledFuture;
import java.util.concurrent.ScheduledThreadPoolExecutor;
import java.util.concurrent.TimeUnit;
import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

/** One gameplay session. The UI owns user choices. The worker owns JNI and file I/O. */
final class GameDiagnostics {
    enum Mode {
        HIDDEN("Off"), COMPACT("Compact"), EXPANDED("Expanded");
        final String label;
        Mode(String label) { this.label = label; }
    }

    interface Probe {
        void enable(boolean enabled);
        String poll(boolean finish);
    }

    private static final int HISTORY_LIMIT = 32;
    private static final double LONG_MS = 33.333334;

    // Reserve space below the text only when the current window has real intervals.
    // The same UI update drives both. There is no animation or frame callback.
    static final class Overlay extends TextView {
        private final Paint ink = new Paint(Paint.ANTI_ALIAS_FLAG);
        private final int pad, strip, regular, slow, guide;
        private double[] history;

        Overlay(Context context, int pad) {
            super(context);
            this.pad = pad;
            strip = 3 * pad;
            regular = context.getColor(R.color.hyrule_muted);
            slow = context.getColor(R.color.hyrule_focus);
            guide = context.getColor(R.color.hyrule_text);
            ink.setTextSize(1.125f * pad);
            ink.setTypeface(Typeface.MONOSPACE);
            setPadding(pad, pad, pad, pad);
        }

        void setHistory(double[] values) {
            if (history == values) return;
            if ((history == null) != (values == null))
                setPadding(pad, pad, pad, values == null ? pad : 2 * pad + strip);
            history = values;
            invalidate();
        }

        @Override protected void onDraw(Canvas canvas) {
            super.onDraw(canvas);
            drawHistory(canvas);
        }

        void drawHistory(Canvas canvas) {
            if (history == null) return;
            float right = getWidth() - pad, bottom = getHeight() - pad;
            float left = 2 * pad + ink.measureText("16.67 ms");
            float pitch = (right - left) / HISTORY_LIMIT;
            if (pitch < 1 || bottom < strip) return;
            float scale = strip / 50f;
            for (int i = 0; i < history.length; ++i) {
                float x = right - pitch * (history.length - i);
                ink.setColor(history[i] >= LONG_MS ? slow : regular);
                canvas.drawRect(x, bottom - scale * (float) history[i],
                        x + pitch * 0.8f, bottom, ink);
            }
            float budget = bottom - scale * 16.66667f;
            ink.setColor(guide);
            canvas.drawText("16.67 ms", pad, budget - (ink.ascent() + ink.descent()) / 2, ink);
            canvas.drawLine(left, budget, right, budget, ink);
        }
    }

    static double[] history(JSONObject poll) {
        JSONArray values = poll.optJSONArray("history_ms");
        JSONObject live = poll.optJSONObject("live");
        if (values == null || live == null) return null;
        int count = Math.min(Math.min(values.length(), HISTORY_LIMIT), live.optInt("intervals"));
        if (count <= 0) return null;
        double[] samples = new double[count];
        for (int i = 0; i < count; ++i) {
            double value = values.optDouble(values.length() - count + i);
            if (!Double.isFinite(value) || value < 0) return null;
            samples[i] = Math.min(value, 50);
        }
        return samples;
    }

    private final Overlay overlay;
    private final Context app;
    private final Probe probe;
    private final Handler main = new Handler(Looper.getMainLooper());
    private final ScheduledThreadPoolExecutor worker = new ScheduledThreadPoolExecutor(1);
    private ScheduledFuture<?> timer;
    private Mode mode = Mode.HIDDEN;
    private volatile long segment;
    private boolean recording, resumed, closed;
    private String status = "Recording off";
    private Runnable statusListener;

    // Worker thread only.
    private boolean enabled;
    private DiagnosticStore store;
    private Display currentDisplay;
    private long sessionOrigin;

    GameDiagnostics(Activity activity) {
        this(activity, new Probe() {
            public void enable(boolean enabled) { NativeDiagnostics.enable(enabled); }
            public String poll(boolean finish) { return NativeDiagnostics.poll(finish); }
        });
    }

    GameDiagnostics(Activity activity, Probe probe) {
        this.probe = probe;
        app = activity.getApplicationContext();
        worker.setRemoveOnCancelPolicy(true);
        int pad = Math.round(8 * activity.getResources().getDisplayMetrics().density);
        overlay = new Overlay(activity, pad);
        overlay.setVisibility(View.GONE);
        overlay.setTypeface(Typeface.MONOSPACE);
        overlay.setTextSize(11);
        overlay.setMaxLines(8);
        overlay.setTextColor(activity.getColor(R.color.hyrule_text));
        overlay.setBackgroundColor(0xde09221f);
        overlay.setFocusable(false);
        overlay.setClickable(false);
        // Keep clear of the top HUD. The native surface remains the input target.
        FrameLayout.LayoutParams params = new FrameLayout.LayoutParams(
                -2, -2, Gravity.BOTTOM | Gravity.END);
        params.setMargins(pad, pad, pad, pad);
        activity.addContentView(overlay, params);
    }

    Mode mode() { return mode; }
    boolean recording() { return recording; }
    String status() { return status; }
    void onStatus(Runnable listener) { statusListener = listener; }

    void cycleOverlay() {
        if (closed) return;
        mode = switch (mode) {
            case HIDDEN -> Mode.COMPACT;
            case COMPACT -> Mode.EXPANDED;
            case EXPANDED -> Mode.HIDDEN;
        };
        overlay.setHistory(null);
        overlay.setVisibility(mode == Mode.HIDDEN ? View.GONE : View.VISIBLE);
        if (mode != Mode.HIDDEN) overlay.setText("Waiting for frames…");
        configure(false);
    }

    void toggleRecording() {
        if (closed) return;
        recording = !recording;
        status = recording ? "Starting recording…" : "Saving recording…";
        configure(recording);
    }

    private void configure(boolean startRecording) {
        Mode chosen = mode;
        boolean save = recording;
        Display display = overlay.getDisplay();
        worker.execute(() -> {
            try {
                currentDisplay = display;
                if (!enabled && (chosen != Mode.HIDDEN || save)) {
                    probe.enable(true);
                    enabled = true;
                }
                if (startRecording && store == null) {
                    // Discard the overlay's earlier partial window and pending events.
                    long start = ingest(true).getLong("t_ms");
                    store = DiagnosticStore.start(app, display, start);
                    if (!store.isRecording()) {
                        recordingFailed();
                        return;
                    }
                } else if (!save && store != null) {
                    long stop = ingest(true).getLong("t_ms");
                    store.close(stop);
                    report(store.status(), false);
                    store = null;
                }
                if (chosen == Mode.HIDDEN && store == null) disable();
                else sample(chosen);
            } catch (JSONException | RuntimeException | LinkageError failure) {
                failed();
            }
        });
        schedule();
    }

    void resume() {
        resumed = true;
        boundary("activity_resume");
        schedule();
    }

    void pause() {
        resumed = false;
        schedule();
        boundary("activity_pause");
    }

    private void schedule() {
        if (timer != null) timer.cancel(false);
        timer = null;
        if (!closed && resumed && (mode != Mode.HIDDEN || recording)) {
            Mode chosen = mode;
            timer = worker.scheduleWithFixedDelay(() -> sample(chosen), 1, 1, TimeUnit.SECONDS);
        }
    }

    void event(String name) {
        capture(name, false);
    }

    void boundary(String name) {
        // SDL may not drain focus or surface events until it wakes up. Seal the
        // old segment now, and again on return, so no interval spans suspension.
        ++segment;
        overlay.setHistory(null);
        capture(name, true);
    }

    private void capture(String name, boolean seal) {
        if (closed || (!recording && (!seal || mode == Mode.HIDDEN))) return;
        long when = SystemClock.uptimeMillis();
        Display display = overlay.getDisplay();
        worker.execute(() -> {
            if (!enabled) return;
            try {
                if (display != null) currentDisplay = display;
                if (seal) ingest(true);
                if (store == null) return;
                long ms = Math.max(0, when - sessionOrigin);
                store.event(name, ms);
                if (!store.isRecording()) recordingFailed();
            } catch (JSONException | RuntimeException | LinkageError failure) {
                failed();
            }
        });
    }

    private JSONObject ingest(boolean finish) throws JSONException {
        JSONObject poll = new JSONObject(probe.poll(finish));
        // Android uptime and the native clock both exclude deep sleep.
        sessionOrigin = SystemClock.uptimeMillis() - poll.getLong("t_ms");
        if (store != null) {
            store.ingest(poll);
            if (currentDisplay != null) store.display(currentDisplay, poll.getLong("t_ms"));
        }
        return poll;
    }

    private void sample(Mode chosen) {
        if (!enabled) return;
        long activeSegment = segment;
        try {
            JSONObject poll = ingest(false);
            if (store != null && !store.isRecording()) {
                recordingFailed();
                return;
            }
            boolean writing = store != null;
            if (writing) report(store.status(), true);
            if (chosen == Mode.HIDDEN) return;
            String text = format(poll, chosen, writing);
            double[] samples = chosen == Mode.EXPANDED ? history(poll) : null;
            main.post(() -> {
                if (closed || mode != chosen || segment != activeSegment) return;
                overlay.setTextColor(overlay.getContext().getColor(
                        writing ? R.color.hyrule_focus : R.color.hyrule_text));
                overlay.setText(text);
                overlay.setHistory(samples);
            });
        } catch (JSONException | RuntimeException | LinkageError failure) {
            failed();
        }
    }

    private void report(String message, boolean writing) {
        main.post(() -> {
            if (closed || recording != writing || status.equals(message)) return;
            status = message;
            if (statusListener != null) statusListener.run();
        });
    }

    private void recordingFailed() {
        String message = store.status();
        store = null;
        main.post(() -> {
            if (closed) return;
            recording = false;
            status = message;
            if (mode == Mode.HIDDEN) configure(false);
            if (statusListener != null) statusListener.run();
        });
    }

    private void disable() {
        if (enabled) probe.enable(false);
        enabled = false;
    }

    private void failed() {
        if (store != null) store.interrupt(Math.max(0, SystemClock.uptimeMillis() - sessionOrigin));
        store = null;
        try { disable(); } catch (RuntimeException | LinkageError ignored) { enabled = false; }
        main.post(() -> {
            if (closed) return;
            recording = false;
            mode = Mode.HIDDEN;
            overlay.setVisibility(View.GONE);
            schedule();
            status = "Diagnostics unavailable. Resume or retry.";
            if (statusListener != null) statusListener.run();
        });
    }

    // SDL has joined its thread. Finish pending data before the engine process exits.
    void close(boolean finishing) {
        if (closed) return;
        closed = true;
        schedule();
        statusListener = null;
        overlay.setVisibility(View.GONE);
        if (recording || mode != Mode.HIDDEN) worker.execute(() -> {
            try {
                if (store != null) {
                    JSONObject last = ingest(true);
                    store.event("activity_destroy", last.getLong("t_ms"));
                    if (finishing) store.close(last.getLong("t_ms"));
                    else store.interrupt(last.getLong("t_ms"));
                    store = null;
                }
                disable();
            } catch (JSONException | RuntimeException | LinkageError failure) {
                failed();
            }
        });
        worker.shutdown();
        try {
            if (!worker.awaitTermination(400, TimeUnit.MILLISECONDS)) worker.shutdownNow();
        } catch (InterruptedException interrupted) {
            worker.shutdownNow();
            Thread.currentThread().interrupt();
        }
    }

    static String format(JSONObject poll, Mode mode, boolean recording) {
        JSONObject live = poll.optJSONObject("live");
        String suffix = recording ? " • REC" : "";
        if (live == null || live.optLong("intervals") == 0)
            return "Waiting for frame intervals…" + suffix;
        String header = String.format(Locale.US,
                "%.1f fps · %.1f steps/s · %.1f ms%s\np95 %.1f ms · %d long",
                live.optDouble("presented_per_sec", 0), live.optDouble("steps_per_sec", 0),
                live.optDouble("mean_ms", 0), suffix, live.optDouble("p95_ms", 0),
                live.optLong("long_frames"));
        if (mode != Mode.EXPANDED) return header;
        JSONObject gpu = poll.optJSONObject("gpu");
        String renderer = gpu == null ? "" : gpu.optString("renderer", "").trim();
        if (renderer.isEmpty()) renderer = "Renderer unavailable";
        if (renderer.length() > 38) renderer = renderer.substring(0, 37) + "…";
        return header + String.format(Locale.US,
                " · %.1f s window\n%d intervals · %d over budget · %d skips" +
                "\np50 %.1f · p99 %.1f · max %.1f ms" +
                "\nSim %.1f · CPU submit %.1f ms\nSwap %.1f ms · GPU time unavailable" +
                "\n%s\nSession %.1f s · Recording %s",
                live.optDouble("duration_ms", 0) / 1000, live.optLong("intervals"),
                live.optLong("over_budget"), live.optLong("skipped"), live.optDouble("p50_ms", 0),
                live.optDouble("p99_ms", 0), live.optDouble("max_ms", 0),
                live.optDouble("sim_ms", 0), live.optDouble("render_ms", 0),
                live.optDouble("swap_ms", 0), renderer, poll.optLong("t_ms") / 1000.0,
                recording ? "on" : "off");
    }
}
