package com.danielbrownjr.pockethyrule;

import static org.junit.Assert.*;

import android.app.Activity;
import android.graphics.Rect;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.widget.Button;
import android.widget.SeekBar;
import android.widget.TextView;
import java.nio.file.Files;
import java.nio.file.Path;
import org.junit.After;
import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.RuntimeEnvironment;
import org.robolectric.android.controller.ActivityController;
import org.robolectric.annotation.Config;
import org.robolectric.annotation.GraphicsMode;

@RunWith(RobolectricTestRunner.class)
@Config(sdk = 30, qualifiers = "w960dp-h540dp-land-mdpi")
@GraphicsMode(GraphicsMode.Mode.NATIVE)
public final class TouchEditorTest implements TouchEditor.Listener {
    private final TouchGeometry.Area area = new TouchGeometry.Area(960, 540, 1, 0, 0, 0, 0, null);
    private ActivityController<Activity> host;
    private TouchConfig original, applied;
    private boolean cancelled, restored;
    private TouchEditor editor;

    @Before public void create() {
        host = Robolectric.buildActivity(Activity.class).setup();
        original = new TouchConfig();
        original.revision = 7;
    }

    @After public void destroy() { host.pause().stop().destroy(); }

    @Override public void apply(TouchConfig c, boolean explicitRestore) {
        applied = c;
        restored = explicitRestore;
    }

    @Override public void cancel() { cancelled = true; }

    private void open() {
        editor = new TouchEditor(host.get(), original, area, null, this);
        host.get().setContentView(editor);
        layout();
    }

    private void layout() {
        editor.measure(View.MeasureSpec.makeMeasureSpec(area.width, View.MeasureSpec.EXACTLY),
                View.MeasureSpec.makeMeasureSpec(area.height, View.MeasureSpec.EXACTLY));
        editor.layout(0, 0, area.width, area.height);
    }

    private View find(View root, String label) {
        if (label.equals(root.getContentDescription()) ||
                root instanceof TextView text && label.equals(text.getText()) ||
                root instanceof TouchPreview && label.equals("Preview")) return root;
        if (root instanceof ViewGroup group) {
            for (int i = 0; i < group.getChildCount(); i++) {
                View found = find(group.getChildAt(i), label);
                if (found != null) return found;
            }
        }
        return null;
    }

    private View get(String label) {
        View view = find(editor, label);
        assertNotNull(label, view);
        return view;
    }

    private void click(String label) {
        View view = get(label);
        assertTrue(view.isEnabled());
        assertTrue(view.performClick());
        layout();
    }

    @Test public void availabilityAndVisibleHintFollowThePackagedGate() {
        open();
        boolean enabled = host.get().getResources().getBoolean(R.bool.touch_gameplay);
        String active = "Gameplay touch available", preview = "Preview only. Gameplay touch is off.";
        assertNotNull(get(enabled ? active : preview));
        assertNull(find(editor, enabled ? preview : active));
        assertNotNull(get(enabled ? "Show controls and accept touches during play."
                : "Apply saves this mode for a touch-enabled build."));
    }

    @Test public void editDoesNotPublishUntilApplyAndRetainsFailedDraft() {
        original.mode = TouchConfig.DISABLED;
        open();
        click("Visible");
        click("Style");
        click("Moonlit Arcana");
        click("Layout");
        click("Tablet");
        click("Left hand");
        click("Analog");
        click("Access");
        click("Reduced motion");
        click("High contrast");
        assertTrue(editor.draft().autoHide);
        click("Hide on pad use");
        assertFalse(editor.draft().autoHide);
        click("Hide on pad use");
        click("Touch haptics");
        assertNull(applied);
        assertEquals(0, original.theme);
        assertEquals(TouchConfig.DISABLED, original.mode);
        click("Apply");
        assertEquals(TouchConfig.VISIBLE, applied.mode);
        assertEquals(2, applied.theme);
        assertEquals(TouchConfig.TABLET, applied.preset);
        assertTrue(applied.left && applied.analog && applied.reducedMotion);
        assertTrue(applied.contrast && applied.autoHide && applied.haptics);
        assertFalse(restored);
        assertFalse(get("Cancel").isEnabled());
        editor.error("Check storage");
        assertNotNull(get("Check storage"));
        assertEquals(2, editor.draft().theme);
        click("Cancel");
        assertTrue(cancelled);
        assertEquals(0, original.theme);
    }

    @Test public void invisibleRequiresPreviewAndIndependentConfirmationEvenAfterBack() {
        open();
        click("Invisible");
        click("Apply");
        assertNull(applied);
        assertNotNull(get("Invisible touch regions"));
        assertTrue(editor.back());
        assertFalse(cancelled);
        click("Apply");
        click("Apply Invisible");
        assertEquals(TouchConfig.INVISIBLE, applied.mode);
    }

    @Test public void damagedFileRequiresExplicitRecoveryAndPreservesRevision() {
        original.mode = TouchConfig.DISABLED;
        original.revision = -23;
        open();
        click("Apply");
        assertNull(applied);
        click("Restore defaults");
        assertNull(applied);
        click("Apply");
        assertTrue(restored);
        assertEquals(-23, applied.revision);
        assertEquals(TouchConfig.VISIBLE, applied.mode);
    }

    private void send(View view, int action, float x, float y) {
        MotionEvent event = MotionEvent.obtain(0, 5, action, x, y, 0);
        try { assertTrue(view.dispatchTouchEvent(event)); }
        finally { event.recycle(); }
    }

    private void drag(int end) {
        View preview = get("Preview");
        float[] t = TouchGeometry.solve(editor.draft(), area).targets;
        float scale = Math.min((float)preview.getWidth() / area.width, (float)preview.getHeight() / area.height);
        float x = (preview.getWidth() - scale * area.width) / 2 + scale * t[0];
        float y = (preview.getHeight() - scale * area.height) / 2 + scale * t[1];
        send(preview, MotionEvent.ACTION_DOWN, x, y);
        send(preview, MotionEvent.ACTION_MOVE, x + scale * 50, y);
        send(preview, end, x + scale * 50, y);
        layout();
    }

    @Test public void dragCancelUndoNudgeResizeResetAndAreaChangesRemainDraftOnly() {
        original.mode = TouchConfig.INVISIBLE;
        open();
        click("Layout");
        click("Full size preview");
        assertEquals(area.width, get("Preview").getWidth());
        assertEquals(area.height, get("Preview").getHeight());
        drag(MotionEvent.ACTION_CANCEL);
        click("Done");
        assertEquals(-1, editor.draft().positions()[0], 0);
        drag(MotionEvent.ACTION_UP);
        assertTrue(editor.draft().positions()[0] >= 0);
        float moved = TouchGeometry.solve(editor.draft(), area).targets[0];
        assertEquals(TouchGeometry.solve(original, area).targets[0] + 50, moved, .01);
        click("Undo");
        assertEquals(-1, editor.draft().positions()[0], 0);
        click("Right");
        float nudged = TouchGeometry.solve(editor.draft(), area).targets[0];
        assertEquals(TouchGeometry.solve(original, area).targets[0] + 1, nudged, .01);
        SeekBar size = (SeekBar)get("Size");
        int key = KeyEvent.KEYCODE_DPAD_RIGHT;
        assertTrue(size.onKeyDown(key, new KeyEvent(KeyEvent.ACTION_DOWN, key)));
        assertEquals(101, editor.draft().scales()[0]);
        editor.setArea(new TouchGeometry.Area(400, 120, 1, 0, 0, 0, 0, null));
        click("Apply");
        assertNull(applied);
        editor.setArea(area);
        assertEquals(101, editor.draft().scales()[0]);
        click("Reset layout");
        assertEquals(-1, editor.draft().positions()[0], 0);
        assertEquals(100, editor.draft().scales()[0]);
        click("Undo");
        assertEquals(101, editor.draft().scales()[0]);
        click("Cancel");
        assertTrue(cancelled);
        assertNull(applied);
        assertEquals(-1, original.positions()[0], 0);
    }

    @Test public void quickDrawStyleAndTargetSupportDragUndoAndNamedAdjustments() {
        open();
        assertTrue(get("Gesture").isSelected());
        click("Tap selection");
        assertTrue(editor.draft().tapSelect);
        click("Undo");
        assertFalse(editor.draft().tapSelect);
        click("Tap selection");
        click("Layout");
        click("Full size preview");
        View preview = get("Preview");
        int q = TouchConfig.QD;
        float[] t = TouchGeometry.solve(original, area).targets;
        float x = t[4 * q], y = t[4 * q + 1];
        send(preview, MotionEvent.ACTION_DOWN, x, y);
        send(preview, MotionEvent.ACTION_MOVE, x - 70, y);
        send(preview, MotionEvent.ACTION_UP, x - 70, y);
        click("Done");
        assertNotNull(get("Adjust Quick Draw"));
        click("Next");
        assertNotNull(get("Adjust Movement"));
        click("Choose Quick Draw");
        click("Left");
        SeekBar size = (SeekBar)get("Size");
        int key = KeyEvent.KEYCODE_DPAD_RIGHT;
        assertTrue(size.onKeyDown(key, new KeyEvent(KeyEvent.ACTION_DOWN, key)));
        assertEquals(101, editor.draft().scales()[q]);
        assertEquals(100, editor.draft().scales()[3]);
        click("Left hand");
        assertEquals(-1, editor.draft().positions()[2 * q], 0);
        click("Right hand");
        click("Apply");
        assertTrue(applied.tapSelect);
        assertFalse(original.tapSelect);
        assertEquals(-1, original.positions()[2 * q], 0);
        assertEquals(x - 71, TouchGeometry.solve(applied, area).targets[4 * q], .5);
    }

    @Test public void previewSamplesEveryThemeAtPackedBounds() throws Exception {
        String order = "Dpad Select Start A B X Y L R QD StickBase StickCap";
        int count = 0;
        for (String line : Files.readAllLines(Path.of("../touch-art/atlas.csv"))) {
            String[] row = line.split(",");
            int i = java.util.Arrays.asList(order.split(" ")).indexOf(row[1]);
            if (i < 0) continue;
            int left = Integer.parseInt(row[2]), top = Integer.parseInt(row[3]);
            Rect expected = new Rect(left, top, left + Integer.parseInt(row[4]), top + Integer.parseInt(row[5]));
            assertEquals(expected, TouchPreview.TILES[i]);
            count++;
        }
        assertEquals(4 * TouchPreview.TILES.length, count);
    }

    @Test public void groupEditsDoNotChangeOtherGroupsOrAnotherHand() {
        open();
        click("Layout");
        click("Next");
        click("Edit group");
        click("Down");
        TouchConfig c = editor.draft();
        assertEquals(-1, c.positions()[1], 0);
        assertTrue(c.positions()[3] >= 0 && c.positions()[5] >= 0);
        assertEquals(-1, c.positions()[7], 0);
        click("Left hand");
        assertEquals(-1, editor.draft().positions()[3], 0);
        click("Right hand");
        assertArrayEquals(c.positions(), editor.draft().positions(), 0);
        click("Style");
        SeekBar bar = (SeekBar)get("Shoulders");
        int key = KeyEvent.KEYCODE_DPAD_LEFT;
        assertTrue(bar.onKeyDown(key, new KeyEvent(KeyEvent.ACTION_DOWN, key)));
        assertArrayEquals(new int[]{100, 100, 100, 99}, editor.draft().groupOpacity);
        click("Undo");
        assertArrayEquals(new int[]{100, 100, 100, 100}, editor.draft().groupOpacity);
    }

    private void checkTargets(View v) {
        if (v instanceof Button || v instanceof SeekBar) {
            assertNotNull(v.getContentDescription());
            assertTrue(v.isFocusable());
            assertTrue(v.getContentDescription().toString(), v.getWidth() >= 48 && v.getHeight() >= 48);
            if (v instanceof Button b) {
                assertNull(b.getEllipsize());
                assertTrue(b.getLayout().getHeight() <= b.getHeight() - b.getPaddingTop() - b.getPaddingBottom());
            }
        }
        if (v instanceof ViewGroup g)
            for (int i = 0; i < g.getChildCount(); i++) checkTargets(g.getChildAt(i));
    }

    @Test public void scaledTextKeepsNamedActionsReachable() {
        float before = RuntimeEnvironment.getFontScale();
        try {
            RuntimeEnvironment.setFontScale(2);
            open();
            assertTrue(((Button)get("Apply")).getTextSize() >= 29);
            for (String tab : new String[]{"Mode", "Style", "Layout", "Access"}) {
                click(tab);
                checkTargets(editor);
            }
            click("Mode");
            click("Invisible");
            click("Apply");
            assertTrue(get("Go back").requestFocus());
            assertTrue(get("Apply Invisible").requestFocus());
            editor.back();
            assertFalse(cancelled);
            editor.back();
            assertTrue(cancelled);
        } finally {
            RuntimeEnvironment.setFontScale(before);
        }
    }
}
