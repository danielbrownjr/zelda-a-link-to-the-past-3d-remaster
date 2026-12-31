package com.danielbrownjr.pockethyrule;

import static org.junit.Assert.assertArrayEquals;
import static org.junit.Assert.assertEquals;
import static org.junit.Assert.assertFalse;
import static org.junit.Assert.assertNotNull;
import static org.junit.Assert.assertNull;
import static org.junit.Assert.assertTrue;
import static org.junit.Assert.fail;
import static org.robolectric.Shadows.shadowOf;

import android.app.Activity;
import android.content.Intent;
import android.net.Uri;
import android.os.Looper;
import android.view.KeyEvent;
import android.view.View;
import android.widget.Button;
import java.io.ByteArrayOutputStream;
import java.io.IOException;
import java.io.OutputStream;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.concurrent.CountDownLatch;
import java.util.concurrent.TimeUnit;
import java.util.function.BooleanSupplier;
import org.junit.After;
import org.junit.Before;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.Robolectric;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.android.controller.ActivityController;
import org.robolectric.annotation.Config;
import org.robolectric.annotation.LooperMode;

@RunWith(RobolectricTestRunner.class)
@Config(sdk = 30, qualifiers = "w960dp-h540dp-land")
@LooperMode(LooperMode.Mode.PAUSED)
public final class LauncherActivityTest {
    private ActivityController<LauncherActivity> controller;
    private LauncherActivity activity;

    @Before public void launch() throws InterruptedException {
        controller = Robolectric.buildActivity(LauncherActivity.class).setup();
        activity = controller.get();
        awaitValidation();
        assertFocus("Import game");
        assertNull(shadowOf(activity).getNextStartedActivityForResult());
    }

    @After public void destroy() {
        if (controller != null) controller.pause().stop().destroy();
    }

    private void awaitValidation() throws InterruptedException {
        LauncherWork work = (LauncherWork) activity.onRetainNonConfigurationInstance();
        // The storage executor uses a real thread. Drain its posted UI completion
        // without advancing simulated time indefinitely if the worker fails.
        for (int attempt = 0; attempt < 500; attempt++) {
            shadowOf(Looper.getMainLooper()).idle();
            if (!work.checking && work.stage == null) {
                assertEquals(AppStorage.AssetStatus.MISSING, work.status);
                return;
            }
            Thread.sleep(10);
        }
        fail("Launcher did not finish checking private storage");
    }

    private void assertFocus(String label) {
        // Deliver the layout frame after the async worker rebuilds the actions.
        shadowOf(Looper.getMainLooper()).idleFor(40, java.util.concurrent.TimeUnit.MILLISECONDS);
        View focused = activity.getWindow().getDecorView().findFocus();
        assertTrue("Expected " + label + ", focus was " + focused, focused instanceof Button);
        assertEquals(label, ((Button) focused).getText().toString().replaceAll("\\s+", " "));
    }

    private void move(int direction, String expected) {
        // Exercise Android's directional focus search on the actual view hierarchy.
        View next = activity.getWindow().getDecorView().findFocus().focusSearch(direction);
        assertNotNull(next);
        assertTrue(next.requestFocus(direction));
        assertFocus(expected);
    }

    private void press(int key) {
        assertTrue(activity.dispatchKeyEvent(new KeyEvent(KeyEvent.ACTION_DOWN, key)));
        assertTrue(activity.dispatchKeyEvent(new KeyEvent(KeyEvent.ACTION_UP, key)));
        shadowOf(Looper.getMainLooper()).idleFor(40, java.util.concurrent.TimeUnit.MILLISECONDS);
    }

    private void awaitExport(BooleanSupplier complete) throws InterruptedException {
        for (int i = 0; i < 500; i++) {
            shadowOf(Looper.getMainLooper()).idle();
            if (complete.getAsBoolean()) return;
            Thread.sleep(10);
        }
        fail("Diagnostic export did not settle");
    }

    private boolean visible(String message) {
        ArrayList<View> matches = new ArrayList<>();
        activity.getWindow().getDecorView().findViewsWithText(matches, message, View.FIND_VIEWS_WITH_TEXT);
        return !matches.isEmpty();
    }

    private void focusExport() {
        move(View.FOCUS_DOWN, "Settings");
        press(KeyEvent.KEYCODE_BUTTON_A);
        move(View.FOCUS_DOWN, "Run graphics check");
        move(View.FOCUS_DOWN, "Export latest recording");
    }

    private void chooseExportDestination(Uri destination) throws InterruptedException {
        press(KeyEvent.KEYCODE_BUTTON_A);
        press(KeyEvent.KEYCODE_BUTTON_A);
        awaitExport(() -> shadowOf(activity).peekNextStartedActivityForResult() != null);
        var create = shadowOf(activity).getNextStartedActivityForResult();
        assertNull(shadowOf(activity).getNextStartedActivityForResult());
        assertEquals(Intent.ACTION_CREATE_DOCUMENT, create.intent.getAction());
        assertEquals("application/x-ndjson", create.intent.getType());
        assertTrue(create.intent.hasCategory(Intent.CATEGORY_OPENABLE));
        assertEquals("PocketHyrule-diagnostics.jsonl", create.intent.getStringExtra(Intent.EXTRA_TITLE));
        assertEquals(Intent.FLAG_GRANT_WRITE_URI_PERMISSION, create.intent.getFlags() &
                (Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_WRITE_URI_PERMISSION |
                        Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION | Intent.FLAG_GRANT_PREFIX_URI_PERMISSION));
        controller.pause();
        activity.onActivityResult(create.requestCode, destination == null ? Activity.RESULT_CANCELED :
                Activity.RESULT_OK, destination == null ? null : new Intent().setData(destination));
        controller.resume();
        awaitValidation();
    }

    @Test public void latestRecordingRequiresExplicitDestinationAndSurvivesCancellationAndFailure()
            throws Exception {
        DiagnosticStore.start(activity, null, 1).close(100);
        DiagnosticStore.start(activity, null, 200).close(300);
        Path latest = activity.getFilesDir().toPath().resolve("diagnostics/recording-0.jsonl");
        byte[] expected = Files.readAllBytes(latest);
        Uri selected = Uri.parse("content://local/selected");
        ByteArrayOutputStream copy = new ByteArrayOutputStream();
        shadowOf(activity.getContentResolver()).registerOutputStreamSupplier(selected, () -> copy);
        focusExport();
        assertNull(shadowOf(activity).getNextStartedActivityForResult());
        chooseExportDestination(null);
        assertTrue(visible("Export cancelled"));
        assertEquals(0, copy.size());
        assertFocus("Export latest recording");
        Uri denied = Uri.parse("content://local/denied");
        shadowOf(activity.getContentResolver()).registerOutputStreamSupplier(denied, () -> new OutputStream() {
            @Override public void write(int value) throws IOException { throw new IOException("full"); }
        });
        chooseExportDestination(denied);
        awaitExport(() -> visible("Export failed"));
        assertArrayEquals(expected, Files.readAllBytes(latest));
        assertFocus("Export latest recording");
        chooseExportDestination(selected);
        awaitExport(() -> visible("Latest recording exported"));
        assertArrayEquals(expected, copy.toByteArray());
        assertArrayEquals(expected, Files.readAllBytes(latest));
        press(KeyEvent.KEYCODE_BUTTON_B);
        assertFocus("Settings");
    }

    @Test public void missingRecordingLeavesSettingsUsableWithoutCreatingADocument() throws Exception {
        focusExport();
        press(KeyEvent.KEYCODE_BUTTON_A);
        awaitExport(() -> visible("No recording yet"));
        assertNull(shadowOf(activity).getNextStartedActivityForResult());
        press(KeyEvent.KEYCODE_BUTTON_B);
        assertFocus("Settings");
    }

    @Test public void blockedDocumentProviderDoesNotPreventStartingAnAdventure() throws Exception {
        DiagnosticStore.start(activity, null, 0).close(100);
        Uri slow = Uri.parse("content://local/slow");
        CountDownLatch writing = new CountDownLatch(1);
        CountDownLatch release = new CountDownLatch(1);
        shadowOf(activity.getContentResolver()).registerOutputStreamSupplier(slow, () -> new OutputStream() {
            @Override public void write(int value) throws IOException {
                writing.countDown();
                try {
                    if (!release.await(5, TimeUnit.SECONDS)) throw new IOException("provider timeout");
                } catch (InterruptedException e) {
                    Thread.currentThread().interrupt();
                    throw new IOException(e);
                }
                throw new IOException("provider disconnected");
            }
        });
        try {
            focusExport();
            chooseExportDestination(slow);
            assertTrue(writing.await(2, TimeUnit.SECONDS));
            press(KeyEvent.KEYCODE_BUTTON_B);
            assertFocus("Settings");
            LauncherWork work = (LauncherWork) activity.onRetainNonConfigurationInstance();
            work.status = AppStorage.AssetStatus.READY;
            work.render.run();
            move(View.FOCUS_DOWN, "Play");
            press(KeyEvent.KEYCODE_BUTTON_A);
            var launch = shadowOf(activity).getNextStartedActivityForResult();
            assertNotNull(launch);
            assertEquals(EngineActivity.class.getName(), launch.intent.getComponent().getClassName());
        } finally {
            release.countDown();
        }
    }

    @Test public void directionalFocusWrapsAndControllerButtonsToggleAudioAndReturn() {
        move(View.FOCUS_DOWN, "Settings");
        move(View.FOCUS_DOWN, "Import game");
        move(View.FOCUS_UP, "Settings");
        press(KeyEvent.KEYCODE_BUTTON_A);
        assertFocus("Game audio · On");
        press(KeyEvent.KEYCODE_BUTTON_A);
        assertFocus("Game audio · Off");
        press(KeyEvent.KEYCODE_BUTTON_B);
        assertFocus("Settings");
        assertFalse(activity.isFinishing());
        press(KeyEvent.KEYCODE_BUTTON_A);
        assertFocus("Game audio · Off");
        assertNull(shadowOf(activity).getNextStartedActivityForResult());
    }

    @Test public void pickerCancellationRestoresImportFocusAndAllowsOneRetry() throws InterruptedException {
        for (int attempt = 0; attempt < 2; attempt++) {
            press(KeyEvent.KEYCODE_BUTTON_A);
            press(KeyEvent.KEYCODE_BUTTON_A);
            var launch = shadowOf(activity).getNextStartedActivityForResult();
            assertNotNull(launch);
            assertNull("Duplicate document picker", shadowOf(activity).getNextStartedActivityForResult());
            assertEquals(Intent.ACTION_OPEN_DOCUMENT, launch.intent.getAction());
            assertTrue(launch.intent.hasCategory(Intent.CATEGORY_OPENABLE));
            assertEquals("*/*", launch.intent.getType());
            int grantFlags = Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_WRITE_URI_PERMISSION
                    | Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION | Intent.FLAG_GRANT_PREFIX_URI_PERMISSION;
            assertEquals(Intent.FLAG_GRANT_READ_URI_PERMISSION, launch.intent.getFlags() & grantFlags);

            controller.pause();
            activity.onActivityResult(launch.requestCode, Activity.RESULT_CANCELED, null);
            controller.resume();
            awaitValidation();
            assertFocus("Import game");
            ArrayList<View> notices = new ArrayList<>();
            activity.getWindow().getDecorView().findViewsWithText(notices, "Nothing imported",
                    View.FIND_VIEWS_WITH_TEXT);
            assertEquals(1, notices.size());
            assertNull(shadowOf(activity).getNextStartedActivityForResult());
        }
    }

    @Test public void repeatedConfirmStartsOnlyOneMutedGraphicsCheck() {
        move(View.FOCUS_DOWN, "Settings");
        press(KeyEvent.KEYCODE_BUTTON_A);
        press(KeyEvent.KEYCODE_BUTTON_A);
        move(View.FOCUS_DOWN, "Run graphics check");
        press(KeyEvent.KEYCODE_BUTTON_A);
        press(KeyEvent.KEYCODE_BUTTON_A);
        var launch = shadowOf(activity).getNextStartedActivityForResult();
        assertNotNull(launch);
        assertEquals(EngineActivity.class.getName(), launch.intent.getComponent().getClassName());
        assertTrue(launch.intent.getBooleanExtra(EngineActivity.GRAPHICS_CHECK, false));
        assertTrue(launch.intent.getBooleanExtra(EngineActivity.MUTE, false));
        assertNull("Duplicate engine session", shadowOf(activity).getNextStartedActivityForResult());
    }

    @Test public void simulatedValidatedAdventureStartsOnlyOneGameplaySession() {
        // Drive only the launcher presentation. No game data or native activity is loaded here.
        LauncherWork work = (LauncherWork) activity.onRetainNonConfigurationInstance();
        work.status = AppStorage.AssetStatus.READY;
        work.hasSave = false;
        work.render.run();
        move(View.FOCUS_UP, "Play");
        work.hasSave = true;
        work.render.run();
        assertFocus("Continue");
        press(KeyEvent.KEYCODE_BUTTON_A);
        press(KeyEvent.KEYCODE_BUTTON_A);
        var launch = shadowOf(activity).getNextStartedActivityForResult();
        assertNotNull(launch);
        assertEquals(EngineActivity.class.getName(), launch.intent.getComponent().getClassName());
        assertFalse(launch.intent.getBooleanExtra(EngineActivity.GRAPHICS_CHECK, true));
        assertFalse(launch.intent.getBooleanExtra(EngineActivity.MUTE, true));
        assertNull(shadowOf(activity).getNextStartedActivityForResult());
    }
}
