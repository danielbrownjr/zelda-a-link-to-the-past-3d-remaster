package com.danielbrownjr.pockethyrule;

import static org.junit.Assert.*;
import static org.robolectric.Shadows.shadowOf;

import android.app.Activity;
import android.app.AlertDialog;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.os.Looper;
import android.view.KeyEvent;
import android.view.View;
import android.widget.Button;
import android.widget.TextView;
import java.util.ArrayList;
import java.util.concurrent.TimeUnit;
import java.util.concurrent.atomic.AtomicInteger;
import java.util.function.BooleanSupplier;
import org.json.JSONArray;
import org.json.JSONObject;
import org.junit.After;
import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.android.controller.ActivityController;
import org.robolectric.annotation.Config;
import org.robolectric.annotation.LooperMode;
import org.robolectric.shadows.ShadowAlertDialog;

/** Exercise the real dialog and Android overlay independently of the SDL thread. */
@RunWith(RobolectricTestRunner.class)
@Config(sdk = 30, qualifiers = "w960dp-h540dp-land")
@LooperMode(LooperMode.Mode.PAUSED)
public final class GameDiagnosticsTest {
    private static final class FakeProbe implements GameDiagnostics.Probe {
        final AtomicInteger polls = new AtomicInteger();
        final AtomicInteger boundaries = new AtomicInteger();
        volatile boolean enabled;
        boolean fail;

        @Override public long sessionMillis() { return polls.get() * 1000L; }
        @Override public void enable(boolean active) { enabled = active; }
        @Override public String poll(boolean finish) {
            assertNotSame(Thread.currentThread(), Looper.getMainLooper().getThread());
            assertTrue(enabled);
            if (fail) throw new UnsatisfiedLinkError();
            if (finish) boundaries.incrementAndGet();
            int t = polls.incrementAndGet() * 1000;
            return "{\"t_ms\":" + t + ",\"gpu\":{\"renderer\":\"Synthetic GLES\"}," +
                    "\"history_ms\":[16.666667,33.333333,33.333334,90]," +
                    "\"events\":[],\"windows\":[],\"dropped\":0,\"live\":{" +
                    "\"presented_per_sec\":58,\"steps_per_sec\":60,\"mean_ms\":17.2," +
                    "\"intervals\":57,\"over_budget\":8,\"skipped\":2,\"p95_ms\":22.25,\"long_frames\":2," +
                    "\"duration_ms\":1000,\"p50_ms\":16,\"p99_ms\":35,\"max_ms\":36," +
                    "\"sim_ms\":2.1,\"render_ms\":3.1,\"swap_ms\":4.1}}";
        }
    }

    private ActivityController<Activity> controller;
    private Activity activity;
    private GameDiagnostics diagnostics;
    private AlertDialog dialog;
    private final FakeProbe probe = new FakeProbe();
    private int requests;

    @Before public void create() {
        controller = Robolectric.buildActivity(Activity.class).setup();
        attach();
    }

    private void attach() {
        activity = controller.get();
        diagnostics = new GameDiagnostics(activity, probe);
        diagnostics.resume();
        new GameMenu(activity, diagnostics, () -> requests++, () -> {}).show();
        dialog = ShadowAlertDialog.getLatestAlertDialog();
        assertFocus("Resume");
    }

    @After public void destroy() {
        dialog.dismiss();
        diagnostics.close(true);
        controller.pause().stop().destroy();
    }

    private void press(int key) {
        assertTrue(dialog.dispatchKeyEvent(new KeyEvent(KeyEvent.ACTION_DOWN, key)));
        assertTrue(dialog.dispatchKeyEvent(new KeyEvent(KeyEvent.ACTION_UP, key)));
        shadowOf(Looper.getMainLooper()).idleFor(40, TimeUnit.MILLISECONDS);
    }

    private void assertFocus(String expected) {
        shadowOf(Looper.getMainLooper()).idleFor(40, TimeUnit.MILLISECONDS);
        View focus = dialog.getWindow().getDecorView().findFocus();
        assertTrue("Expected focus on " + expected + ", got " + focus, focus instanceof Button);
        assertEquals(expected, ((Button) focus).getText().toString().replaceAll("\\s+", " "));
    }

    private TextView overlayWith(String text) {
        ArrayList<View> views = new ArrayList<>();
        activity.getWindow().getDecorView().findViewsWithText(views, text, View.FIND_VIEWS_WITH_TEXT);
        return views.isEmpty() ? null : (TextView) views.get(0);
    }

    private void await(BooleanSupplier ready) throws InterruptedException {
        for (int attempt = 0; attempt < 400; ++attempt) {
            shadowOf(Looper.getMainLooper()).idle();
            if (ready.getAsBoolean()) return;
            Thread.sleep(10);
        }
        fail("Diagnostics worker did not settle: " + diagnostics.status());
    }

    private void options() {
        press(KeyEvent.KEYCODE_DPAD_DOWN);
        assertFocus("Diagnostics");
        press(KeyEvent.KEYCODE_BUTTON_A);
        assertFocus("Overlay · Hidden");
    }

    @Test public void controllerCyclesNonInteractiveOverlayAndBackResumesWithoutRecording()
            throws Exception {
        options();
        assertFalse(diagnostics.recording());
        assertEquals(0, probe.polls.get());
        press(KeyEvent.KEYCODE_BUTTON_A);
        assertFocus("Overlay · Full");
        await(() -> overlayWith("58.0 fps") != null);
        TextView view = overlayWith("58.0 fps");
        assertFalse(view.isFocusable());
        assertFalse(view.isClickable());
        assertTrue(view.getText().toString().contains("60.0 steps/s"));
        assertFalse(view.getText().toString().contains("GPU"));
        assertEquals(view.getPaddingTop(), view.getPaddingBottom());
        press(KeyEvent.KEYCODE_DPAD_DOWN);
        press(KeyEvent.KEYCODE_DPAD_DOWN);
        assertFocus("Full detail · Compact");
        press(KeyEvent.KEYCODE_DPAD_CENTER);
        assertFocus("Full detail · Expanded");
        await(() -> view.getText().toString().contains("Synthetic GLES"));
        assertTrue(view.getText().toString().contains("GPU time unavailable"));
        assertTrue(view.getText().toString().contains("57 intervals · 8 over budget · 2 skips"));
        assertTrue(view.getPaddingBottom() > view.getPaddingTop());
        diagnostics.boundary("window_focus_lost");
        assertEquals(view.getPaddingTop(), view.getPaddingBottom());
        diagnostics.boundary("surface_destroyed");
        diagnostics.boundary("surface_created");
        diagnostics.boundary("window_focus_gained");
        press(KeyEvent.KEYCODE_DPAD_UP);
        press(KeyEvent.KEYCODE_DPAD_UP);
        press(KeyEvent.KEYCODE_BUTTON_A);
        assertFocus("Overlay · Timestamp only");
        assertEquals(View.GONE, diagnostics.timestamp.getVisibility());
        press(KeyEvent.KEYCODE_BUTTON_A);
        assertFocus("Overlay · Hidden");
        await(() -> !probe.enabled);
        assertEquals(View.GONE, view.getVisibility());
        assertEquals(4, probe.boundaries.get());
        press(KeyEvent.KEYCODE_BUTTON_B);
        assertFocus("Diagnostics");
        press(KeyEvent.KEYCODE_BUTTON_B);
        assertFalse(dialog.isShowing());
        assertFalse(activity.isFinishing());
    }

    @Test public void historyUsesOnlyCurrentWindowAndDrawsBoundedIntervalsAtNativeThreshold()
            throws Exception {
        JSONObject poll = new JSONObject("{\"live\":{\"intervals\":40}}");
        assertNull(GameDiagnostics.history(poll));
        JSONArray ms = new JSONArray();
        for (int i = 1; i <= 40; ++i) ms.put(i);
        poll.put("history_ms", ms);
        double[] latest = GameDiagnostics.history(poll);
        assertEquals(32, latest.length);
        assertEquals(9, latest[0], 0);
        assertEquals(40, latest[31], 0);
        poll.getJSONObject("live").put("intervals", 0);
        assertNull(GameDiagnostics.history(poll));

        options();
        press(KeyEvent.KEYCODE_BUTTON_A);
        press(KeyEvent.KEYCODE_DPAD_DOWN);
        press(KeyEvent.KEYCODE_DPAD_DOWN);
        press(KeyEvent.KEYCODE_BUTTON_A);
        await(() -> overlayWith("Synthetic GLES") != null);
        var view = (GameDiagnostics.Overlay) overlayWith("Synthetic GLES");
        view.layout(0, 0, 320, 200);
        ArrayList<Integer> colors = new ArrayList<>();
        int[] guides = {0};
        view.drawHistory(new Canvas() {
            @Override public void drawRect(float x, float y, float right, float bottom, Paint paint) {
                assertTrue(x >= 0 && right <= view.getWidth());
                assertTrue(y >= view.getHeight() - view.getPaddingBottom());
                assertTrue(y <= bottom && bottom <= view.getHeight());
                colors.add(paint.getColor());
            }
            @Override public void drawLine(float x, float y, float right, float end, Paint paint) {
                assertEquals(y, end, 0f);
                assertEquals(200 - 2 * view.getPaddingTop(), y, 0.01f);
                guides[0]++;
            }
        });
        assertEquals(1, guides[0]);
        assertEquals(4, colors.size());
        assertEquals(colors.get(0), colors.get(1));
        assertNotEquals(colors.get(1), colors.get(2));
        assertEquals(activity.getColor(R.color.hyrule_focus), (int) colors.get(3));
    }

    @Test public void firstPresentationHasNoIntervalAndCannotReportFrameTimes() throws Exception {
        JSONObject poll = new JSONObject("{\"live\":{\"intervals\":0,\"presented\":1}}");
        for (GameDiagnostics.Detail mode : GameDiagnostics.Detail.values()) {
            String text = GameDiagnostics.format(poll, mode, true);
            assertTrue(text.contains("Waiting for frame intervals"));
            assertTrue(text.contains("REC"));
            assertFalse(text.contains("fps"));
            assertFalse(text.contains("0.0 ms"));
        }
    }

    @Test public void recordingStartsAndStopsIndependentlyOfOverlayAndClearsPreroll()
            throws Exception {
        options();
        press(KeyEvent.KEYCODE_BUTTON_A);
        await(() -> overlayWith("58.0 fps") != null);
        press(KeyEvent.KEYCODE_DPAD_DOWN);
        press(KeyEvent.KEYCODE_BUTTON_A);
        assertFocus("Stop recording");
        await(() -> overlayWith("REC") != null);
        assertEquals(1, probe.boundaries.get());
        diagnostics.pause();
        diagnostics.resume();
        press(KeyEvent.KEYCODE_BUTTON_A);
        assertFocus("Start recording");
        await(() -> probe.boundaries.get() == 4 && overlayWith("REC") == null);
        assertTrue(probe.enabled);
        assertEquals(GameDiagnostics.Mode.FULL, diagnostics.mode());
        assertEquals(GameDiagnostics.Detail.COMPACT, diagnostics.detail());
        assertFalse(diagnostics.recording());
    }

    @Test public void recreationDoesNotCarryOptInOrLateUpdatesIntoNextSession() throws Exception {
        options();
        press(KeyEvent.KEYCODE_BUTTON_A);
        await(() -> probe.enabled);
        dialog.dismiss();
        diagnostics.pause();
        diagnostics.close(false);
        assertFalse(probe.enabled);
        int previous = probe.polls.get();
        controller.recreate();
        attach();
        assertEquals(GameDiagnostics.Mode.HIDDEN, diagnostics.mode());
        assertFalse(diagnostics.recording());
        assertNull(overlayWith("58.0 fps"));
        assertEquals(previous, probe.polls.get());
    }

    @Test public void settingsRequestDismissesSessionMenuWithoutReturningOrRecording() {
        press(KeyEvent.KEYCODE_DPAD_UP);
        assertFocus("Return to launcher");
        press(KeyEvent.KEYCODE_DPAD_UP);
        assertFocus("Game settings & saves");
        press(KeyEvent.KEYCODE_BUTTON_A);
        assertEquals(1, requests);
        assertFalse(dialog.isShowing());
        assertFalse(activity.isFinishing());
        assertFalse(probe.enabled);
    }

    @Test public void thumbChordNeverDispatchesAQuickOperationInEitherOrder() {
        ThumbButtons buttons = new ThumbButtons();
        ArrayList<KeyEvent> sdl = new ArrayList<>();
        int left = KeyEvent.KEYCODE_BUTTON_THUMBL, right = KeyEvent.KEYCODE_BUTTON_THUMBR;
        for (int first : new int[]{left, right}) {
            int second = first == left ? right : left;
            for (KeyEvent e : new KeyEvent[]{
                    new KeyEvent(KeyEvent.ACTION_DOWN, first), new KeyEvent(KeyEvent.ACTION_DOWN, second),
                    new KeyEvent(KeyEvent.ACTION_UP, first), new KeyEvent(KeyEvent.ACTION_UP, second)})
                assertTrue(buttons.handle(e, sdl::add, () -> requests++));
        }
        assertEquals(2, requests);
        assertTrue(sdl.isEmpty());
        buttons.handle(new KeyEvent(KeyEvent.ACTION_DOWN, left), sdl::add, () -> fail());
        buttons.clear();  // focus, surface or activity lost
        buttons.handle(new KeyEvent(KeyEvent.ACTION_UP, left), sdl::add, () -> fail());
        assertTrue(sdl.isEmpty());
        buttons.handle(new KeyEvent(0, 0, KeyEvent.ACTION_DOWN, left, 0, 0, 11, 0), sdl::add, () -> fail());
        buttons.handle(new KeyEvent(0, 0, KeyEvent.ACTION_DOWN, right, 0, 0, 12, 0), sdl::add, () -> fail());
        buttons.handle(new KeyEvent(0, 1, KeyEvent.ACTION_DOWN, right, 1, 0, 12, 0), sdl::add, () -> fail());
        assertTrue(sdl.isEmpty());
        buttons.handle(new KeyEvent(0, 2, KeyEvent.ACTION_UP, right, 0, 0, 12, 0), sdl::add, () -> fail());
        assertEquals(2, sdl.size());
        assertEquals(KeyEvent.ACTION_DOWN, sdl.get(0).getAction());
        assertEquals(right, sdl.get(0).getKeyCode());
        assertEquals(KeyEvent.ACTION_UP, sdl.get(1).getAction());
        assertFalse(buttons.handle(new KeyEvent(KeyEvent.ACTION_DOWN, KeyEvent.KEYCODE_BUTTON_A),
                sdl::add, () -> fail()));
    }

    @Test public void unavailableProbeLeavesResumeAndReturnAccessible() throws Exception {
        probe.fail = true;
        options();
        press(KeyEvent.KEYCODE_BUTTON_A);
        await(() -> diagnostics.status().contains("unavailable"));
        assertFalse(probe.enabled);
        assertFocus("Overlay · Hidden");
        press(KeyEvent.KEYCODE_BACK);
        assertFocus("Diagnostics");
        press(KeyEvent.KEYCODE_DPAD_DOWN);
        assertFocus("Game settings & saves");
        press(KeyEvent.KEYCODE_DPAD_DOWN);
        assertFocus("Return to launcher");
        press(KeyEvent.KEYCODE_BUTTON_A);
        assertTrue(activity.isFinishing());
    }
}
