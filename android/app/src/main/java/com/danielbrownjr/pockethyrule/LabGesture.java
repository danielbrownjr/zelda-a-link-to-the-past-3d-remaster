package com.danielbrownjr.pockethyrule;

import android.hardware.input.InputManager;
import android.os.Handler;
import android.os.SystemClock;
import android.view.InputDevice;
import android.view.KeyEvent;
import android.view.MotionEvent;

/** Bound to the foreground launcher's home page only. Never intercept gameplay. */
final class LabGesture implements InputManager.InputDeviceListener {
    private static final int LEFT = 1, RIGHT = 2, START = 4;
    private final Handler handler;
    private final Runnable open;
    private int device, keys, axes, taps;
    private long lastTap;
    private boolean armed;
    private final Runnable held = this::trigger;

    LabGesture(Handler handler, Runnable open) {
        this.handler = handler;
        this.open = open;
    }

    void reset() {
        handler.removeCallbacks(held);
        taps = keys = axes = 0;
        armed = false;
    }

    private void trigger() {
        reset();
        open.run();
    }

    void tap() {
        long now = SystemClock.uptimeMillis();
        if (now - lastTap > 1000) taps = 0;
        lastTap = now;
        if (++taps == 7) trigger();
    }

    private void update(int id, int digital, int analog) {
        if (device != id) reset();
        device = id;
        keys = digital;
        axes = analog;
        boolean complete = (keys | axes) == (LEFT | RIGHT | START);
        if (armed == complete) return;
        armed = complete;
        if (complete) handler.postDelayed(held, 3000);
        else handler.removeCallbacks(held);
    }

    void key(KeyEvent event) {
        int bit = switch (event.getKeyCode()) {
            case KeyEvent.KEYCODE_BUTTON_L2 -> LEFT;
            case KeyEvent.KEYCODE_BUTTON_R2 -> RIGHT;
            case KeyEvent.KEYCODE_BUTTON_START -> START;
            default -> 0;
        };
        if (bit == 0) return;
        int id = event.getDeviceId();
        boolean down = event.getAction() == KeyEvent.ACTION_DOWN && !event.isCanceled();
        if (down && event.getRepeatCount() > 0) return;
        int mask = id == device ? keys : 0;
        update(id, down ? mask | bit : mask & ~bit, id == device ? axes : 0);
    }

    void motion(MotionEvent event) {
        if (!event.isFromSource(InputDevice.SOURCE_JOYSTICK)) return;
        int id = event.getDeviceId();
        float left = Math.max(event.getAxisValue(MotionEvent.AXIS_LTRIGGER),
                event.getAxisValue(MotionEvent.AXIS_BRAKE));
        float right = Math.max(event.getAxisValue(MotionEvent.AXIS_RTRIGGER),
                event.getAxisValue(MotionEvent.AXIS_GAS));
        update(id, id == device ? keys : 0, (left >= .75f ? LEFT : 0) | (right >= .75f ? RIGHT : 0));
    }

    @Override public void onInputDeviceAdded(int id) {}
    @Override public void onInputDeviceChanged(int id) { if (id == device) reset(); }
    @Override public void onInputDeviceRemoved(int id) { if (id == device) reset(); }
}
