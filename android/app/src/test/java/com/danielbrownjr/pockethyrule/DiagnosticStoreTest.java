package com.danielbrownjr.pockethyrule;

import static org.junit.Assert.*;
import static org.robolectric.Shadows.shadowOf;

import android.content.Context;
import android.content.ContextWrapper;
import android.net.Uri;
import android.view.Display;
import android.view.WindowManager;
import java.io.ByteArrayOutputStream;
import java.io.File;
import java.io.IOException;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.StandardOpenOption;
import java.time.Instant;
import java.util.List;
import java.util.Locale;
import java.util.TimeZone;
import org.json.JSONArray;
import org.json.JSONObject;
import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.annotation.Config;

@RunWith(RobolectricTestRunner.class)
@Config(sdk = 30)
public final class DiagnosticStoreTest {
    private Context context;
    private Path root, recordings, latest;

    @Before public void isolatedStorage() throws IOException {
        Context app = RuntimeEnvironment.getApplication();
        root = Files.createTempDirectory(app.getCacheDir().toPath(), "private-test-");
        recordings = root.resolve("diagnostics");
        latest = recordings.resolve("recording-0.jsonl");
        context = new ContextWrapper(app) {
            @Override public File getFilesDir() { return root.toFile(); }
        };
    }

    @Test public void keepsOnlyExplicitDiagnosticFieldsAndSealedWindows() throws Exception {
        Display display = context.getSystemService(WindowManager.class).getDefaultDisplay();
        assertNull(DiagnosticStore.prepareExport(context, 0));
        assertFalse(Files.exists(recordings));
        DiagnosticStore store = DiagnosticStore.start(context, display, 100);
        assertTrue(store.isRecording());
        store.display(display, 110);
        JSONObject gpu = new JSONObject().put("vendor", "Synthetic GPU")
                .put("renderer", "Private /forbidden/path").put("gles", "OpenGL ES 3.2 V@forbidden")
                .put("audio", "open").put("float", true).put("indexed", true)
                .put("targets", 2).put("buffers", 2).put("texture", 8192)
                .put("swap_interval", -1).put("manual_limit", true).put("identifier", "forbidden");
        JSONObject window = new JSONObject().put("steps", 300).put("p95_ms", 18.5)
                .put("t_ms", 5100).put("save", "forbidden").put("max_ms", "forbidden");
        JSONObject poll = new JSONObject().put("t_ms", 5200).put("gpu", gpu)
                .put("events", new JSONArray().put(new JSONObject().put("name", "play").put("t_ms", 120)))
                .put("windows", new JSONArray().put(window)).put("dropped", 2)
                .put("live", new JSONObject().put("steps", 999));
        store.ingest(poll);
        store.ingest(new JSONObject().put("t_ms", 5500).put("gpu", gpu));
        store.event("content://forbidden", 5600);
        store.event("forbidden_identifier", 5650);
        store.event("activity_pause", 5700);
        store.close(6000);
        store.event("post_close", 6200);
        assertFalse(store.isRecording());
        List<String> lines = Files.readAllLines(latest);
        assertEquals(8, lines.size());
        for (String line : lines) {
            assertEquals(1, new JSONObject(line).getInt("v"));
            assertFalse(line.contains("forbidden"));
        }
        JSONObject start = new JSONObject(lines.get(0));
        assertEquals("recording_start", start.getString("kind"));
        assertEquals(100, start.getLong("t_ms"));
        assertEquals(BuildConfig.QUALIFICATION_BUILD, start.getString("build"));
        assertEquals(BuildConfig.VERSION_CODE, start.getInt("version_code"));
        assertTrue(start.getJSONObject("display").getInt("width") > 0);
        assertTrue(start.getJSONObject("display").has("mode_hz"));
        JSONObject origin = new JSONObject(lines.get(1));
        assertEquals("session_start", origin.getString("name"));
        assertEquals(0, origin.getLong("t_ms"));
        JSONObject savedGpu = new JSONObject(lines.get(2)).getJSONObject("gpu");
        assertEquals("OpenGL ES 3.2", savedGpu.getString("gles"));
        assertEquals("open", savedGpu.getString("audio"));
        assertEquals(-1, savedGpu.getInt("swap_interval"));
        assertEquals("play", new JSONObject(lines.get(3)).getString("name"));
        JSONObject saved = new JSONObject(lines.get(4));
        assertEquals("window", saved.getString("kind"));
        assertEquals(300, saved.getInt("steps"));
        assertEquals(18.5, saved.getDouble("p95_ms"), 0);
        assertEquals(2, new JSONObject(lines.get(5)).getInt("count"));
        assertEquals("activity_pause", new JSONObject(lines.get(6)).getString("name"));
        assertEquals("stopped", new JSONObject(lines.get(7)).getString("reason"));
    }

    @Test public void exportsGapAndGpuTimingAsVersionOneEvents() throws Exception {
        DiagnosticStore store = DiagnosticStore.start(context, null, 100);
        JSONObject gap = new JSONObject().put("t_ms", 1250).put("start_ms", 150)
                .put("phase", "focus_lost").put("duration_ms", 1100).put("complete", true)
                .put("renderer_path", "forbidden");
        JSONObject timer = new JSONObject().put("supported", false).put("samples", 0).put("discarded", 1);
        store.ingest(new JSONObject().put("t_ms", 1250).put("gaps", new JSONArray().put(gap))
                .put("gpu_timing", timer));
        store.ingest(new JSONObject().put("t_ms", 1260)
                .put("gpu_timing", new JSONObject().put("supported", false).put("samples", 0)));
        store.close(1300);
        List<String> lines = Files.readAllLines(latest);
        assertEquals(5, lines.size());
        JSONObject savedGap = new JSONObject(lines.get(2));
        assertEquals("event", savedGap.getString("kind"));
        assertEquals("presentation_gap", savedGap.getString("name"));
        assertEquals("focus_lost", savedGap.getString("phase"));
        assertFalse(savedGap.has("start_phase"));  // Do not infer the origin of older data.
        assertEquals(1100, savedGap.getInt("duration_ms"));
        assertTrue(savedGap.getBoolean("complete"));
        assertTrue(savedGap.isNull("swap_ms"));
        assertFalse(savedGap.has("renderer_path"));
        JSONObject savedTimer = new JSONObject(lines.get(3));
        assertEquals("event", savedTimer.getString("kind"));
        assertEquals("gpu_timing", savedTimer.getString("name"));
        assertEquals(1, savedTimer.getInt("discarded"));
        assertTrue(savedTimer.isNull("mean_ms"));
    }

    @Test public void preservesGapOriginPendingQueriesAndUntimedRoomDecisions() throws Exception {
        DiagnosticStore store = DiagnosticStore.start(context, null, 100);
        JSONObject gap = new JSONObject().put("start_phase", "play").put("phase", "transition")
                .put("start_ms", 180).put("t_ms", 480).put("duration_ms", 300).put("complete", true);
        JSONArray decisions = new JSONArray();
        for (String name : List.of("floor_reuse", "floor_refused_28", "pot_reuse", "room_patch", "floor_refused_99",
                "floor_refused_forbidden")) {
            decisions.put(new JSONObject().put("name", name).put("duration_ms", 0).put("t_ms", 470));
        }
        JSONObject timer = new JSONObject().put("supported", true).put("samples", 0)
                .put("discarded", 0).put("pending", 1);
        store.ingest(new JSONObject().put("gaps", new JSONArray().put(gap)).put("events", decisions)
                .put("t_ms", 480).put("gpu_timing", timer));
        for (int pending : new int[]{1, 6, 0}) {
            store.ingest(new JSONObject().put("t_ms", 500).put("gpu_timing", timer.put("pending", pending)));
        }
        store.close(510);
        List<String> lines = Files.readAllLines(latest);
        assertEquals(11, lines.size());
        int index = 2;
        for (String name : List.of("floor_reuse", "floor_refused_28", "pot_reuse", "room_patch")) {
            JSONObject decision = new JSONObject(lines.get(index++));
            assertEquals(name, decision.getString("name"));
            assertEquals(470, decision.getLong("t_ms"));
            assertFalse(decision.has("duration_ms"));
        }
        JSONObject saved = new JSONObject(lines.get(index++));
        assertEquals(1, saved.getInt("v"));
        assertEquals("presentation_gap", saved.getString("name"));
        assertEquals("play", saved.getString("start_phase"));
        assertEquals("transition", saved.getString("phase"));
        assertEquals(180, saved.getLong("start_ms"));
        assertEquals(480, saved.getLong("t_ms"));
        assertEquals(300, saved.getLong("duration_ms"));
        for (int pending : new int[]{1, 6, 0}) {
            JSONObject timing = new JSONObject(lines.get(index++));
            assertEquals("gpu_timing", timing.getString("name"));
            assertEquals(pending, timing.getInt("pending"));
            assertTrue(timing.isNull("mean_ms"));
        }
    }

    @Test public void exportsOnlyKnownResumeOutcomesOnTheSameTimeline() throws Exception {
        DiagnosticStore store = DiagnosticStore.start(context, null, 100);
        JSONArray events = new JSONArray();
        for (String code : List.of("surface_active", "resume_policy_ok", "resume_policy_failed",
                "resume_policy_driver_text"))
            events.put(new JSONObject().put("name", code).put("t_ms", 500));
        store.ingest(new JSONObject().put("t_ms", 510).put("events", events));
        store.close(530);
        List<String> lines = Files.readAllLines(latest);
        assertEquals(6, lines.size());
        int i = 2;
        for (String code : List.of("surface_active", "resume_policy_ok", "resume_policy_failed")) {
            JSONObject row = new JSONObject(lines.get(i++));
            assertEquals(code, row.getString("name"));
            assertEquals(500, row.getLong("t_ms"));
        }
    }

    @Test public void stopsAtByteLimitAndRotatesOnlyTheThreePrivateRecordings() throws Exception {
        DiagnosticStore full = DiagnosticStore.start(context, null, 0);
        JSONObject window = new JSONObject();
        for (String field : List.of("steps", "presented", "intervals", "duration_ms", "steps_per_sec",
                "presented_per_sec", "mean_ms", "p50_ms", "p95_ms", "p99_ms", "max_ms", "sim_ms",
                "render_ms", "swap_ms")) window.put(field, 12345);
        JSONArray batch = new JSONArray();
        for (int i = 0; i < 100; ++i) batch.put(window);
        JSONObject poll = new JSONObject().put("windows", batch);
        for (int i = 0; i < 250 && full.isRecording(); ++i) full.ingest(poll);
        assertFalse(full.isRecording());
        assertTrue(full.status().contains("limit"));
        assertTrue(Files.size(latest) <= 4L * 1024 * 1024);
        assertTrue(Files.size(latest) > 4L * 1024 * 1024 - 1024);
        List<String> rows = Files.readAllLines(latest);
        assertEquals("limit", new JSONObject(rows.get(rows.size() - 1)).getString("reason"));

        for (int i = 1; i <= 4; i++) {
            DiagnosticStore next = DiagnosticStore.start(context, null, i);
            next.interrupt(i + 1);
            try (var entries = Files.list(recordings)) { assertTrue(entries.count() <= 3); }
            long total = 0;
            for (File file : recordings.toFile().listFiles()) total += file.length();
            assertTrue(total <= 12L * 1024 * 1024);
        }
        for (int i = 0; i < 3; i++) {
            rows = Files.readAllLines(recordings.resolve("recording-" + i + ".jsonl"));
            assertEquals(4 - i, new JSONObject(rows.get(0)).getLong("t_ms"));
            assertEquals("interrupted", new JSONObject(rows.get(2)).getString("reason"));
        }
    }

    @Test public void interruptedWriteExportsOnlyCompleteLinesOfNewestRecording() throws Exception {
        DiagnosticStore.start(context, null, 0).close(20);
        DiagnosticStore.start(context, null, 100).interrupt(160);
        byte[] complete = Files.readAllBytes(latest);
        Files.write(latest, "{\"v\":".getBytes(StandardCharsets.UTF_8), StandardOpenOption.APPEND);
        Uri uri = Uri.parse("content://test/selected");
        ByteArrayOutputStream target = new ByteArrayOutputStream();
        shadowOf(context.getContentResolver()).registerOutputStreamSupplier(uri, () -> target);
        DiagnosticStore.prepareExport(context, 0).write(context, uri);
        assertArrayEquals(complete, target.toByteArray());
        assertTrue(Files.size(latest) > complete.length);
    }

    @Test public void usesRecordingUtcAndStableIdentityEvenWithIdenticalStartClocks() throws Exception {
        long utc = Instant.parse("2027-01-01T18:22:14.999Z").toEpochMilli();
        DiagnosticStore.start(context, null, 12345, utc).close(12600);
        JSONObject start = new JSONObject(Files.readAllLines(latest).get(0));
        assertEquals(utc, start.getLong("start_utc_ms"));
        assertEquals(12345, start.getLong("t_ms"));
        String id = start.getString("recording_id");
        assertTrue(id.matches("[0-9a-f]{16}"));
        String prefix = "PocketHyrule-" + BuildConfig.VERSION_NAME.replace("0.1.0-", "") + "-20270101T182214Z-";
        String expected = prefix + id + "-diagnostics.jsonl";
        byte[] original = Files.readAllBytes(latest);
        DiagnosticStore.Export pending = DiagnosticStore.prepareExport(context, utc + 5000);
        assertEquals(expected, pending.title);

        Locale locale = Locale.getDefault();
        TimeZone zone = TimeZone.getDefault();
        try {
            Locale.setDefault(Locale.forLanguageTag("ar-EG"));
            TimeZone.setDefault(TimeZone.getTimeZone("Pacific/Kiritimati"));
            assertEquals(expected, DiagnosticStore.prepareExport(context, 0).title);
            DiagnosticStore.start(context, null, 12345, utc).close(12600);
            String second = DiagnosticStore.prepareExport(context, 10).title;
            assertTrue(second.startsWith(prefix));
            assertNotEquals(expected, second);
        } finally {
            Locale.setDefault(locale);
            TimeZone.setDefault(zone);
        }

        // A second recording rotated the slots while the destination picker was open.
        Uri chosen = Uri.parse("content://local/original");
        ByteArrayOutputStream copy = new ByteArrayOutputStream();
        shadowOf(context.getContentResolver()).registerOutputStreamSupplier(chosen, () -> copy);
        pending.write(context, chosen);
        assertArrayEquals(original, copy.toByteArray());
    }

    @Test public void labelsHistoricalExportTimeAndKeepsItsOriginalVersionAndFingerprint() throws Exception {
        Files.createDirectories(recordings);
        String old = "{\"v\":1,\"kind\":\"recording_start\",\"t_ms\":500,\"version_name\":\"0.1.0-alpha.5.5\"}\n";
        Files.write(latest, old.getBytes(StandardCharsets.UTF_8));
        String first = DiagnosticStore.prepareExport(context, 0).title;
        assertTrue(first.matches("PocketHyrule-alpha\\.5\\.5-exported-19700101T000000Z-[0-9a-f]{16}-diagnostics\\.jsonl"));
        assertEquals(first.replace("19700101", "19700102"), DiagnosticStore.prepareExport(context, 86400000).title);
        assertArrayEquals(old.getBytes(StandardCharsets.UTF_8), Files.readAllBytes(latest));
        Files.write(latest, old.replace("0.1.0-alpha.5.5", "../unsafe").getBytes(StandardCharsets.UTF_8));
        assertTrue(DiagnosticStore.prepareExport(context, 0).title.startsWith("PocketHyrule-unknown-exported-"));
    }

    @Test public void storageFailureCannotRedirectRecordingsIntoSaveData() throws Exception {
        Path saves = Files.createDirectories(root.resolve("adventures/vanilla/saves"));
        Path sram = Files.write(saves.resolve("sram.dat"), "save".getBytes(StandardCharsets.UTF_8));
        Path settings = Files.write(saves.resolve("hd2d_settings.txt"), "settings".getBytes(StandardCharsets.UTF_8));
        Files.createSymbolicLink(recordings, saves);
        DiagnosticStore failed = DiagnosticStore.start(context, null, 0);
        assertFalse(failed.isRecording());
        assertTrue(failed.status().contains("storage"));
        failed.event("activity_resume", 50);
        failed.close(100);
        assertThrows(IOException.class, () -> DiagnosticStore.prepareExport(context, 0));
        assertFalse(Files.exists(latest));
        assertArrayEquals("save".getBytes(StandardCharsets.UTF_8), Files.readAllBytes(sram));
        assertArrayEquals("settings".getBytes(StandardCharsets.UTF_8), Files.readAllBytes(settings));
    }
}
