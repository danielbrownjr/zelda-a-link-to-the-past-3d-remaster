package com.danielbrownjr.pockethyrule;

import android.graphics.Rect;
import java.io.IOException;
import java.nio.ByteBuffer;
import java.nio.channels.FileChannel;
import java.nio.channels.FileLock;
import java.nio.file.Files;
import java.nio.file.Path;
import java.nio.file.StandardOpenOption;
import java.util.Arrays;
import java.util.concurrent.TimeUnit;
import java.util.zip.CRC32;

/** JDK-only tests for the global controller file, process locks and layout matrix. */
public final class TouchConfigHost {
    private static final String NAME = "touch-controls-v1.bin";
    private static final TouchGeometry.Area STANDARD =
            new TouchGeometry.Area(800, 375, 1, 0, 0, 0, 0, null);

    public static void main(String[] args) throws Exception {
        Path root = Path.of(args[0]);
        if (args.length == 2) {
            contender(root, args[1]);
            return;
        }
        geometry();
        migrate(Files.createDirectory(root.resolve("migrate")));
        settings(Files.createDirectory(root.resolve("settings")));
        damage(Files.createDirectory(root.resolve("damage")));
        failedWrite(Files.createDirectory(root.resolve("failure")));
        concurrency(Files.createDirectory(root.resolve("concurrency")));
    }

    private static void valid(TouchGeometry g, TouchGeometry.Area a) {
        float gap = 2 * a.density;
        float[] t = g.targets;
        assert g.error == null : a.width + "x" + a.height + " " + g.error;
        assert t.length == 40;
        for (int i = 0; i < t.length; i += 4) {
            float l = t[i] - t[i + 2] / 2, r = t[i] + t[i + 2] / 2;
            float top = t[i + 1] - t[i + 3] / 2, b = t[i + 1] + t[i + 3] / 2;
            assert l >= a.left && r <= a.width - a.right && top >= a.top && b <= a.height - a.bottom;
            int hs = Math.max(1, a.height / 224);
            assert top >= Math.round(.19f * a.height);
            assert top > (a.height - 224 * hs) / 2 + 32 * hs;
            assert t[i + 2] >= 48 * a.density && t[i + 3] >= 48 * a.density;
            for (Rect o : g.obstacles)
                assert l >= o.right + gap || r <= o.left - gap || top >= o.bottom + gap || b <= o.top - gap;
            for (int j = 0; j < i; j += 4)
                assert l >= t[j] + t[j + 2] / 2 + gap || r <= t[j] - t[j + 2] / 2 - gap ||
                        top >= t[j + 1] + t[j + 3] / 2 + gap || b <= t[j + 1] - t[j + 3] / 2 - gap;
        }
        assert t[12] > t[24] && t[17] > t[21]; // never flip A/Y or B/X
        int q = 4 * TouchConfig.QD;
        float aim = 25 * a.density;
        assert t[q] - t[q + 2] / 2 >= a.left + aim && t[q] + t[q + 2] / 2 <= a.width - a.right - aim;
        assert t[q + 1] - t[q + 3] / 2 >= a.top + aim && t[q + 1] + t[q + 3] / 2 <= a.height - a.bottom - aim;
        assert g.wheel != null && g.wheel.length == 4;
        float pitch = g.wheel[2], sign = g.wheel[3];
        assert pitch >= 48 * a.density && Math.abs(sign) == 1;
        assert Math.hypot(g.wheel[0] - t[q], g.wheel[1] - t[q + 1]) <= 64 * a.density;
        float rail = g.wheel[0] + 2 * pitch * sign;
        assert (rail - t[q]) * sign >= (pitch + t[q + 2]) / 2 + gap;
        float x = g.wheel[0] + pitch * sign / 2, y = g.wheel[1];
        float l = x - pitch * 2, r = x + pitch * 2, top = y - pitch * 1.5f, b = y + pitch * 1.5f;
        assert l >= a.left && r <= a.width - a.right && top >= a.top && b <= a.height - a.bottom;
        assert l >= t[0] + t[2] / 2 + gap || r <= t[0] - t[2] / 2 - gap ||
                top >= t[1] + t[3] / 2 + gap || b <= t[1] - t[3] / 2 - gap;
        for (int i = 0; i < g.obstacles.length; i++) {
            if (i == g.obstacles.length - 2) continue; // The modal wheel can cover the central play field.
            Rect o = g.obstacles[i];
            assert l >= o.right + gap || r <= o.left - gap || top >= o.bottom + gap || b <= o.top - gap;
        }
    }

    private static void geometry() {
        int[][] sizes = {{568,320}, {640,360}, {800,375}, {960,432}, {1024,768}, {1280,800}};
        double maxOffset = 0;
        int count = 0, fit = 0, rejected = 0;
        for (int[] size : sizes) for (int d = 1; d <= 4; d++) for (int rotation = 0; rotation < 2; rotation++) {
            int w = d * size[0], h = d * size[1];
            Rect[] blocked = {new Rect(8*d, 8*d, 108*d, 44*d),
                    new Rect(12*d, h - 40*d, 98*d, h - 12*d),
                    new Rect(w/2 - 32*d, TouchGeometry.hudBottom(h), w/2 + 32*d, TouchGeometry.hudBottom(h) + 48*d),
                    new Rect(w - 130*d, h - 40*d, w - 8*d, h - 8*d)};
            TouchGeometry.Area a = new TouchGeometry.Area(w, h, d, (rotation == 0 ? 32 : 8)*d, 10*d,
                    (rotation == 0 ? 8 : 32)*d, 18*d, blocked);
            for (int preset = 0; preset < 2; preset++) for (int hand = 0; hand < 2; hand++) {
                TouchConfig c = new TouchConfig();
                c.preset = preset;
                c.left = hand == 1;
                TouchGeometry g = TouchGeometry.solve(c, a);
                valid(g, a);
                count++;
                assert c.left == (g.targets[0] > w/2);
                assert c.left == (g.targets[36] < w/2);
                assert c.left == (g.wheel[3] == 1);
                maxOffset = Math.max(maxOffset, Math.hypot(g.wheel[0] - g.targets[36], g.wheel[1] - g.targets[37]) / d);
                for (int i = 0; i < TouchConfig.COUNT; i++)
                    TouchGeometry.move(c, a, i, g.targets[4*i], g.targets[4*i + 1]);
                TouchGeometry fixed = TouchGeometry.solve(c, a);
                float[] anchored = fixed.targets;
                for (int i = 0; i < anchored.length; i++) assert Math.abs(anchored[i] - g.targets[i]) < .25;
                for (int theme = 0; theme < 4; theme++) for (int mode = 0; mode < 3; mode++) {
                    c.mode = mode;
                    c.theme = theme;
                    c.analog = !c.analog;
                    c.tapSelect = !c.tapSelect;
                    c.contrast = !c.contrast;
                    c.opacity = mode == 1 ? 20 : 100;
                    g = TouchGeometry.solve(c, a);
                    valid(g, a);
                    assert Arrays.equals(anchored, g.targets);
                    assert Arrays.equals(fixed.wheel, g.wheel);
                }
                c.resetLayout();
                for (int scale = 75; scale <= 150; scale++) {
                    Arrays.fill(c.scales(), scale);
                    TouchGeometry resized = TouchGeometry.solve(c, a);
                    if (resized.error == null) {
                        valid(resized, a);
                        fit++;
                    } else {
                        assert !resized.error.isBlank();
                        rejected++;
                    }
                }
            }
        }
        assert count == 192 && fit + rejected == 14592 && fit > 0 && rejected > 0;
        System.out.println("PASS 192 preset layouts, 6 displays, 4 densities, both rotations/hands/presets, "
                + "2304 theme/mode comparisons, anchor error <0.25 px");
        System.out.println("PASS QD and wheel bounds, movement, safe edges, 25 dp slide, 48 dp cells, "
                + "rail clear of QD, max preset wheel offset " + maxOffset + " dp");
        System.out.println("PASS 75-150% integer sweeps, " + fit + " fit, " + rejected + " rejected");
        TouchConfig c = new TouchConfig();
        assert TouchGeometry.solve(c, new TouchGeometry.Area(270, 140, 1, 0, 0, 0, 0, null)).error != null;
        assert TouchGeometry.solve(c, new TouchGeometry.Area(800, 375, Float.NaN, 0, 0, 0, 0, null)).error != null;
        assert TouchGeometry.solve(c, new TouchGeometry.Area(800, 375, 1, 0, 0, 0, 0,
                new Rect[]{new Rect(0, 0, 800, 375)})).error != null;
        TouchGeometry.move(c, STANDARD, 0, 400, 270);
        assert TouchGeometry.solve(c, STANDARD).error != null;
        c.resetLayout();
        valid(TouchGeometry.solve(c, STANDARD), STANDARD);
        TouchGeometry.move(c, STANDARD, TouchConfig.QD, STANDARD.width - 28, 190);
        assert TouchGeometry.solve(c, STANDARD).error.contains("25 dp");
        TouchGeometry.move(c, STANDARD, TouchConfig.QD, 265, 235);
        assert TouchGeometry.solve(c, STANDARD).error != null; // No nearby wheel clears movement.
        assert TouchConfig.group(TouchConfig.QD) == TouchConfig.group(3);
        System.out.println("PASS impossible fit, nonfinite density, diagnostics, central exclusion and reset");
    }

    private static void reject(TouchStore s, TouchConfig c, TouchGeometry.Area a, boolean restore) {
        try {
            s.apply(c, a, restore);
            throw new AssertionError("invalid Apply succeeded");
        } catch (IOException e) {
            assert !e.getMessage().isBlank();
        }
    }

    // Independent v1 writer. The old schema has no style flag or QD entry.
    private static byte[] legacy(int flags) {
        ByteBuffer b = ByteBuffer.allocate(353);
        b.putInt(0x50544843).putInt(1).putLong(27);
        b.put(new byte[]{2, 2, 84, 1, (byte) flags, 87, 42, 50, 93});
        for (int profile = 0; profile < 4; profile++) {
            for (int key = 0; key < 9; key++) {
                b.put((byte) (86 + profile + key));
                b.putFloat(key > 0 ? -1 : profile % 2 == 0 ? .06f : .94f);
                b.putFloat(key > 0 ? -1 : .70f + profile * .01f);
            }
        }
        CRC32 crc = new CRC32();
        crc.update(b.array(), 0, b.position());
        return b.putInt((int) crc.getValue()).array();
    }

    private static void migrate(Path root) throws Exception {
        Path file = root.resolve(NAME), previous = root.resolve("touch-controls-v1.previous");
        TouchStore s = new TouchStore(root.toFile());
        Files.write(file, legacy(64));
        assert !s.read().usable; // Unknown flag under the old schema, even with a valid CRC.
        // A stored opt-out must override the new default across both schemas.
        byte[] optedOut = legacy(63 & ~4);
        Files.write(file, optedOut);
        TouchConfig saved = s.read().config;
        assert !saved.autoHide && Arrays.equals(optedOut, Files.readAllBytes(file));
        assert s.apply(saved.copy(), STANDARD, false).config.revision == 28;
        TouchConfig reopened = new TouchStore(root.toFile()).read().config;
        assert !reopened.autoHide && reopened.revision == 28;
        assert Arrays.deepEquals(saved.sizes, reopened.sizes) && Arrays.deepEquals(saved.anchors, reopened.anchors);
        assert Arrays.equals(optedOut, Files.readAllBytes(previous));
        Files.delete(previous);
        System.out.println("PASS v1 auto-hide opt-out and four profiles preserved across v2 Apply and restart");
        byte[] v1 = legacy(63);
        Files.write(file, v1);
        TouchStore.Result r = s.read();
        assert r.usable && r.warning == null;
        TouchConfig c = r.config;
        assert c.revision == 27 && c.theme == 2 && c.mode == 2 && c.opacity == 84 && c.preset == 1;
        assert c.left && c.analog && c.autoHide && c.haptics && c.contrast && c.reducedMotion && !c.tapSelect;
        assert Arrays.equals(c.groupOpacity, new int[]{87, 42, 50, 93});
        for (int profile = 0; profile < 4; profile++) {
            for (int key = 0; key < 9; key++) {
                assert c.sizes[profile][key] == 86 + profile + key;
                assert c.anchors[profile][2 * key] == (key > 0 ? -1 : profile % 2 == 0 ? .06f : .94f);
                assert c.anchors[profile][2 * key + 1] == (key > 0 ? -1 : .70f + profile * .01f);
            }
            assert c.sizes[profile][9] == (profile < 2 ? 100 : 125);
            assert c.anchors[profile][18] == -1 && c.anchors[profile][19] == -1;
        }
        assert Arrays.equals(v1, Files.readAllBytes(file)) && !Files.exists(previous);
        TouchConfig draft = c.copy();
        draft.tapSelect = true;
        TouchGeometry g = TouchGeometry.solve(draft, STANDARD);
        valid(g, STANDARD);
        TouchGeometry.move(draft, STANDARD, TouchConfig.QD, g.targets[36] + 1, g.targets[37]);
        assert draft.positions()[18] > 0;
        Files.createDirectory(previous);
        reject(s, draft, STANDARD, false);
        assert Arrays.equals(v1, Files.readAllBytes(file));
        Files.delete(previous);
        assert s.apply(draft, STANDARD, false).config.revision == 28;
        reject(s, c, STANDARD, false);
        assert Arrays.equals(v1, Files.readAllBytes(previous));
        byte[] v2 = Files.readAllBytes(file);
        assert v2.length == 389 && ByteBuffer.wrap(v2).getInt(4) == 2 && v2[20] == 127;
        TouchConfig reload = new TouchStore(root.toFile()).read().config;
        assert reload.tapSelect && reload.revision == 28;
        assert Arrays.deepEquals(draft.sizes, reload.sizes) && Arrays.deepEquals(draft.anchors, reload.anchors);
        assert Arrays.equals(draft.groupOpacity, reload.groupOpacity);
        System.out.println("PASS v1 migration, 4 profiles and flags, no writes on read or failed Apply, "
                + "v2 QD style/anchor, exact v1 backup, stale revision rejection");
    }

    private static void settings(Path root) throws Exception {
        Path file = root.resolve(NAME);
        Path profile = Files.createDirectories(root.resolve("qa-field"));
        Files.writeString(profile.resolve("settings"), "unchanged");
        TouchStore s = new TouchStore(root.toFile());
        TouchConfig c = s.read().config;
        assert !Files.exists(file) && c.mode == 1 && c.theme == 0 && c.opacity == 82 &&
                c.autoHide && !c.tapSelect && !c.haptics && !c.analog && !c.left &&
                !c.contrast && !c.reducedMotion && c.preset == TouchConfig.PHONE;
        System.out.println("PASS fresh Visible, hide on pad use, Royal Relic 82%, Gesture");
        long revision = 0;
        for (int mode = 0; mode < 3; mode++) for (int preset = 0; preset < 2; preset++)
            for (int hand = 0; hand < 2; hand++) {
                TouchConfig draft = c.copy();
                draft.mode = mode;
                draft.theme = preset * 2 + hand;
                draft.opacity = hand == 1 ? 25 : 100;
                draft.left = hand == 1;
                draft.preset = preset;
                draft.analog = !c.analog;
                draft.autoHide = draft.haptics = draft.contrast = draft.reducedMotion = draft.analog;
                draft.groupOpacity[3] = 20;
                draft.scales()[0] = 95;
                TouchGeometry.move(draft, STANDARD, 0, draft.left ? 690 : 110, 250);
                assert s.read().config.revision == revision;
                assert s.apply(draft, STANDARD, false).config.revision == ++revision;
                assert draft.revision == revision - 1;
                c = new TouchStore(root.toFile()).read().config;
                assert c.revision == revision && c.mode == draft.mode && c.theme == draft.theme;
                assert c.preset == preset && c.left == draft.left && c.opacity == draft.opacity;
                assert c.autoHide == draft.analog && c.haptics == draft.analog && c.analog == draft.analog;
                assert c.contrast == draft.analog && c.reducedMotion == draft.analog;
                assert Arrays.deepEquals(c.sizes, draft.sizes) && Arrays.deepEquals(c.anchors, draft.anchors);
                assert Arrays.equals(c.groupOpacity, draft.groupOpacity);
                reject(s, draft, STANDARD, false);
            }
        assert Arrays.stream(c.anchors).allMatch(pair -> pair[0] > 0);
        byte[] saved = Files.readAllBytes(file);
        TouchConfig draft = c.copy();
        TouchGeometry.move(draft, STANDARD, 3, 400, 245);
        reject(s, draft, STANDARD, false);
        draft.left = !draft.left;
        reject(s, draft, STANDARD, false);
        draft = c.copy();
        draft.positions()[0] = Float.NaN;
        reject(s, draft, STANDARD, false);
        draft = c.copy();
        draft.groupOpacity[0] = 19;
        reject(s, draft, STANDARD, false);
        assert Arrays.equals(saved, Files.readAllBytes(file));
        assert Files.readString(profile.resolve("settings")).equals("unchanged");
        System.out.println("PASS Apply-only revisions, all modes, presets, handed layouts, anchors, flags, "
                + "stale and invalid drafts, untouched adventure");
    }

    private static void damage(Path root) throws Exception {
        TouchStore s = new TouchStore(root.toFile());
        TouchConfig c = new TouchConfig();
        c.mode = TouchConfig.DISABLED;
        c = s.apply(c, STANDARD, false).config;
        c.mode = TouchConfig.VISIBLE;
        s.apply(c, STANDARD, false);
        Path file = root.resolve(NAME);
        byte[] good = Files.readAllBytes(file);
        assert good.length == 389;
        byte[] nan = good.clone();
        ByteBuffer.wrap(nan).putFloat(26, Float.NaN);
        CRC32 crc = new CRC32();
        crc.update(nan, 0, nan.length - 4);
        ByteBuffer.wrap(nan).putInt(nan.length - 4, (int) crc.getValue());
        byte[] bad = good.clone();
        bad[20] ^= 1;
        byte[] future = Arrays.copyOf(good, 4096);
        ByteBuffer.wrap(future).putInt(4, 3);
        TouchConfig damaged = null;
        for (byte[] bytes : new byte[][]{bad, nan, new byte[0], Arrays.copyOf(good, 52), future}) {
            Files.write(file, bytes);
            TouchStore.Result r = s.read();
            assert !r.usable && r.warning != null && r.config.mode == TouchConfig.DISABLED;
            assert r.config.revision < 0;
            if (damaged != null) reject(s, damaged, STANDARD, true);
            reject(s, r.config, STANDARD, false);
            assert Arrays.equals(bytes, Files.readAllBytes(file));
            damaged = r.config;
        }
        assert s.read().warning.contains("Newer");
        damaged.mode = TouchConfig.VISIBLE;
        assert s.apply(damaged, STANDARD, true).usable && s.read().config.mode == TouchConfig.VISIBLE;
        try (var paths = Files.newDirectoryStream(root, "touch-controls-preserved-*")) {
            assert Arrays.equals(future, Files.readAllBytes(paths.iterator().next()));
        }
        System.out.println("PASS damaged checksum, valid CRC with NaN, empty, truncation, previous revision "
                + "and unknown schema preserved through explicit recovery");
    }

    private static void failedWrite(Path root) throws Exception {
        TouchStore s = new TouchStore(root.toFile());
        TouchConfig c = s.apply(new TouchConfig(), STANDARD, false).config;
        byte[] original = Files.readAllBytes(root.resolve(NAME));
        Files.createDirectory(root.resolve("touch-controls-v1.previous"));
        c.mode = TouchConfig.INVISIBLE;
        reject(s, c, STANDARD, false);
        assert c.mode == TouchConfig.INVISIBLE && s.read().config.mode == TouchConfig.VISIBLE;
        assert Arrays.equals(original, Files.readAllBytes(root.resolve(NAME)));
        try (var paths = Files.newDirectoryStream(root, ".touch-*")) {
            assert !paths.iterator().hasNext();
        }
        System.out.println("PASS failed atomic publication keeps the original and the draft, no staging residue");
    }

    private static void await(Path path) throws Exception {
        long limit = System.nanoTime() + TimeUnit.SECONDS.toNanos(20);
        while (!Files.exists(path)) {
            if (System.nanoTime() > limit) throw new AssertionError("timeout " + path.getFileName());
            Thread.sleep(5);
        }
    }

    private static void contender(Path root, String name) throws Exception {
        TouchStore s = new TouchStore(root.toFile());
        TouchConfig draft = s.read().config;
        assert draft.revision == 1;
        draft.opacity = Integer.parseInt(name);
        Files.createFile(root.resolve("ready" + name));
        await(root.resolve("go"));
        Files.createFile(root.resolve("applying" + name));
        try {
            s.apply(draft, STANDARD, false);
            Files.createFile(root.resolve("won" + name));
        } catch (IOException e) {
            assert e.getMessage().contains("Reload");
            Files.createFile(root.resolve("stale" + name));
        }
    }

    private static void concurrency(Path root) throws Exception {
        TouchStore s = new TouchStore(root.toFile());
        s.apply(new TouchConfig(), STANDARD, false);
        Process[] children = new Process[2];
        for (int i = 0; i < children.length; i++) {
            children[i] = new ProcessBuilder(Path.of(System.getProperty("java.home"), "bin", "java").toString(),
                    "-ea", "-cp", System.getProperty("java.class.path"), TouchConfigHost.class.getName(),
                    root.toString(), String.valueOf(80 + i)).inheritIO().start();
        }
        await(root.resolve("ready80"));
        await(root.resolve("ready81"));
        byte[] before = Files.readAllBytes(root.resolve(NAME));
        try (FileChannel ch = FileChannel.open(root.resolve("touch-controls.lock"), StandardOpenOption.WRITE);
                FileLock held = ch.lock()) {
            assert held.isValid();
            Files.createFile(root.resolve("go"));
            await(root.resolve("applying80"));
            await(root.resolve("applying81"));
            Thread.sleep(150);
            assert Arrays.equals(before, Files.readAllBytes(root.resolve(NAME)));
        }
        for (Process p : children) assert p.waitFor(20, TimeUnit.SECONDS) && p.exitValue() == 0;
        int winner = Files.exists(root.resolve("won80")) ? 80 : 81;
        assert Files.exists(root.resolve("won" + winner)) && Files.exists(root.resolve("stale" + (161-winner)));
        assert s.read().config.revision == 2 && s.read().config.opacity == winner;
        System.out.println("PASS cross-process FileLock blocks two JVMs, revision race commits once, "
                + "stale editor must reload");
    }
}
