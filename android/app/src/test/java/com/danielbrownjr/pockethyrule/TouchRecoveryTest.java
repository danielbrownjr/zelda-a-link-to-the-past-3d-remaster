package com.danielbrownjr.pockethyrule;

import static org.junit.Assert.*;
import static org.robolectric.Shadows.shadowOf;

import android.app.Activity;
import android.app.AlertDialog;
import android.app.Dialog;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.graphics.Rect;
import android.os.Looper;
import android.view.KeyEvent;
import android.view.View;
import android.view.ViewGroup;
import android.widget.Button;
import android.widget.TextView;
import java.io.File;
import java.io.FileOutputStream;
import java.util.concurrent.TimeUnit;
import java.util.function.BooleanSupplier;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.annotation.Config;
import org.robolectric.annotation.GraphicsMode;
import org.robolectric.annotation.LooperMode;
import org.robolectric.shadows.ShadowAlertDialog;
import org.robolectric.shadows.ShadowDialog;

@RunWith(RobolectricTestRunner.class)
@Config(sdk = 30, qualifiers = "w960dp-h540dp-land-mdpi")
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@LooperMode(LooperMode.Mode.PAUSED)
public final class TouchRecoveryTest {
    private static void frame() {
        shadowOf(Looper.getMainLooper()).idleFor(60, TimeUnit.MILLISECONDS);
    }

    private static void until(BooleanSupplier predicate) throws Exception {
        for (int i = 0; i < 500; ++i) {
            frame();
            if (predicate.getAsBoolean()) return;
            Thread.sleep(10);
        }
        fail("Timed out waiting for the settings worker");
    }

    private static Button button(View v, String name) {
        if (!v.isShown()) return null;
        if (v instanceof Button b && (name.equals(b.getContentDescription())
                || b.getText().toString().startsWith(name))) return b;
        if (v instanceof ViewGroup g) {
            for (int i = 0; i < g.getChildCount(); i++) {
                Button found = button(g.getChildAt(i), name);
                if (found != null) return found;
            }
        }
        return null;
    }

    private static void click(View v, String name) {
        Button b = button(v, name);
        assertNotNull(name, b);
        assertTrue(name, b.isEnabled() && b.performClick());
        frame();
    }

    private static void back(Dialog dialog) {
        for (int action : new int[]{KeyEvent.ACTION_DOWN, KeyEvent.ACTION_UP})
            assertTrue(dialog.dispatchKeyEvent(new KeyEvent(action, KeyEvent.KEYCODE_BACK)));
        frame();
    }

    // Optional host evidence. Capture the actual measured hierarchy, with no
    // SDL process, user saves, test artwork or app screenshot permission.
    private static void capture(View view, String name) throws Exception {
        String dir = System.getenv("TOUCH_RECOVERY_CAPTURES");
        if (dir == null) return;
        frame();
        Bitmap pixels = Bitmap.createBitmap(view.getWidth(), view.getHeight(), Bitmap.Config.ARGB_8888);
        view.draw(new Canvas(pixels));
        try (FileOutputStream file = new FileOutputStream(new File(dir, name + ".png"))) {
            assertTrue(pixels.compress(Bitmap.CompressFormat.PNG, 100, file));
        }
        pixels.recycle();
    }

    @Test public void launcherCanRestoreVisibleWithoutAnAdventureAndCancelChanges() throws Exception {
        var host = Robolectric.buildActivity(LauncherActivity.class).setup();
        try {
            LauncherActivity a = host.get();
            View root = a.getWindow().getDecorView();
            until(() -> button(root, "Settings") != null);
            TouchStore store = new TouchStore(a.getFilesDir());
            TouchConfig disabled = store.read().config;
            disabled.mode = TouchConfig.DISABLED;
            store.apply(disabled, TouchBounds.launcher(a), false);
            host.pause().resume();
            until(() -> button(root, "Settings") != null);
            click(root, "Settings");
            until(() -> button(root, "Touch controls") != null
                    && button(root, "Touch controls").getText().toString().contains("Disabled"));
            button(root, "Touch controls").requestFocus();
            capture(root, "15-launcher-settings");
            click(root, "Touch controls");
            Dialog launch = ShadowDialog.getLatestDialog();
            View page = launch.getWindow().getDecorView();
            until(() -> button(page, "Visible") != null);
            assertTrue(launch.isShowing());
            click(page, "Visible");
            click(page, "Cancel");
            assertEquals(TouchConfig.DISABLED, store.read().config.mode);
            click(root, "Touch controls");
            Dialog next = ShadowDialog.getLatestDialog();
            View controls = next.getWindow().getDecorView();
            until(() -> button(controls, "Visible") != null);
            click(controls, "Visible");
            click(controls, "Apply");
            until(() -> !next.isShowing());
            assertEquals(TouchConfig.VISIBLE, store.read().config.mode);
            assertNull(shadowOf(a).getNextStartedActivity());
        } finally {
            host.pause().stop().destroy();
        }
    }

    @Test public void oneSessionWindowRecoversAllModesAndPreservesBackAndResume() throws Exception {
        var host = Robolectric.buildActivity(Activity.class).setup();
        Activity a = host.get();
        a.setContentView(new TextView(a));
        GameDiagnostics diagnostics = new GameDiagnostics(a);
        GameMenu menu = new GameMenu(a, diagnostics, () -> fail("Unexpected native settings"), () -> {});
        try {
            Button open = TouchBounds.menu(a, menu::show);
            frame();
            TouchBounds.positionMenu(open);
            frame();
            assertTrue(open.getWidth() >= 48 && open.getHeight() >= 48);
            TouchGeometry.Area measured = TouchBounds.measure(a.findViewById(android.R.id.content), open);
            assertEquals(1, measured.exclusions.length);
            assertTrue(measured.exclusions[0].top >= TouchGeometry.hudBottom(measured.height));
            assertTrue(measured.exclusions[0].bottom < measured.height / 2);
            assertTrue(open.isClickable() && open.getContentDescription().toString().contains("Menu"));
            TouchStore store = new TouchStore(a.getFilesDir());
            for (int mode : new int[]{TouchConfig.DISABLED, TouchConfig.INVISIBLE, TouchConfig.VISIBLE}) {
                TouchConfig draft = store.read().config;
                draft.mode = mode;
                store.apply(draft, TouchBounds.launcher(a), false);
                assertTrue(open.performClick());
                frame();
                AlertDialog dialog = ShadowAlertDialog.getLatestAlertDialog();
                View root = dialog.getWindow().getDecorView();
                if (mode == TouchConfig.DISABLED) capture(root, "16-session-menu");
                click(root, "Touch controls");
                until(() -> button(root, "Visible") != null);
                assertSame(dialog, ShadowAlertDialog.getLatestAlertDialog());
                if (mode == TouchConfig.DISABLED) capture(root, "17-session-disabled");
                click(root, "Invisible");
                click(root, "Apply");
                assertNotNull(button(root, "Apply Invisible"));
                assertEquals(mode, store.read().config.mode);
                back(dialog);
                assertTrue(dialog.isShowing());
                click(root, "Visible");
                click(root, "Apply");
                until(() -> button(root, "Resume") != null);
                assertEquals(TouchConfig.VISIBLE, store.read().config.mode);
                assertTrue(dialog.isShowing());
                click(root, "Resume");
                assertFalse(a.isFinishing());
                assertFalse(dialog.isShowing());
            }
        } finally {
            menu.dismiss();
            diagnostics.close(true);
            host.pause().stop().destroy();
        }
    }

    @Test public void hapticsRespectCancellationCapabilityAndFiftyMillisecondBoundary() {
        var ticks = new TouchRuntime.TickLimiter();
        assertFalse(ticks.allow(0, false, true, true, true));
        assertFalse(ticks.allow(1, true, false, true, true));
        assertFalse(ticks.allow(2, true, true, false, true));
        assertFalse(ticks.allow(3, true, true, true, false));
        assertTrue(ticks.allow(4, true, true, true, true));
        assertFalse(ticks.allow(53, true, true, true, true));
        assertTrue(ticks.allow(54, true, true, true, true));
    }

    @Test public void consumedInsetsAreNotAppliedTwice() {
        Rect window = new Rect(96, 44, 36, 72);
        assertEquals(new Rect(76, 0, 0, 42), TouchBounds.remaining(window, 20, 44, 40, 30));
        assertEquals(new Rect(0, 0, 0, 0), TouchBounds.remaining(window, 96, 44, 36, 72));
    }
}
