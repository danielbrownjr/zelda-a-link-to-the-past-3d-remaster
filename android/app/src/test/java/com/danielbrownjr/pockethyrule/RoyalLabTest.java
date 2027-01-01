package com.danielbrownjr.pockethyrule;

import static android.view.KeyEvent.*;
import static org.junit.Assert.*;
import static org.robolectric.Shadows.shadowOf;

import android.app.Activity;
import android.content.ContentProvider;
import android.content.ContentValues;
import android.content.Intent;
import android.database.Cursor;
import android.net.Uri;
import android.os.Looper;
import android.os.ParcelFileDescriptor;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.widget.ImageView;
import java.io.File;
import java.io.FileNotFoundException;
import java.nio.file.Files;
import java.nio.file.Path;
import java.util.ArrayList;
import java.util.concurrent.TimeUnit;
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
public class RoyalLabTest {
    private ActivityController<LauncherActivity> controller;
    private LauncherActivity activity;
    private LauncherWork work;

    @Before public void setup() throws Exception {
        controller = Robolectric.buildActivity(LauncherActivity.class).setup();
        attach();
    }

    private void attach() throws Exception {
        activity = controller.get();
        work = (LauncherWork)activity.onRetainNonConfigurationInstance();
        drain();
    }

    @After public void close() {
        controller.pause().stop().destroy();
    }

    private void drain() throws Exception {
        for (int i = 0; i < 500; ++i) {
            idle(5);
            if (!work.checking && work.labJob == null) return;
            Thread.sleep(10);
        }
        fail("Storage worker stalled");
    }

    private static void idle(long ms) {
        shadowOf(Looper.getMainLooper()).idleFor(ms,TimeUnit.MILLISECONDS);
    }

    private View find(String text) {
        ArrayList<View> found = new ArrayList<>();
        activity.getWindow().getDecorView().findViewsWithText(found,text,View.FIND_VIEWS_WITH_TEXT);
        return found.isEmpty() ? null : found.get(0);
    }

    private static ImageView mark(View view) {
        if (view instanceof ImageView) return (ImageView)view;
        if (view instanceof ViewGroup group) {
            for (int i=0; i<group.getChildCount(); i++) {
                ImageView child = mark(group.getChildAt(i));
                if (child!=null) return child;
            }
        }
        return null;
    }

    private void taps(int n) {
        ImageView logo = mark(activity.findViewById(android.R.id.content));
        assertNotNull(logo);
        for (int i=0; i<n; i++) {
            assertTrue(logo.performClick());
            idle(60);
        }
    }

    private void key(int id, int code, int action) {
        activity.dispatchKeyEvent(new KeyEvent(0,0,action,code,0,0,id,0,0,InputDevice.SOURCE_GAMEPAD));
    }

    private void chord(int id) {
        for (int key : new int[]{KEYCODE_BUTTON_L2,KEYCODE_BUTTON_R2,KEYCODE_BUTTON_START})
            key(id,key,ACTION_DOWN);
    }

    @Test public void sevenTapsHomeOnlyAndBackPreservesLauncher() {
        taps(6);
        assertNull(find("Royal Laboratory"));
        idle(1100);
        taps(1);
        assertNull(find("Royal Laboratory"));
        find("Settings").performClick();
        taps(7);
        assertNull(find("Royal Laboratory"));
        activity.onBackPressed();
        taps(7);
        assertNotNull(find("Royal Laboratory"));
        assertNotNull(find("QAALL"));
        assertNotNull(find("QAFOG"));
        assertNull(find("Launch Field"));
        key(1,KEYCODE_BUTTON_B,ACTION_UP);
        assertNull(find("Royal Laboratory"));
        assertNotNull(find("Import game"));
        assertNull(shadowOf(activity).getNextStartedActivityForResult());
    }

    @Test public void chordRequiresContinuousHoldOnOneDeviceAndFocus() throws Exception {
        key(1,KEYCODE_BUTTON_L2,ACTION_DOWN);
        key(2,KEYCODE_BUTTON_R2,ACTION_DOWN);
        key(1,KEYCODE_BUTTON_START,ACTION_DOWN);
        idle(3100);
        assertNull(find("Royal Laboratory"));
        chord(1);
        idle(2900);
        key(1,KEYCODE_BUTTON_R2,ACTION_UP);
        idle(150);
        assertNull(find("Royal Laboratory"));
        chord(1);
        activity.onWindowFocusChanged(false);
        idle(3050);
        activity.onWindowFocusChanged(true);
        assertNull(find("Royal Laboratory"));
        chord(1);
        controller.pause();
        idle(3100);
        controller.resume();
        drain();
        assertNull(find("Royal Laboratory"));
        chord(1);
        idle(2999);
        assertNull(find("Royal Laboratory"));
        idle(1);
        assertNotNull(find("Royal Laboratory"));
        assertNull(shadowOf(activity).getNextStartedActivityForResult());
    }

    @Test public void analogShouldersAndStart() {
        MotionEvent.PointerCoords axes = new MotionEvent.PointerCoords();
        axes.setAxisValue(MotionEvent.AXIS_LTRIGGER,1f);
        axes.setAxisValue(MotionEvent.AXIS_RTRIGGER,.9f);
        MotionEvent.PointerProperties props = new MotionEvent.PointerProperties();
        props.id=0;
        MotionEvent event = MotionEvent.obtain(0,0,MotionEvent.ACTION_MOVE,1,
                new MotionEvent.PointerProperties[]{props},new MotionEvent.PointerCoords[]{axes},
                0,0,1,1,7,0,InputDevice.SOURCE_JOYSTICK,0);
        activity.dispatchGenericMotionEvent(event);
        event.recycle();
        key(7,KEYCODE_BUTTON_START,ACTION_DOWN);
        idle(3001);
        assertNotNull(find("Royal Laboratory"));
    }

    private int pick() {
        assertTrue(find("Import QA save bank").performClick());
        var request = shadowOf(activity).getNextStartedActivityForResult();
        assertEquals(Intent.ACTION_OPEN_DOCUMENT,request.intent.getAction());
        assertTrue(request.intent.hasCategory(Intent.CATEGORY_OPENABLE));
        assertEquals(Intent.FLAG_GRANT_READ_URI_PERMISSION,request.intent.getFlags());
        return request.requestCode;
    }

    @Test public void rotationKeepsLabButFreshLauncherAndLateResultDoNot() throws Exception {
        taps(7);
        int request = pick();
        controller.recreate();
        attach();
        assertNotNull(find("Royal Laboratory"));
        activity.onActivityResult(request,Activity.RESULT_CANCELED,null);
        work.render.run();
        assertNotNull(find("Import cancelled"));
        close();
        setup();
        assertNull(find("Royal Laboratory"));
        activity.onActivityResult(request,Activity.RESULT_OK,new Intent().setData(Uri.parse("content://late/field")));
        assertNull(work.labJob);
        assertNull(work.stage);
        assertNull(shadowOf(activity).getNextStartedActivityForResult());
    }

    private void deliver(Uri address) throws Exception {
        int request = pick();
        controller.pause();
        activity.onActivityResult(request,Activity.RESULT_OK,new Intent().setData(address));
        controller.resume();
        drain();
    }

    @Test public void pickerDoesNotUseDisplayNameOrStartGameImport() throws Exception {
        taps(7);
        deliver(Uri.parse("file:///qa-field/saves/sram.dat"));
        assertNotNull(find("Choose a document"));
        assertNull(work.stage);
        File doc = new File(activity.getCacheDir(),"lab-test");
        ContentProvider provider = new ContentProvider() {
            @Override public boolean onCreate() { return true; }
            @Override public String getType(Uri uri) { return "application/zip"; }
            @Override public Cursor query(Uri u,String[] p,String s,String[] a,String o) {
                throw new AssertionError("must not query metadata");
            }
            @Override public Uri insert(Uri uri,ContentValues v) { throw new AssertionError(); }
            @Override public int delete(Uri u,String s,String[] a) { throw new AssertionError(); }
            @Override public int update(Uri u,ContentValues v,String s,String[] a) { throw new AssertionError(); }
            @Override public ParcelFileDescriptor openFile(Uri u,String mode) throws FileNotFoundException {
                assertEquals("r",mode);
                return ParcelFileDescriptor.open(doc,ParcelFileDescriptor.MODE_READ_ONLY);
            }
        };
        android.content.pm.ProviderInfo info = new android.content.pm.ProviderInfo();
        info.authority = "fixture";
        provider.attachInfo(activity.getApplicationContext(),info);
        ShadowContentResolver.registerProviderInternal(info.authority,provider);
        Uri address=Uri.parse("content://fixture/vanilla/saves/sram.dat");
        Files.write(doc.toPath(),new byte[8191]);
        try (ParcelFileDescriptor file = activity.getContentResolver().openFileDescriptor(
                address, "r", new android.os.CancellationSignal());
             var stream = new ParcelFileDescriptor.AutoCloseInputStream(file)) {
            assertEquals(8191, stream.readAllBytes().length);
        }
        deliver(address);
        assertTrue(work.labMessage,work.labMessage.contains("8,192"));
        assertFalse(work.field || work.routes);
        assertNull(work.result);
        // CI omits private banks. The same provider accepts exact QA-01 bytes
        // locally when the operator supplies the unpacked profiles directory.
        String kit=System.getenv("ROYAL_LAB_PROFILES");
        if (kit!=null) {
            for (String bank : new String[]{"routes","field"}) {
                byte[] data=Files.readAllBytes(Path.of(kit,bank,"saves/sram.dat"));
                Files.write(doc.toPath(),data);
                deliver(address);
                assertTrue(work.labMessage,work.labMessage.contains("installed"));
                assertArrayEquals(data,Files.readAllBytes(activity.getFilesDir().toPath()
                        .resolve("adventures/qa-"+bank+"/saves/sram.dat")));
            }
            assertTrue(work.field && work.routes);
            deliver(address);
            assertTrue(work.labMessage.contains("already exists"));
            assertFalse(work.hasSave);
            System.out.println("PASS both private QA-01 banks over content URI and duplicate refusal");
        }
    }

    @Test public void eachSessionIsExplicitAndReturnsToVanilla() throws Exception {
        for (LabBank bank : LabBank.values()) {
            // Supply simulated readiness only. Exercise actual navigation and intent creation.
            work.status=AppStorage.AssetStatus.READY;
            work.field=work.routes=true;
            work.render.run();
            taps(7);
            View launch=find("Launch "+bank.title);
            assertTrue(launch.performClick());
            assertTrue(launch.performClick());
            var request=shadowOf(activity).getNextStartedActivityForResult();
            assertNull(shadowOf(activity).getNextStartedActivityForResult());
            assertEquals(bank.id,request.intent.getStringExtra(EngineActivity.ADVENTURE));
            assertArrayEquals(new String[]{"--"+bank.id},EngineActivity.argumentsFor(request.intent,false));
            assertNull(EngineActivity.argumentsFor(request.intent,true));
            request.intent.putExtra(EngineActivity.MUTE,true);
            assertArrayEquals(new String[]{"--mute","--"+bank.id},EngineActivity.argumentsFor(request.intent,false));
            request.intent.putExtra(EngineActivity.GRAPHICS_CHECK,true);
            assertNull(EngineActivity.argumentsFor(request.intent,false));
            controller.pause();
            activity.onActivityResult(request.requestCode,EngineActivity.LAB_REJECTED,null);
            controller.resume();
            drain();
            assertNull(find("Royal Laboratory"));
            assertNotNull(find("Laboratory unavailable"));
            assertNull(shadowOf(activity).getNextStartedActivityForResult());
            work.status=AppStorage.AssetStatus.READY;
            work.hasSave=true;
            work.render.run();
            find("Continue").performClick();
            var vanilla=shadowOf(activity).getNextStartedActivityForResult();
            assertEquals("vanilla",vanilla.intent.getStringExtra(EngineActivity.ADVENTURE));
            assertArrayEquals(new String[0],EngineActivity.argumentsFor(vanilla.intent,false));
            activity.onActivityResult(vanilla.requestCode,Activity.RESULT_OK,null);
        }
        assertNull(EngineActivity.argumentsFor(new Intent(),false));
        assertNull(EngineActivity.argumentsFor(new Intent().putExtra(EngineActivity.ADVENTURE,"../vanilla"),false));
    }
}
