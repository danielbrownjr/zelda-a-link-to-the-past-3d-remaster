package com.danielbrownjr.pockethyrule;

import android.graphics.Typeface;
import android.os.Build;
import android.os.Bundle;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.SurfaceHolder;
import android.view.View;
import android.view.WindowInsets;
import android.view.WindowInsetsController;
import android.widget.FrameLayout;
import android.widget.TextView;
import android.window.OnBackInvokedCallback;
import android.window.OnBackInvokedDispatcher;
import java.util.concurrent.Executors;
import java.util.concurrent.ScheduledExecutorService;
import java.util.concurrent.TimeUnit;
import org.libsdl.app.SDLActivity;
import org.libsdl.app.SDLControllerManager;

public final class EngineActivity extends SDLActivity implements SurfaceHolder.Callback {
    static final String GRAPHICS_CHECK = "graphicsCheck";
    static final String MUTE = "mute";

    private boolean graphicsCheck;
    private TextView diagnostic;
    private AppStorage storage;
    private ScheduledExecutorService monitor;
    private GameMenu returnDialog;
    private GameDiagnostics gameplay;
    private OnBackInvokedCallback backCallback;
    private int thumbDevice, heldThumbs;

    @Override
    protected void onCreate(Bundle savedState) {
        graphicsCheck = getIntent().getBooleanExtra(GRAPHICS_CHECK, false);
        super.onCreate(savedState);
        if (mBrokenLibraries) return; // SDL presents its startup error.
        mSurface.getHolder().addCallback(this);
        if (graphicsCheck) addDiagnostics();
        else gameplay = new GameDiagnostics(this);
        if (Build.VERSION.SDK_INT >= 33) {
            backCallback = this::requestReturn;
            getOnBackInvokedDispatcher().registerOnBackInvokedCallback(
                    OnBackInvokedDispatcher.PRIORITY_DEFAULT, backCallback);
        }
        // SDL queues its initial window style during onCreate.
        mSurface.post(this::enterImmersive);
    }

    @Override
    protected String[] getLibraries() {
        return new String[]{"SDL2", "pocket_hyrule"};
    }

    @Override
    protected String[] getArguments() {
        if (graphicsCheck) return new String[]{"--graphics-check"};
        return getIntent().getBooleanExtra(MUTE, false) ? new String[]{"--mute"} : new String[0];
    }

    private void enterImmersive() {
        if (mBrokenLibraries || isFinishing() || isDestroyed() || returnDialog != null) return;
        if (Build.VERSION.SDK_INT >= 30) {
            WindowInsetsController bars = getWindow().getInsetsController();
            if (bars != null) {
                bars.setSystemBarsBehavior(WindowInsetsController.BEHAVIOR_SHOW_TRANSIENT_BARS_BY_SWIPE);
                bars.hide(WindowInsets.Type.systemBars());
            }
        } else {
            getWindow().getDecorView().setSystemUiVisibility(View.SYSTEM_UI_FLAG_LAYOUT_STABLE
                    | View.SYSTEM_UI_FLAG_LAYOUT_FULLSCREEN | View.SYSTEM_UI_FLAG_LAYOUT_HIDE_NAVIGATION
                    | View.SYSTEM_UI_FLAG_FULLSCREEN | View.SYSTEM_UI_FLAG_HIDE_NAVIGATION
                    | View.SYSTEM_UI_FLAG_IMMERSIVE_STICKY);
        }
    }

    // SDL retains ownership of the surface, native thread, context and focus events.
    @Override public void surfaceCreated(SurfaceHolder holder) {
        if (gameplay != null) gameplay.boundary("surface_created");
        enterImmersive();
    }
    @Override public void surfaceChanged(SurfaceHolder holder, int format, int width, int height) {
        if (gameplay != null) gameplay.boundary("surface_changed");
        enterImmersive();
    }
    @Override public void surfaceDestroyed(SurfaceHolder holder) {
        heldThumbs = 0;
        if (gameplay != null) gameplay.boundary("surface_destroyed");
    }

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        super.onWindowFocusChanged(hasFocus);
        if (gameplay != null) gameplay.boundary(hasFocus ? "window_focus_gained" : "window_focus_lost");
        if (hasFocus) enterImmersive();
        else heldThumbs = 0;
    }

    @Override
    protected void onResume() {
        super.onResume();
        if (gameplay != null) gameplay.resume();
        enterImmersive();
        if (diagnostic != null && monitor == null) {
            monitor = Executors.newSingleThreadScheduledExecutor();
            monitor.scheduleWithFixedDelay(this::refreshDiagnostic, 1, 1, TimeUnit.SECONDS);
        }
    }

    @Override
    protected void onPause() {
        if (gameplay != null) gameplay.pause();
        heldThumbs = 0;
        if (monitor != null) {
            monitor.shutdownNow();
            monitor = null;
        }
        super.onPause();
    }

    private TextView overlay(int gravity) {
        int pad = Math.round(12 * getResources().getDisplayMetrics().density);
        TextView label = new TextView(this);
        label.setPadding(pad, pad, pad, pad);
        label.setBackgroundColor(0xd0002422);
        label.setTextColor(0xfffff1d0);
        FrameLayout.LayoutParams params = new FrameLayout.LayoutParams(-2, -2, gravity);
        params.setMargins(pad, pad, pad, pad);
        addContentView(label, params);
        return label;
    }

    private void addDiagnostics() {
        storage = new AppStorage(this);
        diagnostic = overlay(Gravity.TOP | Gravity.START);
        diagnostic.setTypeface(Typeface.MONOSPACE);
        diagnostic.setTextSize(12);
        diagnostic.setMaxLines(4);
        diagnostic.setText("Checking graphics…");
        TextView exit = overlay(Gravity.BOTTOM | Gravity.END);
        exit.setTextSize(15);
        exit.setText("B / Back · Return to launcher");
        exit.setOnClickListener(view -> finish());
    }

    private void refreshDiagnostic() {
        String message = storage.graphicsResult();
        runOnUiThread(() -> {
            if (monitor != null && !isFinishing() && !isDestroyed() &&
                    !message.contentEquals(diagnostic.getText())) diagnostic.setText(message);
        });
    }

    @Override
    public void onBackPressed() {
        requestReturn();
    }

    @Override
    public boolean dispatchKeyEvent(KeyEvent event) {
        int key = event.getKeyCode();
        // Some controllers send KEYCODE_BACK for Select. Leave that mapping with SDL.
        if ((key == KeyEvent.KEYCODE_BACK && (graphicsCheck ||
                !SDLControllerManager.isDeviceSDLJoystick(event.getDeviceId()))) ||
                (graphicsCheck && (key == KeyEvent.KEYCODE_BUTTON_B || key == KeyEvent.KEYCODE_ESCAPE))) {
            if (event.getAction() == KeyEvent.ACTION_UP && !event.isCanceled()) requestReturn();
            return true;
        }
        boolean handled = super.dispatchKeyEvent(event);
        if (!graphicsCheck && (key == KeyEvent.KEYCODE_BUTTON_THUMBL || key == KeyEvent.KEYCODE_BUTTON_THUMBR)) {
            if (event.getDeviceId() != thumbDevice) {
                thumbDevice = event.getDeviceId();
                heldThumbs = 0;
            }
            int bit = key == KeyEvent.KEYCODE_BUTTON_THUMBL ? 1 : 2;
            if (event.getAction() == KeyEvent.ACTION_UP) heldThumbs &= ~bit;
            if (event.getAction() == KeyEvent.ACTION_DOWN && event.getRepeatCount() == 0) {
                heldThumbs |= bit;
                if (heldThumbs == 3) requestReturn();
            }
        }
        return handled;
    }

    private void requestReturn() {
        if (isFinishing() || isDestroyed() || returnDialog != null) return;
        if (graphicsCheck || mBrokenLibraries) {
            finish();
            return;
        }
        // A separate dialog window takes focus, so SDL suspends gameplay and audio.
        returnDialog = new GameMenu(this, gameplay, () -> {
            returnDialog = null;
            enterImmersive();
        });
        returnDialog.show();
    }

    @Override
    protected void onDestroy() {
        if (returnDialog != null) returnDialog.dismiss();
        if (Build.VERSION.SDK_INT >= 33 && backCallback != null)
            getOnBackInvokedDispatcher().unregisterOnBackInvokedCallback(backCallback);
        if (mSurface != null) mSurface.getHolder().removeCallback(this);
        // SDL joins its native thread here. The dedicated process owns the engine's
        // process-lifetime state and starts cleanly for a later session.
        super.onDestroy();
        if (gameplay != null) gameplay.close(isFinishing());
        if (isFinishing()) System.exit(0);
    }
}
