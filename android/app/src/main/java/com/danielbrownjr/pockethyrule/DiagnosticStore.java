package com.danielbrownjr.pockethyrule;

import android.content.Context;
import android.net.Uri;
import android.os.Build;
import android.view.Display;
import java.io.IOException;
import java.io.OutputStream;
import java.nio.ByteBuffer;
import java.nio.channels.FileChannel;
import java.nio.charset.StandardCharsets;
import java.nio.file.Files;
import java.nio.file.LinkOption;
import java.nio.file.Path;
import java.nio.file.StandardCopyOption;
import java.nio.file.StandardOpenOption;
import java.security.MessageDigest;
import java.security.NoSuchAlgorithmException;
import java.time.Instant;
import java.time.ZoneOffset;
import java.time.format.DateTimeFormatter;
import java.util.Locale;
import java.util.UUID;
import java.util.regex.Matcher;
import java.util.regex.Pattern;
import org.json.JSONArray;
import org.json.JSONException;
import org.json.JSONObject;

/** One writer on the engine's diagnostics worker. No rendering or frame callbacks do file I/O. */
final class DiagnosticStore {
    static final int MAX_FILES = 3;
    static final int MAX_BYTES = 4 * 1024 * 1024;
    private static final int END_RESERVE = 128;
    private static final long SYNC_MS = 10_000;
    private static final Pattern LABEL = Pattern.compile("[a-zA-Z0-9 ._()+,-]{1,96}");
    private static final Pattern GLES = Pattern.compile("^(?:OpenGL ES )?[0-9]+\\.[0-9]+(?:\\.[0-9]+)?");
    private static final DateTimeFormatter UTC = DateTimeFormatter
            .ofPattern("uuuuMMdd'T'HHmmss'Z'", Locale.ROOT).withZone(ZoneOffset.UTC);
    private static final String[] STATS = {
            "steps", "presented", "skipped", "intervals", "over_budget", "long_frames",
            "duration_ms", "steps_per_sec", "presented_per_sec", "mean_ms", "p50_ms",
            "p95_ms", "p99_ms", "max_ms", "sim_ms", "render_ms", "swap_ms"
    };

    private FileChannel file;
    private long bytes, lastSync, latest;
    private String lastGpu, lastDisplay;
    private Boolean lastTimerSupport;
    private int lastPending = -1;
    private volatile String status = "Recording unavailable. Check free space.";
    private volatile boolean recording;

    private DiagnosticStore() {}

    boolean isRecording() { return recording; }
    String status() { return status; }

    private static Path slot(Path directory, int index) throws IOException {
        Path path = directory.resolve("recording-" + index + ".jsonl");
        if (Files.exists(path, LinkOption.NOFOLLOW_LINKS) &&
                !Files.isRegularFile(path, LinkOption.NOFOLLOW_LINKS))
            throw new IOException("Invalid recording slot");
        return path;
    }

    private static Path directory(Context context) throws IOException {
        Path dir = context.getFilesDir().toPath().resolve("diagnostics");
        if (Files.exists(dir, LinkOption.NOFOLLOW_LINKS) &&
                !Files.isDirectory(dir, LinkOption.NOFOLLOW_LINKS))
            throw new IOException("Invalid diagnostics directory");
        return dir;
    }

    static DiagnosticStore start(Context context, Display display, long sessionMs) {
        return start(context, display, sessionMs, System.currentTimeMillis());
    }

    static DiagnosticStore start(Context context, Display display, long sessionMs, long utcMs) {
        DiagnosticStore store = new DiagnosticStore();
        try {
            Path dir = directory(context);
            Files.createDirectories(dir);
            // Rotate only these private slots. A process interruption leaves the
            // previous recording in one of the other slots until the next start.
            for (int i = MAX_FILES - 1; i > 0; i--) {
                Path previous = slot(dir, i - 1);
                if (Files.exists(previous)) {
                    Files.move(previous, slot(dir, i), StandardCopyOption.ATOMIC_MOVE,
                            StandardCopyOption.REPLACE_EXISTING);
                }
            }
            store.file = FileChannel.open(slot(dir, 0), StandardOpenOption.WRITE, StandardOpenOption.CREATE_NEW);
            store.recording = true;
            store.status = "Recording";
            JSONObject current = mode(display);
            store.lastDisplay = current == null ? null : current.toString();
            // UTC labels this file only. The overlay and every interval still use sessionMs.
            store.append(row("recording_start", sessionMs)
                    .put("start_utc_ms", utcMs)
                    .put("recording_id", hex(UUID.randomUUID().getLeastSignificantBits()))
                    .put("model", label(Build.MODEL)).put("android", label(Build.VERSION.RELEASE))
                    .put("sdk", Build.VERSION.SDK_INT).put("version_name", BuildConfig.VERSION_NAME)
                    .put("version_code", BuildConfig.VERSION_CODE).put("build", BuildConfig.QUALIFICATION_BUILD)
                    .put("display", current));
            // Metadata only. The native clock starts at game entry. Recording starts
            // at operator opt-in, and no preceding activity or samples are retained.
            store.append(row("event", 0).put("name", "session_start"));
            store.sync();
        } catch (IOException | JSONException | RuntimeException error) {
            store.fail();
        }
        return store;
    }

    private static String label(String value) {
        return value != null && LABEL.matcher(value).matches() && !value.contains("..") ? value : "unknown";
    }

    private static JSONObject mode(Display display) throws JSONException {
        if (display == null || !display.isValid()) return null;
        Display.Mode mode = display.getMode();
        return new JSONObject().put("width", mode.getPhysicalWidth()).put("height", mode.getPhysicalHeight())
                .put("mode_hz", mode.getRefreshRate()).put("refresh_hz", display.getRefreshRate());
    }

    void display(Display display, long sessionMs) {
        if (!recording) return;
        try {
            JSONObject current = mode(display);
            if (current == null || current.toString().equals(lastDisplay)) return;
            lastDisplay = current.toString();
            append(row("display", sessionMs).put("display", current));
        } catch (IOException | JSONException | RuntimeException error) {
            fail();
        }
    }

    private static boolean roomDecision(String name) {
        return switch (name) {
            case "floor_reuse", "pot_reuse", "room_patch", "floor_refused_01", "floor_refused_21",
                    "floor_refused_22", "floor_refused_23", "floor_refused_24", "floor_refused_25",
                    "floor_refused_26", "floor_refused_27", "floor_refused_28", "floor_refused_29",
                    "floor_refused_30", "floor_refused_31", "floor_refused_32" -> true;
            default -> false;
        };
    }

    // Accept codes from the native probes and activity lifecycle, never arbitrary text.
    private static boolean eventCode(String name) {
        return switch (name) {
            case "unknown", "play", "loading", "transition", "interface", "paused", "suspended",
                    "settings", "context_recovery", "session_end", "activity_resume", "activity_pause",
                    "activity_destroy", "surface_created", "surface_changed", "surface_destroyed",
                    "surface_active", "surface_suspended", "focus_lost", "focus_gained",
                    "window_focus_lost", "window_focus_gained", "menu_open", "return_selected",
                    "input_released", "audio_pause", "audio_resume", "audio_closed", "swap_policy",
                    "swap_policy_unavailable", "resume_policy_ok", "resume_policy_failed",
                    "draw_without_swap", "render_device_reset",
                    "context_loss", "gl_error", "context_recovery_failed", "context_created",
                    "context_readopted", "context_adopted", "hd2d_path", "flat_path",
                    "surface_unavailable", "room_mesh", "outdoor_mesh", "terrain_wait", "terrain_upload" -> true;
            default -> false;
        };
    }

    void event(String name, long sessionMs) {
        event(name, sessionMs, null);
    }

    private void event(String name, long sessionMs, JSONObject nativeEvent) {
        if (!recording || name == null) return;
        boolean decision = roomDecision(name);
        if (!decision && !eventCode(name)) return;
        try {
            JSONObject row = row("event", sessionMs).put("name", name);
            if (!decision && nativeEvent != null) number(nativeEvent, row, "duration_ms");
            append(row);
            if (recording && name.equals("activity_pause")) sync();
        } catch (IOException | JSONException | RuntimeException error) {
            fail();
        }
    }

    /** The live overlay and any unrecognized fields are deliberately excluded. */
    void ingest(JSONObject poll) {
        if (!recording || poll == null) return;
        try {
            long now = poll.optLong("t_ms", latest);
            JSONObject info = poll.optJSONObject("gpu");
            if (info != null) {
                JSONObject gpu = new JSONObject();
                for (String key : new String[]{"vendor", "renderer"})
                    gpu.put(key, label(info.optString(key, "")));
                // Driver version strings can append build identifiers and paths.
                Matcher version = GLES.matcher(info.optString("gles", ""));
                gpu.put("gles", version.find() ? version.group() : "unknown");
                for (String key : new String[]{"float", "indexed", "manual_limit"})
                    if (info.opt(key) instanceof Boolean) gpu.put(key, info.opt(key));
                for (String key : new String[]{"targets", "buffers", "texture", "swap_interval"})
                    number(info, gpu, key);
                String audio = info.optString("audio", "");
                gpu.put("audio", switch (audio) {
                    case "off", "open", "unavailable", "closed" -> audio;
                    default -> "unknown";
                });
                String compact = gpu.toString();
                if (!compact.equals(lastGpu)) {
                    append(row("gpu", now).put("gpu", gpu));
                    lastGpu = compact;
                }
            }
            JSONArray events = poll.optJSONArray("events");
            for (int i = 0; recording && events != null && i < events.length(); i++) {
                JSONObject item = events.optJSONObject(i);
                if (item != null) event(item.optString("name", ""), item.optLong("t_ms", now), item);
            }
            JSONArray windows = poll.optJSONArray("windows");
            for (int i = 0; recording && windows != null && i < windows.length(); i++) {
                JSONObject item = windows.optJSONObject(i);
                if (item == null) continue;
                JSONObject window = row("window", item.optLong("t_ms", now));
                for (String key : STATS) number(item, window, key);
                append(window);
            }
            JSONArray gaps = poll.optJSONArray("gaps");
            for (int i = 0; recording && gaps != null && i < gaps.length(); i++) {
                JSONObject item = gaps.optJSONObject(i);
                if (item == null) continue;
                String phase = item.optString("phase");
                JSONObject gap = row("event", item.optLong("t_ms", now))
                        .put("name", "presentation_gap")
                        .put("phase", eventCode(phase) ? phase : "unknown")
                        .put("complete", item.optBoolean("complete"));
                if (item.has("start_phase")) {
                    String start = item.optString("start_phase");
                    gap.put("start_phase", eventCode(start) ? start : "unknown");
                }
                for (String key : new String[]{"start_ms", "duration_ms", "render_ms", "swap_ms"})
                    nullableNumber(item, gap, key);
                append(gap);
            }
            JSONObject timing = poll.optJSONObject("gpu_timing");
            if (recording && timing != null) {
                boolean supported = timing.optBoolean("supported");
                int pending = timing.optInt("pending", -1);
                if (pending < 0 || pending > 6) pending = -1;
                if (lastTimerSupport == null || supported != lastTimerSupport ||
                        pending != lastPending ||
                        timing.optInt("samples") > 0 || timing.optInt("discarded") > 0) {
                    JSONObject gpuTiming = row("event", now).put("name", "gpu_timing").put("supported", supported);
                    if (pending >= 0) gpuTiming.put("pending", pending);
                    for (String key : new String[]{"samples", "discarded", "first_ms", "last_ms", "mean_ms", "max_ms"})
                        nullableNumber(timing, gpuTiming, key);
                    append(gpuTiming);
                    lastTimerSupport = supported;
                    lastPending = pending;
                }
            }
            long dropped = poll.optLong("dropped");
            if (recording && dropped > 0) append(row("dropped", now).put("count", dropped));
            if (recording && latest - lastSync >= SYNC_MS) sync();
        } catch (IOException | JSONException | RuntimeException error) {
            fail();
        }
    }

    private static void nullableNumber(JSONObject source, JSONObject target, String key) throws JSONException {
        target.put(key, JSONObject.NULL);
        number(source, target, key);
    }

    private static void number(JSONObject source, JSONObject target, String key) throws JSONException {
        Object value = source.opt(key);
        if (value instanceof Number && Double.isFinite(((Number) value).doubleValue()))
            target.put(key, value);
    }

    private static JSONObject row(String kind, long ms) throws JSONException {
        return new JSONObject().put("v", 1).put("kind", kind).put("t_ms", Math.max(0, ms));
    }

    private void append(JSONObject row) throws IOException {
        latest = Math.max(latest, row.optLong("t_ms"));
        byte[] line = (row.toString() + "\n").getBytes(StandardCharsets.UTF_8);
        if (bytes + line.length > MAX_BYTES - END_RESERVE) {
            finish("limit", latest);
            return;
        }
        write(line);
    }

    private void write(byte[] line) throws IOException {
        ByteBuffer buffer = ByteBuffer.wrap(line);
        while (buffer.hasRemaining()) {
            if (file.write(buffer) <= 0) throw new IOException("Recording write stalled");
        }
        bytes += line.length;
    }

    private void sync() throws IOException {
        file.force(true);
        lastSync = latest;
    }

    void close(long sessionMs) { finish("stopped", sessionMs); }
    void interrupt(long sessionMs) { finish("interrupted", sessionMs); }

    private void finish(String reason, long sessionMs) {
        if (!recording) return;
        try {
            JSONObject end = row("recording_end", Math.max(sessionMs, latest)).put("reason", reason);
            write((end.toString() + "\n").getBytes(StandardCharsets.UTF_8));
            sync();
            file.close();
            status = reason.equals("limit") ? "Saved · 4 MiB limit reached" : "Recording saved";
            recording = false;
        } catch (IOException | JSONException | RuntimeException error) {
            fail();
        }
    }

    private void fail() {
        status = "Recording stopped. Check device storage.";
        recording = false;
        if (file != null) {
            try { file.close(); } catch (IOException ignored) {}
        }
    }

    private static Path latest(Context context) throws IOException {
        Path dir = directory(context);
        for (int i = 0; i < MAX_FILES; i++) {
            Path candidate = slot(dir, i);
            if (Files.exists(candidate) && Files.size(candidate) > 0) return candidate;
        }
        return null;
    }

    private static String hex(long bits) {
        return String.format(Locale.ROOT, "%016x", bits);
    }

    private static String title(byte[] data, int end, long exportUtcMs) throws IOException {
        int length = 0;
        while (length < end && data[length] != '\n') length++;
        if (length > 4096) throw new IOException("Invalid recording header");
        try {
            JSONObject header = new JSONObject(new String(data, 0, length, StandardCharsets.UTF_8));
            if (!"recording_start".equals(header.optString("kind"))) throw new IOException("Missing start");
            String version = header.optString("version_name", "");
            if (version.length() > 48 || !version.matches("[0-9A-Za-z]+([.-][0-9A-Za-z]+)*"))
                version = "unknown";
            else if (version.startsWith("0.1.0-alpha.")) version = version.substring("0.1.0-".length());

            long start = header.optLong("start_utc_ms", -1);
            String time = start >= 0 ? UTC.format(Instant.ofEpochMilli(start))
                    : "exported-" + UTC.format(Instant.ofEpochMilli(exportUtcMs));
            String id = header.optString("recording_id", "");
            if (!id.matches("[a-f0-9]{16}")) {
                // Older recordings have no random tag. Keep the same short content
                // fingerprint even when the picker opens on a different day.
                MessageDigest digest = MessageDigest.getInstance("SHA-256");
                digest.update(data, 0, end);
                id = hex(ByteBuffer.wrap(digest.digest()).getLong());
            }
            return "PocketHyrule-" + version + "-" + time + "-" + id + "-diagnostics.jsonl";
        } catch (JSONException | NoSuchAlgorithmException error) {
            throw new IOException("Invalid recording header", error);
        }
    }

    // Pin the bounded, complete rows to their proposed title while the picker is open.
    // Slot 0 may later refer to a different recording.
    static final class Export {
        final String title;
        private final byte[] data;
        private final int end;

        private Export(byte[] data, int end, long exportUtcMs) throws IOException {
            this.data = data;
            this.end = end;
            title = title(data, end, exportUtcMs);
        }

        // The launcher uses a new ACTION_CREATE_DOCUMENT result for every copy.
        void write(Context context, Uri destination) throws IOException {
            if (!"content".equals(destination.getScheme())) throw new IOException("Invalid destination");
            try (OutputStream out = context.getContentResolver().openOutputStream(destination, "wt")) {
                if (out == null) throw new IOException("No destination stream");
                out.write(data, 0, end);
                out.flush();
            }
        }
    }

    static Export prepareExport(Context context, long exportUtcMs) throws IOException {
        Path source = latest(context);
        if (source == null) return null;
        byte[] data;
        try (FileChannel input = FileChannel.open(source, StandardOpenOption.READ, LinkOption.NOFOLLOW_LINKS)) {
            long length = input.size();
            if (length < 1 || length > MAX_BYTES) throw new IOException("Invalid recording size");
            data = new byte[(int) length];
            ByteBuffer bytes = ByteBuffer.wrap(data);
            while (bytes.hasRemaining()) {
                if (input.read(bytes) <= 0) throw new IOException("Incomplete recording");
            }
        }
        // A process killed during a write may leave a partial final row.
        int end = data.length;
        while (end > 0 && data[end - 1] != '\n') end--;
        if (end == 0) throw new IOException("No complete records");
        return new Export(data, end, exportUtcMs);
    }
}
