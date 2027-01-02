package com.danielbrownjr.pockethyrule;

import static android.view.MotionEvent.ACTION_CANCEL;
import static android.view.MotionEvent.ACTION_DOWN;
import static android.view.MotionEvent.ACTION_MOVE;
import static android.view.MotionEvent.ACTION_POINTER_DOWN;
import static android.view.MotionEvent.ACTION_POINTER_UP;
import static android.view.MotionEvent.ACTION_UP;
import static org.junit.Assert.*;

import android.os.SystemClock;
import android.view.InputDevice;
import android.view.MotionEvent;
import java.util.ArrayList;
import java.util.Arrays;
import org.junit.Test;
import org.junit.runner.RunWith;
import org.robolectric.RobolectricTestRunner;
import org.robolectric.annotation.Config;
import org.robolectric.annotation.LooperMode;

@RunWith(RobolectricTestRunner.class)
@Config(sdk = 30)
@LooperMode(LooperMode.Mode.PAUSED)
public final class TouchSurfaceBridgeTest {
    private record Sample(long token, int device, int action, int changed, long time,
                          int[] ids, float[] x, float[] y) {}

    private static final class Probe implements TouchSurfaceBridge.Transport {
        final ArrayList<Sample> samples = new ArrayList<>();
        final ArrayList<Long> aborts = new ArrayList<>();
        boolean enabled = true, reject;
        int opens;
        long token = 0x100000003L;

        @Override public boolean available() { return enabled; }
        @Override public long open(int width, int height, long uptime) {
            assertEquals(800, width);
            assertEquals(375, height);
            assertEquals(SystemClock.uptimeMillis(), uptime);
            opens++;
            return token;
        }
        @Override public void abort(long epoch) { aborts.add(epoch); }
        @Override public boolean send(long epoch, int device, int action, int changed, long time,
                int count, int[] ids, float[] x, float[] y) {
            if (reject) return false;
            samples.add(new Sample(epoch, device, action, changed, time, Arrays.copyOf(ids, count),
                    Arrays.copyOf(x, count), Arrays.copyOf(y, count)));
            return true;
        }
    }

    private final Probe probe = new Probe();
    private final TouchSurfaceBridge bridge = TouchSurfaceBridge.create(true, probe);
    private long start = SystemClock.uptimeMillis();

    private MotionEvent event(int action, int elapsed, int tool, int flags, int... ids) {
        MotionEvent.PointerProperties[] properties = new MotionEvent.PointerProperties[ids.length];
        MotionEvent.PointerCoords[] coords = new MotionEvent.PointerCoords[ids.length];
        for (int i = 0; i < ids.length; ++i) {
            properties[i] = new MotionEvent.PointerProperties();
            properties[i].id = ids[i];
            properties[i].toolType = tool;
            coords[i] = new MotionEvent.PointerCoords();
            coords[i].x = ids[i] + elapsed;
            coords[i].y = ids[i] + 100;
        }
        return MotionEvent.obtain(start, start + elapsed, action, ids.length, properties, coords,
                0, 0, 1, 1, 19, 0, InputDevice.SOURCE_TOUCHSCREEN, flags);
    }

    private MotionEvent fingers(int action, int elapsed, int... ids) {
        return event(action, elapsed, MotionEvent.TOOL_TYPE_FINGER, 0, ids);
    }

    private void deliver(MotionEvent e) {
        assertTrue(bridge.handle(e, 800, 375, true));
        e.recycle();
    }

    @Test public void disabledAndGraphicsSessionsLeaveTheOriginalSurfaceInPlace() {
        assertNull(TouchSurfaceBridge.create(false, probe));
        probe.enabled = false;
        assertNull(TouchSurfaceBridge.create(true, probe));
        assertEquals(0, probe.opens);
        assertTrue(probe.samples.isEmpty());
    }

    @Test public void mouseStylusAndTrackpadDelegateWithoutOpeningASession() {
        MotionEvent stylus = event(ACTION_DOWN, 0, MotionEvent.TOOL_TYPE_STYLUS, 0, 2);
        assertFalse(bridge.handle(stylus, 800, 375, true));
        stylus.recycle();
        MotionEvent other = fingers(ACTION_DOWN, 0, 2);
        for (int source : new int[]{InputDevice.SOURCE_MOUSE, InputDevice.SOURCE_TOUCHPAD,
                InputDevice.SOURCE_TOUCHSCREEN | InputDevice.SOURCE_MOUSE}) {
            other.setSource(source);
            assertFalse(bridge.handle(other, 800, 375, true));
        }
        other.recycle();
        assertEquals(0, probe.opens);
    }

    @Test public void reorderedIndicesAndReusedIdsPreserveFinalUpPositionAndTime() {
        deliver(fingers(ACTION_DOWN, 0, 12));
        deliver(fingers(ACTION_POINTER_DOWN | 1 << MotionEvent.ACTION_POINTER_INDEX_SHIFT, 1, 12, 7));
        deliver(fingers(ACTION_MOVE, 2, 7, 12));
        deliver(fingers(ACTION_POINTER_UP, 3, 7, 12));
        deliver(fingers(ACTION_POINTER_DOWN, 4, 7, 12));
        deliver(fingers(ACTION_POINTER_UP, 5, 12, 7));
        deliver(fingers(ACTION_UP, 6, 7));
        int[] changed = {12, 7, -1, 7, 7, 12, 7};
        assertEquals(changed.length, probe.samples.size());
        for (int i = 0; i < changed.length; ++i) {
            Sample s = probe.samples.get(i);
            assertEquals(19, s.device());
            assertEquals(probe.token, s.token());
            assertEquals(start + i, s.time());
            assertEquals(changed[i], s.changed());
        }
        assertArrayEquals(new int[]{7, 12}, probe.samples.get(2).ids());
        assertArrayEquals(new float[]{10, 15}, probe.samples.get(3).x(), 0);
        assertArrayEquals(new float[]{107, 112}, probe.samples.get(3).y(), 0);
        assertEquals(13f, probe.samples.get(6).x()[0], 0);
        assertEquals(1, probe.opens);
        assertTrue(probe.aborts.isEmpty());
    }

    @Test public void deliversIntermediateMoveBeforeReturningToTheTarget() {
        deliver(fingers(ACTION_DOWN, 0, 2));
        MotionEvent move = fingers(ACTION_MOVE, 50, 2);
        move.addBatch(start + 70, 2, 102, 1, 1, 0);
        deliver(move);
        assertEquals(3, probe.samples.size());
        assertEquals(start + 50, probe.samples.get(1).time());
        assertEquals(52f, probe.samples.get(1).x()[0], 0);
        assertEquals(start + 70, probe.samples.get(2).time());
        assertEquals(2f, probe.samples.get(2).x()[0], 0);
    }

    @Test public void cancelAbortsWithoutUpAndOnlyNewDownCanRearm() {
        deliver(fingers(ACTION_DOWN, 0, 2));
        deliver(fingers(ACTION_CANCEL, 1, 2));
        deliver(fingers(ACTION_MOVE, 2, 2));
        deliver(fingers(ACTION_UP, 3, 2));
        assertEquals(1, probe.samples.size());
        assertEquals(Arrays.asList(probe.token), probe.aborts);
        ++probe.token;
        start = SystemClock.uptimeMillis();
        deliver(fingers(ACTION_DOWN, 0, 2));
        assertEquals(probe.token, probe.samples.get(1).token());
    }

    @Test public void parentCancellationWithoutOriginalDeviceStillAborts() {
        deliver(fingers(ACTION_DOWN, 0, 7));
        MotionEvent cancel = MotionEvent.obtain(start, start + 1, ACTION_CANCEL, 0f, 0f, 0);
        cancel.setSource(InputDevice.SOURCE_UNKNOWN);
        deliver(cancel);
        assertEquals(Arrays.asList(probe.token), probe.aborts);
        assertEquals(1, probe.samples.size());
    }

    @Test public void canceledSecondaryContactHasDistinctWireCodeOnSupportedSdk() {
        MotionEvent e = event(ACTION_POINTER_UP, 5, MotionEvent.TOOL_TYPE_FINGER,
                MotionEvent.FLAG_CANCELED, 3, 8);
        assertEquals(ACTION_POINTER_UP, TouchSurfaceBridge.wireAction(e, 30));
        assertEquals(7, TouchSurfaceBridge.wireAction(e, 33));
        e.recycle();
    }

    @Test @Config(sdk = 33)
    public void canceledFinalUpAbortsAndSwallowsLateReleaseUntilFreshDown() {
        deliver(fingers(ACTION_DOWN, 0, 9));
        MotionEvent canceled = event(ACTION_UP, 3, MotionEvent.TOOL_TYPE_FINGER,
                MotionEvent.FLAG_CANCELED, 9);
        assertEquals(ACTION_UP, TouchSurfaceBridge.wireAction(canceled, 30));
        deliver(canceled);
        deliver(fingers(ACTION_UP, 4, 9));
        assertEquals(2, probe.samples.size());
        assertEquals(7, probe.samples.get(1).action());
        assertEquals(9, probe.samples.get(1).changed());
        deliver(fingers(ACTION_DOWN, 5, 9));
        deliver(fingers(ACTION_UP, 6, 9));
        assertEquals(ACTION_UP, probe.samples.get(3).action());
        assertEquals(2, probe.opens);
    }

    @Test @Config(sdk = 33)
    public void canceledPointerUpRetiresOnlyTheNamedContact() {
        deliver(fingers(ACTION_DOWN, 0, 13));
        deliver(fingers(ACTION_POINTER_DOWN, 1, 9, 13));
        deliver(event(ACTION_POINTER_UP | 1 << MotionEvent.ACTION_POINTER_INDEX_SHIFT, 2,
                MotionEvent.TOOL_TYPE_FINGER, MotionEvent.FLAG_CANCELED, 13, 9));
        deliver(fingers(ACTION_MOVE, 3, 13));
        deliver(fingers(ACTION_UP, 4, 13));
        assertEquals(7, probe.samples.get(2).action());
        assertEquals(9, probe.samples.get(2).changed());
        assertEquals(ACTION_MOVE, probe.samples.get(3).action());
        assertEquals(ACTION_UP, probe.samples.get(4).action());
        assertEquals(13, probe.samples.get(4).changed());
        assertEquals(1, probe.opens);
        assertTrue(probe.aborts.isEmpty());
    }

    @Test public void interruptionsRejectPreResumeDownAndDoNotLatchAnOldPointer() {
        deliver(fingers(ACTION_DOWN, 0, 3));
        SystemClock.sleep(10);
        bridge.interrupt();
        bridge.interrupt();
        deliver(fingers(ACTION_DOWN, 0, 3));
        deliver(fingers(ACTION_UP, 1, 3));
        assertEquals(1, probe.samples.size());
        assertEquals(1, probe.aborts.size());
        start = SystemClock.uptimeMillis();
        deliver(fingers(ACTION_DOWN, 0, 3));
        assertEquals(2, probe.opens);
        assertTrue(bridge.handle(fingers(ACTION_MOVE, 1, 3), 375, 800, true));
        deliver(fingers(ACTION_UP, 2, 3));
        assertTrue(bridge.handle(fingers(ACTION_DOWN, 3, 5), 800, 375, false));
        assertEquals(2, probe.aborts.size());
        assertEquals(2, probe.samples.size());
    }

    @Test public void admissionIsRecheckedAndQueueFailureAbortsTheWholeStream() {
        long first = probe.token;
        deliver(fingers(ACTION_DOWN, 0, 4));
        deliver(fingers(ACTION_UP, 1, 4));
        probe.token = 0;
        deliver(fingers(ACTION_DOWN, 2, 4));
        deliver(fingers(ACTION_UP, 3, 4));
        probe.token = first + 1;
        deliver(fingers(ACTION_DOWN, 4, 4));
        probe.reject = true;
        deliver(fingers(ACTION_MOVE, 5, 4));
        probe.reject = false;
        deliver(fingers(ACTION_UP, 6, 4));
        assertEquals(3, probe.opens);
        assertEquals(3, probe.samples.size());
        assertEquals(Arrays.asList(first + 1), probe.aborts);
    }

    @Test public void duplicateDownAndExcessContactsAbortBeforeSending() {
        deliver(fingers(ACTION_DOWN, 0, 7));
        deliver(fingers(ACTION_DOWN, 1, 7));
        start = SystemClock.uptimeMillis();
        deliver(fingers(ACTION_DOWN, 0, 7));
        deliver(fingers(ACTION_MOVE, 1, 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10));
        assertEquals(2, probe.samples.size());
        assertEquals(2, probe.aborts.size());
    }
}
