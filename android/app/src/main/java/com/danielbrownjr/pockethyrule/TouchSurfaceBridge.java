package com.danielbrownjr.pockethyrule;

import android.os.Build;
import android.os.SystemClock;
import android.view.InputDevice;
import android.view.MotionEvent;

/** UI-thread adapter. The game thread owns hit testing, contact lifetimes and gameplay. */
final class TouchSurfaceBridge {
    private static final int MAX_CONTACTS = 10;
    // Distinct wire code for an aborted contact. Never synthesize a normal up.
    private static final int ABORT_POINTER = 7;

    private static native boolean enabled();
    private static native long begin(int width, int height, long uptimeMillis);
    private static native void invalidate(long token);
    private static native boolean packet(long token, int device, int action, int changedId,
            long eventTime, int count, int[] ids, float[] x, float[] y);

    interface Transport {
        boolean available();
        long open(int width, int height, long uptime);
        void abort(long token);
        // Copy the active prefix before returning. Arrays are reused on the next sample.
        boolean send(long token, int device, int action, int changedId, long time, int count,
                int[] ids, float[] x, float[] y);
    }

    static final Transport NATIVE = new Transport() {
        @Override public boolean available() { return enabled(); }
        @Override public long open(int width, int height, long uptime) { return begin(width, height, uptime); }
        @Override public void abort(long token) { invalidate(token); }
        @Override public boolean send(long token, int device, int action, int changedId, long time,
                int count, int[] ids, float[] x, float[] y) {
            return packet(token, device, action, changedId, time, count, ids, x, y);
        }
    };

    static TouchSurfaceBridge create(boolean gameplay, Transport transport) {
        return gameplay && transport.available() ? new TouchSurfaceBridge(transport) : null;
    }

    // Installed only when gameplay touch is compiled in. Runtime Disabled delegates to SDL.
    static TouchSurfaceBridge session() { return new TouchSurfaceBridge(NATIVE); }

    private final Transport transport;
    private final int[] ids = new int[MAX_CONTACTS];
    private final float[] x = new float[MAX_CONTACTS], y = new float[MAX_CONTACTS];
    private long token, validFrom, downTime;
    private int width, height, device;
    private boolean tracking;

    private TouchSurfaceBridge(Transport transport) {
        this.transport = transport;
    }

    void interrupt() {
        if (token != 0) transport.abort(token);
        token = 0;
        tracking = false;
        validFrom = SystemClock.uptimeMillis();
    }

    static int wireAction(MotionEvent event, int sdk) {
        int action = event.getActionMasked();
        if ((action == MotionEvent.ACTION_UP || action == MotionEvent.ACTION_POINTER_UP) &&
                sdk >= 33 &&
                (event.getFlags() & MotionEvent.FLAG_CANCELED) != 0) return ABORT_POINTER;
        return action;
    }

    // Called only for events dispatched to the SDL surface. False delegates to SDL.
    boolean handle(MotionEvent event, int w, int h, boolean ready) {
        int action = event.getActionMasked();
        int source = event.getSource();
        // A parent view can synthesize cancellation without the original device or pointers.
        if (action == MotionEvent.ACTION_CANCEL && tracking &&
                (source == InputDevice.SOURCE_TOUCHSCREEN || source == InputDevice.SOURCE_UNKNOWN)) {
            interrupt();
            return true;
        }
        // Exact match excludes desktop mice reporting both mouse and touchscreen.
        if (source != InputDevice.SOURCE_TOUCHSCREEN) return false;
        int count = event.getPointerCount();
        for (int i = 0; i < count; ++i) {
            if (event.getToolType(i) != MotionEvent.TOOL_TYPE_FINGER) {
                if (tracking) interrupt();
                return false;
            }
        }

        // Consume orphan moves and ups too. SDL can turn orphan motion into a new press.
        if (!ready || w <= 0 || h <= 0 || count < 1 || count > MAX_CONTACTS ||
                (token != 0 && (width != w || height != h))) {
            interrupt();
            return true;
        }
        if (action == MotionEvent.ACTION_DOWN) {
            if (tracking || count != 1) {
                interrupt();
                return true;
            }
            if (event.getDownTime() < validFrom) return true;
            // Recheck native admission even if a prior stream completed normally.
            // The game thread can invalidate an epoch independently of Android.
            width = w;
            height = h;
            token = transport.open(w, h, SystemClock.uptimeMillis());
            if (token == 0) return true;
            tracking = true;
            device = event.getDeviceId();
            downTime = event.getDownTime();
        } else if (!tracking) {
            return true;
        }
        if (device != event.getDeviceId() || downTime != event.getDownTime() ||
                (action != MotionEvent.ACTION_DOWN && action != MotionEvent.ACTION_POINTER_DOWN &&
                 action != MotionEvent.ACTION_MOVE && action != MotionEvent.ACTION_POINTER_UP &&
                 action != MotionEvent.ACTION_UP)) {
            interrupt();
            return true;
        }

        int index = event.getActionIndex();
        if (action != MotionEvent.ACTION_MOVE && index >= count) {
            interrupt();
            return true;
        }
        for (int i = 0; i < count; ++i) ids[i] = event.getPointerId(i);
        int changed = action == MotionEvent.ACTION_MOVE ? -1 : ids[index];
        int history = event.getHistorySize();
        // Preserve batched movement across dead-zone and action-drift boundaries.
        for (int sample = 0; sample <= history; ++sample) {
            boolean current = sample == history;
            for (int i = 0; i < count; ++i) {
                x[i] = current ? event.getX(i) : event.getHistoricalX(i, sample);
                y[i] = current ? event.getY(i) : event.getHistoricalY(i, sample);
            }
            long time = current ? event.getEventTime() : event.getHistoricalEventTime(sample);
            int kind = current ? wireAction(event, Build.VERSION.SDK_INT) : MotionEvent.ACTION_MOVE;
            if (!transport.send(token, device, kind, current ? changed : -1, time, count, ids, x, y)) {
                interrupt();
                return true;
            }
        }
        if (action == MotionEvent.ACTION_UP) tracking = false;
        return true;
    }
}
