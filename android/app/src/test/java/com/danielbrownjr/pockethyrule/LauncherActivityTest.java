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
import android.content.ContentProvider;
import android.content.ContentValues;
import android.content.Intent;
import android.content.pm.ProviderInfo;
import android.database.Cursor;
import android.database.MatrixCursor;
import android.net.Uri;
import android.os.Looper;
import android.os.ParcelFileDescriptor;
import android.provider.OpenableColumns;
import android.view.KeyEvent;
import android.view.View;
import android.widget.Button;
import java.io.ByteArrayOutputStream;
import java.io.FileNotFoundException;
import java.io.IOException;
import java.io.OutputStream;
import java.nio.file.Files;
import java.nio.file.Path;
import java.security.MessageDigest;
import java.time.Instant;
import java.util.ArrayList;
import java.util.HexFormat;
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
import org.robolectric.shadows.ShadowContentResolver;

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
            if (!work.checking && !work.importing()) {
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

    private void focusSprite() {
        focusExport();
        move(View.FOCUS_DOWN, "Import Character Sprite");
    }

    private int pickSprite() {
        press(KeyEvent.KEYCODE_BUTTON_A);
        press(KeyEvent.KEYCODE_BUTTON_A);
        var open = shadowOf(activity).getNextStartedActivityForResult();
        assertNotNull(open);
        assertNull("Duplicate picker", shadowOf(activity).getNextStartedActivityForResult());
        assertEquals(Intent.ACTION_OPEN_DOCUMENT, open.intent.getAction());
        assertEquals("*/*", open.intent.getType());
        assertTrue(open.intent.hasCategory(Intent.CATEGORY_OPENABLE));
        assertEquals(Intent.FLAG_GRANT_READ_URI_PERMISSION, open.intent.getFlags());
        return open.requestCode;
    }

    private void deliverSprite(int request, int result, Uri uri) throws InterruptedException {
        controller.pause();
        activity.onActivityResult(request, result, new Intent().setData(uri));
        controller.resume();
        awaitValidation();
        assertFocus("Import Character Sprite");
        assertNull(shadowOf(activity).getNextStartedActivityForResult());
    }

    private static final Uri SPRITE_DOC = Uri.parse("content://sprite.test/document/4835");

    private static class SpriteProvider extends ContentProvider {
        final Path document;
        String name = "Finch.zspr";

        SpriteProvider(Activity activity) {
            document = activity.getCacheDir().toPath().resolve("input");
            ProviderInfo info = new ProviderInfo();
            info.authority = SPRITE_DOC.getAuthority();
            attachInfo(activity.getApplicationContext(), info);
            ShadowContentResolver.registerProviderInternal(info.authority, this);
        }

        @Override public boolean onCreate() { return true; }
        @Override public String getType(Uri uri) { return "application/zip"; }
        @Override public Cursor query(Uri uri, String[] projection, String where, String[] args, String order) {
            assertFalse(Looper.getMainLooper().isCurrentThread());
            assertArrayEquals(new String[]{OpenableColumns.DISPLAY_NAME}, projection);
            MatrixCursor cursor = new MatrixCursor(projection);
            cursor.addRow(new Object[]{name});
            return cursor;
        }
        @Override public ParcelFileDescriptor openFile(Uri uri, String mode) throws FileNotFoundException {
            assertFalse(Looper.getMainLooper().isCurrentThread());
            assertEquals("r", mode);
            if (!Files.exists(document)) throw new FileNotFoundException(document.toString());
            return ParcelFileDescriptor.open(document.toFile(), ParcelFileDescriptor.MODE_READ_ONLY);
        }
        @Override public Uri insert(Uri uri, ContentValues values) { throw new AssertionError(); }
        @Override public int delete(Uri uri, String where, String[] args) { throw new AssertionError(); }
        @Override public int update(Uri uri, ContentValues values, String where, String[] args) {
            throw new AssertionError();
        }
    }

    @Test public void spritePickerIgnoresCancelledLateAndNonDocumentResultsAcrossRotation() throws Exception {
        SpriteProvider provider = new SpriteProvider(activity);
        Files.write(provider.document, ZsprFixture.create(2));
        focusSprite();
        int request = pickSprite();
        controller.recreate();
        activity = controller.get();
        deliverSprite(request, Activity.RESULT_CANCELED, SPRITE_DOC);
        assertTrue(visible("Sprite import cancelled"));
        deliverSprite(request, Activity.RESULT_OK, SPRITE_DOC);
        assertTrue(visible("Sprite import cancelled"));
        deliverSprite(pickSprite(), Activity.RESULT_OK, null);
        assertTrue(visible("No document received"));
        for (Uri uri : new Uri[]{Uri.fromFile(provider.document.toFile()), Uri.parse("content:///file")}) {
            deliverSprite(pickSprite(), Activity.RESULT_OK, uri);
            assertTrue(visible("Choose a .zspr document"));
        }
        assertFalse(Files.exists(activity.getFilesDir().toPath().resolve("figuren")));
        press(KeyEvent.KEYCODE_BUTTON_B);
        assertFocus("Settings");
    }

    @Test public void spriteImportUsesDocumentNameAndValidatedBytesWithoutChangingAnyAdventure() throws Exception {
        Path files = activity.getFilesDir().toPath();
        Path vanilla = files.resolve("adventures/vanilla/saves/sram.dat");
        Path lab = files.resolve("adventures/qa-field/saves/sram.dat");
        // A launcher storage check would remove this interrupted game setup.
        Path stage = Files.createDirectories(files.resolve("engine/.game-import")).resolve("sentinel");
        Files.write(stage, new byte[]{7});
        Files.createDirectories(lab.getParent());
        Files.write(vanilla, new byte[]{1, 2, 3});
        Files.write(lab, new byte[]{4, 5, 6});
        SpriteProvider provider = new SpriteProvider(activity);
        byte[] sprite = ZsprFixture.create(2);
        Files.write(provider.document, sprite);
        focusSprite();
        Path installed = files.resolve("figuren/Finch.zspr");
        deliverSprite(pickSprite(), Activity.RESULT_CANCELED, SPRITE_DOC);
        assertArrayEquals(new byte[]{7}, Files.readAllBytes(stage));
        for (int attempt = 0; attempt < 2; ++attempt) {
            deliverSprite(pickSprite(), Activity.RESULT_OK, SPRITE_DOC);
            assertTrue(visible("Finch is available"));
            assertTrue(visible("Settings > Ground, Link > Look of Link"));
            assertTrue(visible("Original"));
            assertArrayEquals(sprite, Files.readAllBytes(installed));
        }
        provider.name = "../Outside.zspr";
        deliverSprite(pickSprite(), Activity.RESULT_OK, SPRITE_DOC);
        assertTrue(visible("Use a .zspr name"));
        assertFalse(Files.exists(files.resolve("Outside.zspr")));
        provider.name = "Other.zspr";
        Files.write(provider.document, new byte[]{1, 2});
        deliverSprite(pickSprite(), Activity.RESULT_OK, SPRITE_DOC);
        assertTrue(visible("Choose a ZSPR version 1"));
        assertFalse(Files.exists(files.resolve("figuren/Other.zspr")));
        Files.delete(provider.document);
        deliverSprite(pickSprite(), Activity.RESULT_OK, SPRITE_DOC);
        assertTrue(visible("Sprite import failed"));
        assertFalse(visible(provider.document.toString()));
        // When supplied locally, verify the private sprite before sending it over the same provider.
        String extra = System.getenv("HYRULE_TEST_ZSPR");
        if (extra != null) {
            Path source = Path.of(extra);
            provider.name = source.getFileName().toString();
            assertTrue(Files.size(source) <= 33000);
            byte[] data = Files.readAllBytes(source);
            String digest = HexFormat.of().formatHex(MessageDigest.getInstance("SHA-256").digest(data));
            assertEquals(System.getenv("HYRULE_TEST_ZSPR_SHA256"), digest);
            Files.write(provider.document, data);
            deliverSprite(pickSprite(), Activity.RESULT_OK, SPRITE_DOC);
            assertTrue(visible("is available"));
            assertArrayEquals(data, Files.readAllBytes(files.resolve("figuren").resolve(provider.name)));
            System.out.println("PASS private sprite via Android document provider, bytes=" + data.length + " " + digest);
        }
        assertArrayEquals(sprite, Files.readAllBytes(installed));
        assertArrayEquals(new byte[]{1, 2, 3}, Files.readAllBytes(vanilla));
        assertArrayEquals(new byte[]{4, 5, 6}, Files.readAllBytes(lab));
        assertArrayEquals(new byte[]{7}, Files.readAllBytes(stage));
        assertFalse(Files.exists(vanilla.getParent().getParent().resolve("figuren")));
        assertFalse(Files.exists(lab.getParent().getParent().resolve("figuren")));
        LauncherWork work = (LauncherWork)activity.onRetainNonConfigurationInstance();
        assertNull(work.result);
        assertNull(work.labMessage);
        controller.pause().resume();
        awaitValidation();
        assertFalse("Ordinary lifecycle checks still run", Files.exists(stage));
    }

    @Test public void backCancelsInFlightSpriteImportAfterRecreation() throws Exception {
        CountDownLatch opened = new CountDownLatch(1);
        CountDownLatch release = new CountDownLatch(1);
        SpriteProvider provider = new SpriteProvider(activity) {
            @Override public ParcelFileDescriptor openFile(Uri uri, String mode) throws FileNotFoundException {
                opened.countDown();
                try {
                    if (!release.await(5, TimeUnit.SECONDS)) throw new FileNotFoundException();
                } catch (InterruptedException interrupted) {
                    Thread.currentThread().interrupt();
                    throw new FileNotFoundException();
                }
                return super.openFile(uri, mode);
            }
        };
        Files.write(provider.document, ZsprFixture.create(2));
        focusSprite();
        int request = pickSprite();
        try {
            controller.pause();
            activity.onActivityResult(request, Activity.RESULT_OK, new Intent().setData(SPRITE_DOC));
            controller.resume();
            assertTrue(opened.await(2, TimeUnit.SECONDS));
            controller.recreate();
            activity = controller.get();
            assertFocus("Cancel import");
            press(KeyEvent.KEYCODE_BUTTON_B);
        } finally {
            release.countDown();
        }
        awaitValidation();
        assertFocus("Import Character Sprite");
        assertTrue(visible("Sprite import cancelled"));
        assertFalse(Files.exists(activity.getFilesDir().toPath().resolve("figuren/Finch.zspr")));
    }

    private String chooseExportDestination(Uri destination) throws InterruptedException {
        press(KeyEvent.KEYCODE_BUTTON_A);
        press(KeyEvent.KEYCODE_BUTTON_A);
        awaitExport(() -> shadowOf(activity).peekNextStartedActivityForResult() != null);
        var create = shadowOf(activity).getNextStartedActivityForResult();
        assertNull(shadowOf(activity).getNextStartedActivityForResult());
        assertEquals(Intent.ACTION_CREATE_DOCUMENT, create.intent.getAction());
        assertEquals("application/x-ndjson", create.intent.getType());
        assertTrue(create.intent.hasCategory(Intent.CATEGORY_OPENABLE));
        String title = create.intent.getStringExtra(Intent.EXTRA_TITLE);
        assertNotNull(title);
        assertTrue(title, title.matches("PocketHyrule-[0-9A-Za-z.-]+-(exported-)?[0-9]{8}T[0-9]{6}Z-[0-9a-f]{16}-diagnostics\\.jsonl"));
        assertEquals(Intent.FLAG_GRANT_WRITE_URI_PERMISSION, create.intent.getFlags() &
                (Intent.FLAG_GRANT_READ_URI_PERMISSION | Intent.FLAG_GRANT_WRITE_URI_PERMISSION |
                        Intent.FLAG_GRANT_PERSISTABLE_URI_PERMISSION | Intent.FLAG_GRANT_PREFIX_URI_PERMISSION));
        controller.pause();
        activity.onActivityResult(create.requestCode, destination == null ? Activity.RESULT_CANCELED :
                Activity.RESULT_OK, destination == null ? null : new Intent().setData(destination));
        controller.resume();
        awaitValidation();
        return title;
    }

    @Test public void lateSpriteResultCannotTakeOverPendingDiagnosticExport() throws Exception {
        SpriteProvider provider = new SpriteProvider(activity);
        Files.write(provider.document, ZsprFixture.create(2));
        DiagnosticStore.start(activity, null, 250, Instant.parse("2027-01-01T18:22:14Z").toEpochMilli()).close(400);
        Path files = activity.getFilesDir().toPath();
        byte[] expected = Files.readAllBytes(files.resolve("diagnostics/recording-0.jsonl"));
        focusSprite();
        int sprite = pickSprite();
        deliverSprite(sprite, Activity.RESULT_CANCELED, null);

        move(View.FOCUS_UP, "Export latest recording");
        press(KeyEvent.KEYCODE_BUTTON_A);
        awaitExport(() -> shadowOf(activity).peekNextStartedActivityForResult() != null);
        var export = shadowOf(activity).getNextStartedActivityForResult();
        assertEquals(Intent.ACTION_CREATE_DOCUMENT, export.intent.getAction());
        assertTrue(export.intent.getStringExtra(Intent.EXTRA_TITLE).contains("-20270101T182214Z-"));
        controller.recreate();
        activity = controller.get();
        Uri destination = Uri.parse("content://local/after-rotation");
        ByteArrayOutputStream copy = new ByteArrayOutputStream();
        shadowOf(activity.getContentResolver()).registerOutputStreamSupplier(destination, () -> copy);
        controller.pause();
        activity.onActivityResult(sprite, Activity.RESULT_OK, new Intent().setData(SPRITE_DOC));
        activity.onActivityResult(export.requestCode, Activity.RESULT_OK, new Intent().setData(destination));
        controller.resume();
        awaitExport(() -> visible("Latest recording exported"));
        awaitValidation();
        assertArrayEquals(expected, copy.toByteArray());
        assertFalse(Files.exists(files.resolve("figuren/Finch.zspr")));
        assertFocus("Export latest recording");
    }

    @Test public void pickerKeepsRecordingIdentityThroughCancelRepeatRotationAndLegacyExport()
            throws Exception {
        long start = Instant.parse("2027-01-01T18:22:14Z").toEpochMilli();
        DiagnosticStore.start(activity, null, 250, start).close(400);
        focusExport();
        String prefix = "PocketHyrule-" + BuildConfig.VERSION_NAME.replace("0.1.0-", "") + "-20270101T182214Z-";
        String first = chooseExportDestination(null);
        assertTrue(first.startsWith(prefix));
        assertFocus("Export latest recording");
        assertEquals(first, chooseExportDestination(null));
        DiagnosticStore.start(activity, null, 250, start).close(400);
        String second = chooseExportDestination(null);
        assertTrue(second.startsWith(prefix));
        assertFalse(first.equals(second));
        Path latest = activity.getFilesDir().toPath().resolve("diagnostics/recording-0.jsonl");
        Files.write(latest, ("{\"v\":1,\"kind\":\"recording_start\",\"t_ms\":5,"
                + "\"version_name\":\"0.1.0-alpha.5.5\"}\n").getBytes(java.nio.charset.StandardCharsets.UTF_8));
        assertTrue(chooseExportDestination(null).startsWith("PocketHyrule-alpha.5.5-exported-"));
        assertFocus("Export latest recording");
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
        String proposed = chooseExportDestination(null);
        assertTrue(visible("Export cancelled"));
        assertEquals(0, copy.size());
        assertFocus("Export latest recording");
        Uri denied = Uri.parse("content://local/denied");
        shadowOf(activity.getContentResolver()).registerOutputStreamSupplier(denied, () -> new OutputStream() {
            @Override public void write(int value) throws IOException { throw new IOException("full"); }
        });
        assertEquals(proposed, chooseExportDestination(denied));
        awaitExport(() -> visible("Export failed"));
        assertArrayEquals(expected, Files.readAllBytes(latest));
        assertFocus("Export latest recording");
        assertEquals(proposed, chooseExportDestination(selected));
        awaitExport(() -> visible("Latest recording exported"));
        assertArrayEquals(expected, copy.toByteArray());
        assertFocus("Export latest recording");
        Uri another = Uri.parse("content://local/second-copy");
        ByteArrayOutputStream repeat = new ByteArrayOutputStream();
        shadowOf(activity.getContentResolver()).registerOutputStreamSupplier(another, () -> repeat);
        assertEquals(proposed, chooseExportDestination(another));
        awaitExport(() -> repeat.size() > 0 && visible("Latest recording exported"));
        assertArrayEquals(expected, repeat.toByteArray());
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
