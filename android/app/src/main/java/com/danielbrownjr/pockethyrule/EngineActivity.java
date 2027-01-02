package com.danielbrownjr.pockethyrule;

import android.app.Activity;
import android.content.Context;
import android.content.Intent;
import android.content.res.Configuration;
import android.graphics.Typeface;
import android.os.Build;
import android.os.Bundle;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.SurfaceHolder;
import android.view.View;
import android.view.ViewTreeObserver;
import android.widget.Button;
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
import org.libsdl.app.SDLSurface;

public final class EngineActivity extends SDLActivity implements SurfaceHolder.Callback {
    static final String GRAPHICS_CHECK = "graphicsCheck";
    static final String MUTE = "mute";
    static final String ADVENTURE = "adventure";
    static final int LAB_REJECTED = RESULT_FIRST_USER;
    private String[] arguments;

    private boolean graphicsCheck;
    private TextView diagnostic;
    private AppStorage storage;
    private ScheduledExecutorService monitor;
    private GameMenu returnDialog;
    private TouchSurfaceBridge touch;
    private TouchRuntime controls;
    private SettingsNavigation navigation;
    private final ViewTreeObserver.OnGlobalLayoutListener layout = () -> {
        if (controls != null) {
            if (navigation != null && navigation.active()) navigation.layout();
            else controls.layout();
            if (returnDialog != null) returnDialog.resize();
        }
    };
    private boolean resumed;
    private GameDiagnostics gameplay;
    private OnBackInvokedCallback backCallback;
    private final ThumbButtons thumbs = new ThumbButtons();
    private static native void requestGameSettings();
    private static native void interruptQuickDraw();

    @Override
    protected void onCreate(Bundle savedState) {
        // Freeze the selection for this SDL thread. Never restore a QA launch
        // from a task left in Recents after the engine process died.
        arguments = argumentsFor(getIntent(), savedState != null);
        graphicsCheck = arguments != null && arguments.length == 1 && "--graphics-check".equals(arguments[0]);
        super.onCreate(savedState);
        if (arguments == null) {
            setResult(LAB_REJECTED);
            finish();
            return;
        }
        if (mBrokenLibraries) return; // SDL presents its startup error.
        mSurface.getHolder().addCallback(this);
        if (graphicsCheck) addDiagnostics();
        else {
            gameplay = new GameDiagnostics(this);
            View badge = LabBank.named(getIntent().getStringExtra(ADVENTURE)) != null ? addLabBadge(this) : null;
            Button menu = TouchBounds.menu(this, this::requestReturn);
            if (touch != null) navigation = new SettingsNavigation(this, mSurface, menu, SettingsNavigation.NATIVE);
            controls = new TouchRuntime(this, mSurface, menu, touch,
                    menu, badge, gameplay.panel(), gameplay.timestamp);
            mSurface.getViewTreeObserver().addOnGlobalLayoutListener(layout);
            menu.setOnApplyWindowInsetsListener((view, insets) -> {
                view.post(layout::onGlobalLayout);
                return insets;
            });
        }
        if (Build.VERSION.SDK_INT >= 33) {
            backCallback = this::requestReturn;
            getOnBackInvokedDispatcher().registerOnBackInvokedCallback(
                    OnBackInvokedDispatcher.PRIORITY_DEFAULT, backCallback);
        }
        // SDL queues its initial window style during onCreate.
        mSurface.post(this::enterImmersive);
    }

    @Override
    protected SDLSurface createSDLSurface(Context context) {
        touch = arguments != null && !graphicsCheck && TouchRuntime.permitted()
                ? TouchSurfaceBridge.session() : null;
        if (touch == null) return super.createSDLSurface(context);
        // SDL registers the surface itself as listener, including on every resume.
        // Preserve the original listener and intercept cancellation before SDL maps it to up.
        return new SDLSurface(context) {
            @Override public boolean onTouch(View view, MotionEvent event) {
                if (!TouchSurfaceBridge.NATIVE.available()) {
                    touch.interrupt();
                    return super.onTouch(view, event);
                }
                boolean ready = resumed && hasWindowFocus() && mIsSurfaceReady && returnDialog == null
                        && (navigation == null || !navigation.active());
                boolean handled = touch.handle(event, getWidth(), getHeight(), ready);
                int action = event.getActionMasked();
                if (handled && ready && controls != null && (action == MotionEvent.ACTION_DOWN ||
                        action == MotionEvent.ACTION_POINTER_DOWN || action == MotionEvent.ACTION_MOVE ||
                        action == MotionEvent.ACTION_UP || action == MotionEvent.ACTION_POINTER_UP))
                    controls.checkFeedback();
                return handled || super.onTouch(view, event);
            }

            @Override public void surfaceChanged(SurfaceHolder holder, int format, int width, int height) {
                if (navigation != null) navigation.suspend();
                touch.interrupt();
                super.surfaceChanged(holder, format, width, height);
            }

            @Override public void surfaceDestroyed(SurfaceHolder holder) {
                if (navigation != null) navigation.suspend();
                touch.interrupt();
                super.surfaceDestroyed(holder);
            }
        };
    }

    @Override
    public void onConfigurationChanged(Configuration configuration) {
        if (navigation != null) navigation.suspend();
        if (touch != null) touch.interrupt();
        super.onConfigurationChanged(configuration);
        if (controls != null) {
            controls.suspend();
            mSurface.post(this::refreshControls);
        }
    }

    @Override
    protected String[] getLibraries() {
        return new String[]{"SDL2", "pocket_hyrule"};
    }

    @Override
    protected String[] getArguments() {
        return arguments == null ? new String[]{"--invalid-session"} : arguments.clone();
    }

    static String[] argumentsFor(Intent intent, boolean restoring) {
        String id = intent.getStringExtra(ADVENTURE);
        boolean muted = intent.getBooleanExtra(MUTE, false);
        if ("vanilla".equals(id)) {
            if (intent.getBooleanExtra(GRAPHICS_CHECK, false)) return new String[]{"--graphics-check"};
            return muted ? new String[]{"--mute"} : new String[0];
        }
        LabBank bank = LabBank.named(id);
        if (restoring || bank == null || intent.getBooleanExtra(GRAPHICS_CHECK, false)) return null;
        String action = "--" + bank.id;
        return muted ? new String[]{"--mute", action} : new String[]{action};
    }

    static View addLabBadge(Activity activity) {
        TextView badge = new TextView(activity);
        int unit = Math.round(4 * activity.getResources().getDisplayMetrics().density);
        badge.setText("QA MODE");
        badge.setTextSize(12);
        badge.setTypeface(Typeface.DEFAULT_BOLD);
        badge.setTextColor(0xffffdf90);
        badge.setBackgroundColor(0xdd072f2c);
        badge.setPadding(unit * 2, unit, unit * 2, unit);
        FrameLayout.LayoutParams params = new FrameLayout.LayoutParams(-2, -2, Gravity.BOTTOM | Gravity.START);
        params.setMargins(3 * unit, 0, 0, 3 * unit);
        activity.addContentView(badge, params);
        return badge;
    }

    // Called by the game thread only when the native settings context changes.
    private void onSettingsNavigation(long token) {
        runOnUiThread(() -> {
            if (navigation == null || isFinishing() || isDestroyed()) return;
            if (token != 0 && (!resumed || !hasWindowFocus() || returnDialog != null)) {
                navigation.suspend();
                return;
            }
            boolean active = navigation.active();
            if (!active && token != 0) controls.suspend();
            navigation.present(token);
            if (active && token == 0) refreshControls();
        });
    }

    private void refreshControls() {
        if (navigation != null && navigation.active()) return;
        if (controls != null && resumed && hasWindowFocus() && returnDialog == null &&
                !isFinishing() && !isDestroyed()) controls.resume();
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
        refreshControls();
        enterImmersive();
    }
    @Override public void surfaceDestroyed(SurfaceHolder holder) {
                if (navigation != null) navigation.suspend();
        thumbs.clear();
        if (navigation != null) navigation.suspend();
        if (controls != null) controls.suspend();
        if (gameplay != null) gameplay.boundary("surface_destroyed");
    }

    @Override
    public void onWindowFocusChanged(boolean hasFocus) {
        if (navigation != null) navigation.suspend();
        if (touch != null) touch.interrupt();
        super.onWindowFocusChanged(hasFocus);
        if (gameplay != null) gameplay.boundary(hasFocus ? "window_focus_gained" : "window_focus_lost");
        if (hasFocus) refreshControls();
        else if (controls != null) controls.suspend();
        if (hasFocus) enterImmersive();
        else thumbs.clear();
    }

    @Override
    protected void onResume() {
        super.onResume();
        resumed = true;
        refreshControls();
        if (navigation != null) navigation.suspend();
        if (touch != null) touch.interrupt();
        if (gameplay != null) gameplay.resume();
        enterImmersive();
        if (diagnostic != null && monitor == null) {
            monitor = Executors.newSingleThreadScheduledExecutor();
            monitor.scheduleWithFixedDelay(this::refreshDiagnostic, 1, 1, TimeUnit.SECONDS);
        }
    }

    @Override
    protected void onPause() {
        resumed = false;
        if (controls != null) controls.suspend();
        if (navigation != null) navigation.suspend();
        if (touch != null) touch.interrupt();
        if (gameplay != null) gameplay.pause();
        thumbs.clear();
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
        if (!graphicsCheck && thumbs.handle(event, super::dispatchKeyEvent, this::requestReturn))
            return true;
        return super.dispatchKeyEvent(event);
    }

    private void requestReturn() {
        if (isFinishing() || isDestroyed() || returnDialog != null) return;
        if (graphicsCheck || mBrokenLibraries) {
            finish();
            return;
        }
        // A release may reach SDL before the dialog takes window focus.
        if (navigation != null) navigation.suspend();
        if (touch != null) touch.interrupt();
        if (controls != null) controls.suspend();
        interruptQuickDraw();
        // A separate dialog window takes focus, so SDL suspends gameplay and audio.
        thumbs.clear();
        returnDialog = new GameMenu(this, gameplay, EngineActivity::requestGameSettings, () -> {
            returnDialog = null;
            enterImmersive();
            refreshControls();
        }, () -> controls.measure());
        returnDialog.show();
    }

    @Override
    protected void onDestroy() {
        if (navigation != null) navigation.suspend();
        if (touch != null) touch.interrupt();
        if (controls != null) {
            mSurface.getViewTreeObserver().removeOnGlobalLayoutListener(layout);
            controls.close();
            controls = null;
            navigation = null;
        }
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
