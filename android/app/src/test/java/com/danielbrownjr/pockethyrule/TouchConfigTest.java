package com.danielbrownjr.pockethyrule;

import static org.junit.Assert.*;

import android.graphics.Rect;
import java.io.File;
import java.io.IOException;
import java.nio.file.Files;
import org.junit.Rule;
import org.junit.Test;
import org.junit.rules.TemporaryFolder;
import org.junit.runner.RunWith;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.annotation.Config;

@RunWith(RobolectricTestRunner.class)
@Config(sdk = 30)
public final class TouchConfigTest {
    @Rule public TemporaryFolder files = new TemporaryFolder();

    private static TouchGeometry.Area landscape() {
        return new TouchGeometry.Area(2100, 984, 2.625f, 48, 0, 16, 36,
                new Rect[]{new Rect(960, 0, 1140, 126), new Rect(32, 880, 240, 950)});
    }

    @Test public void launcherAndSessionShareOneRevisionAndKeepThePreviousDraftIndependent() throws Exception {
        File root = files.getRoot();
        TouchStore launcher = new TouchStore(root), engine = new TouchStore(root);
        TouchConfig old = launcher.read().config;
        TouchConfig draft = engine.read().config;
        draft.mode = TouchConfig.INVISIBLE;
        draft.scales()[3] = 105;
        draft.theme = 3;
        draft.reducedMotion = true;
        draft.tapSelect = true;
        TouchStore.Result applied = engine.apply(draft, landscape(), false);
        draft.scales()[3] = 89;
        assertEquals(105, applied.config.scales()[3]);
        assertEquals(100, old.scales()[3]);
        assertEquals(0, old.revision);
        assertThrows(IOException.class, () -> launcher.apply(old, landscape(), false));
        TouchConfig fresh = launcher.read().config;
        assertEquals(TouchConfig.INVISIBLE, fresh.mode);
        assertEquals(105, fresh.scales()[3]);
        assertTrue(fresh.reducedMotion);
        assertTrue(fresh.tapSelect);
        assertFalse(old.tapSelect);
        assertEquals(3, fresh.theme);
        assertEquals(1, fresh.revision);
    }

    @Test public void damagedSettingsRequireExplicitRecoveryWithoutMutatingTheInput() throws Exception {
        File root = files.getRoot();
        File path = new File(root, "touch-controls-v1.bin");
        byte[] damaged = {1, 2, 3};
        Files.write(path.toPath(), damaged);
        TouchStore store = new TouchStore(root);
        TouchStore.Result loaded = store.read();
        assertFalse(loaded.usable);
        assertNotNull(loaded.warning);
        assertTrue(loaded.config.revision < 0);
        assertThrows(IOException.class, () -> store.apply(loaded.config, landscape(), false));
        assertArrayEquals(damaged, Files.readAllBytes(path.toPath()));
        TouchStore.Result saved = store.apply(loaded.config, landscape(), true);
        assertTrue(saved.usable);
        assertTrue(saved.config.revision > 0);
        assertTrue(loaded.config.revision < 0);
        assertNull(new TouchStore(root).read().warning);
    }

    @Test public void exclusionsAreCopiedAndFractionalDensityKeepsBoundsAndHandedGrips() {
        Rect badge = new Rect(32, 880, 240, 950);
        TouchGeometry.Area a = new TouchGeometry.Area(2100, 984, 2.625f, 48, 0, 16, 36,
                new Rect[]{badge});
        badge.set(0, 0, 2100, 984);
        assertEquals(32, a.exclusions[0].left);
        TouchConfig c = new TouchConfig();
        TouchGeometry old = TouchGeometry.solve(c, a);
        assertNull(old.error);
        assertTrue(old.targets[0] < a.width / 2f);
        assertTrue(old.wheel[2] >= 48 * a.density);
        assertEquals(-1f, old.wheel[3], 0f);
        assertTrue(old.targets[4 * TouchConfig.QD] > a.width / 2f);
        TouchGeometry.move(c, a, 0, old.targets[0] + 5, old.targets[1] - 3);
        TouchGeometry moved = TouchGeometry.solve(c, a);
        assertNull(moved.error);
        assertEquals(old.targets[0] + 5, moved.targets[0], .1f);
        for (int i = 0; i < moved.targets.length; i += 4) {
            assertTrue(moved.targets[i + 2] >= 48 * a.density);
            assertTrue(moved.targets[i + 3] >= 48 * a.density);
        }
        c.left = true;
        TouchGeometry opposite = TouchGeometry.solve(c, a);
        assertNull(opposite.error);
        assertTrue(opposite.targets[0] > a.width / 2f);
        assertEquals(1f, opposite.wheel[3], 0f);
        assertTrue(opposite.targets[4 * TouchConfig.QD] < a.width / 2f);
        c.left = false;
        assertArrayEquals(moved.targets, TouchGeometry.solve(c, a).targets, 0f);
    }
}
