package com.danielbrownjr.pockethyrule;

import static org.junit.Assert.*;
import static org.robolectric.Shadows.shadowOf;

import android.app.Activity;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.net.Uri;
import android.os.Looper;
import android.view.View;
import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.FileOutputStream;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.function.BooleanSupplier;
import org.json.JSONObject;
import org.junit.After;
import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.android.controller.ActivityController;
import org.robolectric.annotation.Config;
import org.robolectric.annotation.GraphicsMode;
import org.robolectric.annotation.LooperMode;

@RunWith(RobolectricTestRunner.class)
@Config(sdk = 30, qualifiers = "w960dp-h540dp-land-mdpi")
@LooperMode(LooperMode.Mode.PAUSED)
public final class RecordingTimestampTest {
    // Controllable equivalent of the two JNI reads. Both return native session
    // milliseconds. The C test independently checks their common origin.
    private static final class Clock implements GameDiagnostics.Probe {
        volatile long ms = 12345;
        final AtomicInteger toggles = new AtomicInteger();
        final AtomicInteger seals = new AtomicInteger();
        final AtomicInteger polls = new AtomicInteger();
        volatile boolean window;
        @Override public long sessionMillis() { return ms; }
        @Override public void enable(boolean active) { toggles.incrementAndGet(); }
        @Override public String poll(boolean finish) {
            polls.incrementAndGet();
            if (finish) seals.incrementAndGet();
            String rows = "";
            if (window) {
                window = false;
                rows = "{\"t_ms\":3735359,\"intervals\":1,\"steps\":2,\"presented\":2,\"duration_ms\":20}";
            }
            return "{\"t_ms\":" + ms + ",\"events\":[],\"windows\":[" + rows + "],\"dropped\":0}";
        }
    }

    private final Clock clock = new Clock();
    private ActivityController<Activity> controller;
    private GameDiagnostics diagnostics;
    private RecordingTimestamp stamp;

    @Before public void attach() {
        controller = Robolectric.buildActivity(Activity.class).setup();
        diagnostics = new GameDiagnostics(controller.get(), clock);
        stamp = diagnostics.timestamp;
    }

    @After public void close() {
        diagnostics.close(true);
        controller.pause().stop().destroy();
    }

    private static void await(BooleanSupplier condition) throws Exception {
        for (int i = 0; i < 500; i++) {
            shadowOf(Looper.getMainLooper()).idle();
            if (condition.getAsBoolean()) return;
            Thread.sleep(10);
        }
        fail("Timed out waiting for recorder");
    }

    private void start() throws Exception {
        diagnostics.toggleRecording();
        await(() -> diagnostics.status().equals("Recording"));
    }

    private void stop() throws Exception {
        diagnostics.toggleRecording();
        assertEquals(View.GONE, stamp.getVisibility());
        await(() -> diagnostics.status().equals("Recording saved"));
    }

    private byte[] export() throws Exception {
        Activity activity = controller.get();
        Uri uri = Uri.parse("content://test/recording");
        ByteArrayOutputStream output = new ByteArrayOutputStream();
        shadowOf(activity.getContentResolver()).registerOutputStreamSupplier(uri, () -> output);
        DiagnosticStore.prepareExport(activity, 0).write(activity, uri);
        return output.toByteArray();
    }

    private String readText() {
        assertEquals(View.VISIBLE, stamp.getVisibility());
        stamp.layout(0, 0, 220, 32);
        StringBuilder result = new StringBuilder();
        stamp.draw(new Canvas() {
            @Override public void drawText(char[] chars, int index, int count, float x, float y, Paint paint) {
                result.append(chars, index, count);
            }
        });
        return result.toString();
    }

    @Test public void labBadgeIsIndependentOfRecordingAndDoesNotOwnInput() throws Exception {
        Activity activity = controller.get();
        EngineActivity.addLabBadge(activity);
        java.util.ArrayList<View> badges = new java.util.ArrayList<>();
        activity.getWindow().getDecorView().findViewsWithText(badges, "QA MODE", View.FIND_VIEWS_WITH_TEXT);
        assertEquals(1,badges.size());
        View badge = badges.get(0);
        assertFalse(badge.isClickable() || badge.isFocusable());
        assertEquals(View.VISIBLE,badge.getVisibility());
        diagnostics.resume();
        start();
        diagnostics.cycleOverlay();
        diagnostics.cycleOverlay();
        assertEquals(View.VISIBLE,stamp.getVisibility());
        shadowOf(Looper.getMainLooper()).idleFor(50, TimeUnit.MILLISECONDS);
        assertTrue(badge.getWidth()>0 && stamp.getWidth()>0 && badge.getRight()<stamp.getLeft());
        diagnostics.pause();
        diagnostics.resume();
        assertTrue(diagnostics.recording());
        assertEquals(View.VISIBLE,stamp.getVisibility());
        diagnostics.cycleOverlay();
        assertEquals(View.GONE,stamp.getVisibility());
        stop();
        assertEquals(View.VISIBLE,badge.getVisibility());
    }

    @Test public void displayChangesDoNotDrainOrSplitAndNextRecordingRestarts() throws Exception {
        assertEquals(GameDiagnostics.Mode.HIDDEN, diagnostics.mode());
        diagnostics.cycleOverlay();
        diagnostics.cycleOverlay();
        await(() -> clock.toggles.get() == 2);
        assertFalse(diagnostics.recording());
        assertEquals(View.GONE, stamp.getVisibility());
        assertNull(DiagnosticStore.prepareExport(controller.get(), 0));
        start();
        // No periodic polling while paused, so any extra poll here is a bug.
        int before = clock.polls.get();
        for (int i = 0; i < 3; ++i) {
            diagnostics.cycleOverlay();
            assertEquals(GameDiagnostics.Mode.HIDDEN, diagnostics.mode());
            diagnostics.cycleOverlay();
            assertEquals(GameDiagnostics.Mode.FULL, diagnostics.mode());
            diagnostics.toggleDetail();
            diagnostics.cycleOverlay();
            assertEquals(GameDiagnostics.Mode.TIMESTAMP, diagnostics.mode());
        }
        diagnostics.resume();
        await(() -> clock.seals.get() == 2);
        assertEquals(before + 1, clock.polls.get());
        assertEquals(3, clock.toggles.get());
        assertEquals("00:00:00.000", readText());
        long[] offsets = {1, 999, 1000, 59999, 60000, 3599999, 3600000, 360000000};
        String[] expected = {"00:00:00.001", "00:00:00.999", "00:00:01.000", "00:00:59.999",
                "00:01:00.000", "00:59:59.999", "01:00:00.000", "100:00:00.000"};
        for (int i = 0; i < offsets.length; i++) {
            clock.ms = 12345 + offsets[i];
            assertEquals(expected[i], readText());
        }
        diagnostics.cycleOverlay();
        assertEquals(View.GONE, stamp.getVisibility());
        assertTrue(diagnostics.recording());
        diagnostics.cycleOverlay();
        assertEquals(View.GONE, stamp.getVisibility());
        diagnostics.cycleOverlay();
        assertEquals("100:00:00.000", readText());
        stop();
        String[] rows = new String(export(), StandardCharsets.UTF_8).trim().split("\n");
        assertEquals(4, rows.length); // start, session_start, activity_resume, end
        assertEquals(12345, new JSONObject(rows[0]).getLong("t_ms"));
        assertEquals("recording_end", new JSONObject(rows[3]).getString("kind"));
        assertEquals(360012345, new JSONObject(rows[3]).getLong("t_ms"));
        start();
        assertEquals("00:00:00.000", readText());
        stop();
    }

    @Test @GraphicsMode(GraphicsMode.Mode.NATIVE)
    public void syntheticDrawMapsIntoOneExportedWindowAcrossSurfaceGap() throws Exception {
        diagnostics.resume();
        start();
        diagnostics.cycleOverlay();
        diagnostics.cycleOverlay();
        assertFalse(stamp.isFocusable());
        assertFalse(stamp.isClickable());
        diagnostics.boundary("surface_destroyed");
        diagnostics.pause();
        assertEquals(View.GONE, stamp.getVisibility());
        await(() -> clock.seals.get() == 3);
        clock.ms = 3735339;
        diagnostics.resume();
        diagnostics.boundary("surface_created");
        diagnostics.event("context_adopted");
        await(() -> clock.seals.get() == 5);
        clock.ms += 10;
        assertEquals("01:02:03.004", readText());
        assertEquals(View.VISIBLE, stamp.getVisibility());
        Bitmap image = Bitmap.createBitmap(960, 540, Bitmap.Config.ARGB_8888);
        Canvas canvas = new Canvas(image);
        canvas.drawColor(0xff174f50);
        stamp.measure(0, 0);
        stamp.layout(0, 0, stamp.getMeasuredWidth(), stamp.getMeasuredHeight());
        canvas.translate(image.getWidth() - stamp.getWidth() - 8, image.getHeight() - stamp.getHeight() - 8);
        stamp.draw(canvas);
        assertNotEquals(0xff174f50, image.getPixel(944, 520));
        long drawTime = clock.ms;
        clock.ms += 10;
        clock.window = true;
        stop();
        byte[] data = export();
        long origin = -1;
        int windows = 0, starts = 0, ends = 0;
        for (String line : new String(data, StandardCharsets.UTF_8).split("\n")) {
            JSONObject row = new JSONObject(line);
            switch (row.getString("kind")) {
                case "recording_start" -> { origin = row.getLong("t_ms"); ++starts; }
                case "recording_end" -> ++ends;
                case "dropped" -> fail("dropped data");
                case "window" -> {
                    ++windows;
                    long end = row.getLong("t_ms");
                    assertTrue(end >= drawTime && end - row.getLong("duration_ms") <= drawTime);
                }
            }
        }
        assertEquals(1, windows);
        assertEquals(1, starts);
        assertEquals(1, ends);
        assertEquals(3723004, drawTime - origin);
        File out = new File(System.getProperty("user.home"), "timestamp-fixture");
        Files.createDirectories(out.toPath());
        Files.write(new File(out, "synthetic.jsonl").toPath(), data);
        try (FileOutputStream png = new FileOutputStream(new File(out, "synthetic.png"))) {
            assertTrue(image.compress(Bitmap.CompressFormat.PNG, 100, png));
        }
    }
}
