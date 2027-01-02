package com.danielbrownjr.pockethyrule;

import static org.junit.Assert.*;
import static org.robolectric.Shadows.shadowOf;

import android.app.Activity;
import android.graphics.Bitmap;
import android.graphics.Canvas;
import android.os.Looper;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.widget.Button;
import android.widget.ImageView;
import java.io.File;
import java.io.FileOutputStream;
import java.nio.ByteBuffer;
import java.nio.ByteOrder;
import java.nio.file.Files;
import java.util.concurrent.TimeUnit;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.annotation.Config;
import org.robolectric.annotation.GraphicsMode;
import org.robolectric.annotation.LooperMode;

@RunWith(RobolectricTestRunner.class)
@Config(sdk = 30, qualifiers = "w568dp-h320dp-land-mdpi")
@GraphicsMode(GraphicsMode.Mode.NATIVE)
@LooperMode(LooperMode.Mode.PAUSED)
public final class SettingsNavigationTest {
    private static class Probe implements SettingsNavigation.Channel {
        int clicks, cancels, menus, action;
        long token;
        public boolean post(long value, int key) {
            token = value;
            action = key;
            ++clicks;
            return true;
        }
        public void cancel() { ++cancels; }
    }

    private static void frame() {
        shadowOf(Looper.getMainLooper()).idleFor(60, TimeUnit.MILLISECONDS);
    }

    private static Button find(View root, String title) {
        if (!root.isShown()) return null;
        if (root instanceof Button b && title.contentEquals(b.getText())) return b;
        if (root instanceof ViewGroup g) {
            for (int i = 0; i < g.getChildCount(); ++i) {
                Button match = find(g.getChildAt(i), title);
                if (match != null) return match;
            }
        }
        return null;
    }

    private static void touch(Button b, int action) {
        MotionEvent event = MotionEvent.obtain(10, 20, action, 12, 12, 0);
        assertTrue(b.dispatchTouchEvent(event));
        event.recycle();
    }

    // Optional paired host evidence. Feed Hd2dSettings_Draw output from
    // test-settings-navigation into an ImageView stand-in for SDL's SurfaceView.
    private static void capture(View root, ImageView screen, String name) throws Exception {
        String dir = System.getenv("TOUCH_NAV_CAPTURES");
        if (dir == null) return;
        byte[] data = Files.readAllBytes(new File(dir, name + ".argb").toPath());
        int[] pixels = new int[256 * 224];
        ByteBuffer.wrap(data).order(ByteOrder.nativeOrder()).asIntBuffer().get(pixels);
        screen.setImageBitmap(Bitmap.createBitmap(pixels, 256, 224, Bitmap.Config.ARGB_8888));
        frame();
        Bitmap result = Bitmap.createBitmap(root.getWidth(), root.getHeight(), Bitmap.Config.ARGB_8888);
        root.draw(new Canvas(result));
        try (FileOutputStream file = new FileOutputStream(new File(dir, name + ".png"))) {
            assertTrue(result.compress(Bitmap.CompressFormat.PNG, 100, file));
        }
    }

    @Test public void completedClickOnlyWithLiveMenuAndNoRebinding() throws Exception {
        var host = Robolectric.buildActivity(Activity.class).setup();
        try {
            Activity a = host.get();
            Probe probe = new Probe();
            ImageView screen = new ImageView(a);
            a.setContentView(screen);
            View root = a.findViewById(android.R.id.content);
            root.setBackgroundColor(0xff071212);
            Button menu = TouchBounds.menu(a, () -> ++probe.menus);
            SettingsNavigation nav = new SettingsNavigation(a, screen, menu, probe);
            frame();
            assertSame(menu, find(root, "Menu"));
            assertNull(find(root, "Confirm"));
            nav.present(0x110);
            frame();
            capture(root, screen, "settings");
            float left = screen.getTranslationX() + screen.getWidth() * (1 - screen.getScaleX()) / 2;
            assertEquals(screen.getScaleX(), screen.getScaleY(), .001f);
            for (String title : new String[]{"Up", "Down", "Left", "Right", "Confirm", "Back", "Menu"}) {
                Button b = find(root, title);
                assertNotNull(title, b);
                assertTrue(title, b.getWidth() >= 48 && b.getHeight() >= 48 && !b.isFocusable());
                int[] position = new int[2];
                b.getLocationInWindow(position);
                assertTrue(title, position[0] + b.getWidth() <= left);
            }
            Button confirm = find(root, "Confirm");
            touch(confirm, MotionEvent.ACTION_DOWN);
            touch(confirm, MotionEvent.ACTION_CANCEL);
            touch(confirm, MotionEvent.ACTION_DOWN);
            nav.present(0x210);
            touch(confirm, MotionEvent.ACTION_UP);
            assertEquals(0, probe.clicks);
            touch(confirm, MotionEvent.ACTION_DOWN);
            touch(confirm, MotionEvent.ACTION_UP);
            confirm.performClick();
            assertEquals(1, probe.clicks);
            assertEquals(6, probe.action);
            assertEquals(0x210, probe.token);
            nav.present(0x350);
            frame();
            capture(root, screen, "overwrite");
            assertNotNull(find(root, "Overwrite"));
            nav.present(0x430);
            frame();
            capture(root, screen, "keyboard");
            capture(root, screen, "controller");
            assertNull(find(root, "Confirm"));
            assertNull(find(root, "Up"));
            assertTrue(find(root, "Cancel").performClick());
            assertEquals(7, probe.action);
            assertEquals(2, probe.clicks);
            assertTrue(find(root, "Menu").performClick());
            assertEquals(1, probe.menus);
            nav.suspend();
            frame();
            assertEquals(1, probe.cancels);
            assertNull(find(root, "Cancel"));
            assertSame(menu, find(root, "Menu"));
            assertEquals(1f, screen.getScaleX(), 0f);
            assertEquals(0f, screen.getTranslationX(), 0f);
        } finally {
            host.pause().stop().destroy();
        }
    }
}
