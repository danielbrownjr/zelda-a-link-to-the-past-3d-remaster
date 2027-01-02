package com.danielbrownjr.pockethyrule;

import android.app.Activity;
import android.os.SystemClock;
import android.os.Vibrator;
import android.provider.Settings;
import android.view.HapticFeedbackConstants;
import android.view.View;
import android.widget.Button;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

/** UI thread owns bounds and system feedback. Only SDL assigns contacts or issues actions. */
final class TouchRuntime {
    static native boolean permitted();
    private static native boolean takeTick();
    private static native void publish(int width, int height, float density, int mode, int theme,
            boolean analog, boolean hide, boolean haptics, boolean reduced, int opacity,
            int[] groups, float[] targets, boolean tapSelect, float[] wheel);

    private final Activity activity;
    private final View surface;
    private final Button menu;
    private final View[] peers;
    private final TouchStore store;
    private final TouchSurfaceBridge touch;
    private final ExecutorService reader = Executors.newSingleThreadExecutor();
    private final TickLimiter limiter = new TickLimiter();
    private int request;
    private long deadline;
    private TouchGeometry.Area area;
    private TouchConfig config;

    TouchRuntime(Activity activity, View surface, Button menu, TouchSurfaceBridge touch, View... peers) {
        this.activity = activity;
        this.surface = surface;
        this.menu = menu;
        this.peers = peers;
        this.touch = touch;
        store = new TouchStore(activity.getFilesDir());
    }

    TouchGeometry.Area measure() {
        TouchBounds.positionMenu(menu);
        return TouchBounds.measure(surface, peers);
    }

    void layout() {
        TouchGeometry.Area next = measure();
        if (TouchBounds.same(area, next)) return;
        area = next;
        if (touch != null) {
            cancel();
            send();
        }
    }

    void resume() {
        if (touch == null || reader.isShutdown()) return;
        suspend();
        int serial = request;
        reader.execute(() -> {
            TouchStore.Result saved = store.read();
            activity.runOnUiThread(() -> {
                if (request != serial || activity.isDestroyed()) return;
                config = saved.usable ? saved.config.copy() : null;
                area = measure();
                send();
            });
        });
    }

    private void send() {
        if (config == null || config.mode == TouchConfig.DISABLED || area == null) {
            off();
            return;
        }
        TouchGeometry geometry = TouchGeometry.solve(config, area);
        if (geometry.error != null) {
            // Keep the saved anchors intact. An invalid custom fit may use only a
            // validated preset with the same deliberate mode and handedness.
            TouchConfig fallback = config.copy();
            fallback.resetLayout();
            geometry = TouchGeometry.solve(fallback, area);
            if (geometry.error != null) {
                off();
                return;
            }
        }
        TouchConfig c = config;
        publish(area.width, area.height, area.density, c.mode, c.contrast ? 3 : c.theme, c.analog,
                c.autoHide, c.haptics, c.reducedMotion || c.contrast, c.contrast ? 100 : c.opacity,
                c.contrast ? new int[]{100, 100, 100, 100} : c.groupOpacity, geometry.targets,
                c.tapSelect, geometry.wheel);
    }

    private static void off() {
        publish(0, 0, 0, TouchConfig.DISABLED, 0, false, false, false, false, 100, null, null, false, null);
    }

    void suspend() {
        if (touch == null) return;
        ++request;
        cancel();
        config = null;
        off();
    }

    void close() {
        suspend();
        reader.shutdown();
    }

    private void cancel() {
        touch.interrupt();
        surface.removeCallbacks(feedback);
        deadline = 0;
    }

    // Only poll briefly after a possible press. The game thread publishes a
    // generation-tagged acknowledgement after sampling an accepted action.
    void checkFeedback() {
        if (config == null || !config.haptics || config.mode == TouchConfig.DISABLED) return;
        if (deadline == 0) surface.postOnAnimation(feedback);
        deadline = SystemClock.uptimeMillis() + 150;
    }

    static final class TickLimiter {
        private long last = -50;
        boolean allow(long now, boolean accepted, boolean enabled, boolean system, boolean hardware) {
            if (!accepted || !enabled || !system || !hardware || now - last < 50) return false;
            last = now;
            return true;
        }
    }

    private final Runnable feedback = new Runnable() {
        @Override public void run() {
            long now = SystemClock.uptimeMillis();
            if (now > deadline || config == null || !surface.hasWindowFocus()) {
                deadline = 0;
                return;
            }
            if (takeTick()) {
                Vibrator motor = activity.getSystemService(Vibrator.class);
                boolean system = Settings.System.getInt(activity.getContentResolver(),
                        Settings.System.HAPTIC_FEEDBACK_ENABLED, 0) != 0;
                if (limiter.allow(now, true, config.haptics && config.mode != TouchConfig.DISABLED,
                        system, motor != null && motor.hasVibrator())) {
                    surface.performHapticFeedback(HapticFeedbackConstants.VIRTUAL_KEY);
                }
            }
            surface.postOnAnimation(this);
        }
    };
}
