package com.danielbrownjr.pockethyrule;

import android.app.Activity;
import android.content.Intent;
import android.content.SharedPreferences;
import android.content.res.ColorStateList;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.StateListDrawable;
import android.os.Bundle;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.View;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;
import java.util.ArrayList;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

public final class LauncherActivity extends Activity {
    private enum Screen { HOME, SETTINGS }

    private static final int PLAY = View.generateViewId();
    private static final int RECHECK = View.generateViewId();
    private static final int SETTINGS = View.generateViewId();
    private static final int AUDIO = View.generateViewId();
    private static final int GRAPHICS = View.generateViewId();
    private static final int BACK = View.generateViewId();
    private static final String MUTE = "mute";

    private final ExecutorService checks = Executors.newSingleThreadExecutor();
    private final ArrayList<Button> actions = new ArrayList<>();
    private Screen screen = Screen.HOME;
    private AppStorage.AssetStatus assetStatus = AppStorage.AssetStatus.CHECKING;
    private AppStorage storage;
    private SharedPreferences settings;
    private boolean checking;
    private LinearLayout content;

    @Override
    protected void onCreate(Bundle savedState) {
        super.onCreate(savedState);
        storage = new AppStorage(this);
        settings = getSharedPreferences("launcher", MODE_PRIVATE);
        screen = savedState != null && savedState.getBoolean("settings") ? Screen.SETTINGS : Screen.HOME;

        ScrollView viewport = new ScrollView(this);
        viewport.setBackgroundColor(getColor(R.color.hyrule_background));
        viewport.setFillViewport(true);
        viewport.setClipToPadding(false);
        content = new LinearLayout(this);
        content.setOrientation(LinearLayout.VERTICAL);
        content.setGravity(Gravity.CENTER_VERTICAL);
        content.setPadding(dp(32), dp(18), dp(32), dp(18));
        viewport.addView(content, new ScrollView.LayoutParams(-1, -2));
        setContentView(viewport);
        render();
    }

    @Override
    protected void onResume() {
        super.onResume();
        render();
        checkAssets();
    }

    @Override
    protected void onSaveInstanceState(Bundle state) {
        state.putBoolean("settings", screen == Screen.SETTINGS);
        super.onSaveInstanceState(state);
    }

    @Override
    protected void onDestroy() {
        checks.shutdownNow();
        super.onDestroy();
    }

    private void checkAssets() {
        if (checking) return;
        checking = true;
        checks.execute(() -> {
            AppStorage.AssetStatus status = storage.validate();
            runOnUiThread(() -> {
                if (isDestroyed()) return;
                checking = false;
                assetStatus = status;
                render();
            });
        });
    }

    private void render() {
        final View previous = getCurrentFocus();
        final int focusId = previous != null ? previous.getId() : View.NO_ID;
        actions.clear();
        content.removeAllViews();

        if (screen == Screen.HOME) {
            addText("Pocket Hyrule", 34, true);
            addText("Version " + BuildConfig.VERSION_NAME, 14, false);
            addText(assetMessage(), 17, false);
            boolean ready = assetStatus == AppStorage.AssetStatus.READY;
            addAction(PLAY, storage.hasSave() && ready ? "Continue" : "Play", ready,
                    () -> startEngine(false));
            if (!ready) addAction(RECHECK, "Check assets again", true, this::checkAssets);
            addAction(SETTINGS, "Settings", true, () -> show(Screen.SETTINGS, AUDIO));
        } else {
            addText("Settings", 31, true);
            addAction(AUDIO, muted() ? "Game audio off" : "Game audio on", true, () -> {
                settings.edit().putBoolean(MUTE, !muted()).apply();
                render();
            });
            addAction(GRAPHICS, "Run graphics check", true, () -> startEngine(true));
            addAction(BACK, "Back", true, () -> show(Screen.HOME, SETTINGS));
            addText("Last native session", 16, true);
            addText(storage.lastSession(), 14, false);
        }

        for (int i = 0; i < actions.size(); ++i) {
            Button current = actions.get(i);
            current.setNextFocusUpId(actions.get((i + actions.size() - 1) % actions.size()).getId());
            current.setNextFocusDownId(actions.get((i + 1) % actions.size()).getId());
        }
        focus(focusId);
    }

    private String assetMessage() {
        return switch (assetStatus) {
            case CHECKING -> "Checking for game data…";
            case MISSING -> "First-run setup. Game data is missing. This build can run the graphics check in Settings.";
            case INVALID -> "The game data is unreadable or incompatible. Replace it with a validated data file, then check again.";
            case READY -> "Game data is ready.";
            case UNAVAILABLE -> "The native validator could not start. Check the app installation and try again.";
        };
    }

    private void show(Screen destination, int focusId) {
        screen = destination;
        render();
        focus(focusId);
    }

    private void focus(int id) {
        View candidate = content.findViewById(id);
        if (candidate != null && candidate.isEnabled()) {
            candidate.requestFocus();
        } else if (!actions.isEmpty()) {
            actions.get(0).requestFocus();
        }
    }

    private boolean muted() {
        return settings.getBoolean(MUTE, false);
    }

    private void startEngine(boolean graphicsCheck) {
        Intent intent = new Intent(this, EngineActivity.class);
        intent.putExtra(EngineActivity.GRAPHICS_CHECK, graphicsCheck);
        intent.putExtra(EngineActivity.MUTE, muted());
        startActivity(intent);
    }

    @Override
    public boolean dispatchKeyEvent(KeyEvent event) {
        int key = event.getKeyCode();
        if (key == KeyEvent.KEYCODE_BUTTON_A || key == KeyEvent.KEYCODE_BUTTON_B ||
                key == KeyEvent.KEYCODE_ESCAPE) {
            if (event.getAction() == KeyEvent.ACTION_UP) {
                if (key == KeyEvent.KEYCODE_BUTTON_A) {
                    View focused = getCurrentFocus();
                    if (focused instanceof Button && focused.isEnabled()) focused.performClick();
                } else {
                    onBackPressed();
                }
            }
            return true;
        }
        return super.dispatchKeyEvent(event);
    }

    @Override
    public void onBackPressed() {
        if (screen == Screen.SETTINGS) show(Screen.HOME, SETTINGS);
        else super.onBackPressed();
    }

    private void addText(String text, int size, boolean heading) {
        TextView view = new TextView(this);
        view.setText(text);
        view.setTextSize(size);
        view.setTextColor(getColor(heading ? R.color.hyrule_text : R.color.hyrule_muted));
        if (heading) view.setTypeface(Typeface.DEFAULT, Typeface.BOLD);
        LinearLayout.LayoutParams layout = new LinearLayout.LayoutParams(-1, -2);
        layout.bottomMargin = dp(7);
        content.addView(view, layout);
    }

    private void addAction(int id, String label, boolean enabled, Runnable run) {
        Button button = new Button(this);
        button.setId(id);
        button.setText(label);
        button.setAllCaps(false);
        button.setTextSize(16);
        button.setEnabled(enabled);
        button.setFocusable(enabled);
        button.setFocusableInTouchMode(enabled);
        button.setGravity(Gravity.CENTER_VERTICAL | Gravity.START);
        button.setPadding(dp(16), 0, dp(16), 0);
        button.setMinimumHeight(dp(52));
        button.setBackground(actionBackground());
        button.setTextColor(new ColorStateList(
                new int[][]{{-android.R.attr.state_enabled}, {}},
                new int[]{getColor(R.color.hyrule_muted), getColor(R.color.hyrule_text)}));
        button.setOnClickListener(view -> run.run());
        if (enabled) actions.add(button);
        LinearLayout.LayoutParams layout = new LinearLayout.LayoutParams(-1, -2);
        layout.bottomMargin = dp(6);
        content.addView(button, layout);
    }

    private StateListDrawable actionBackground() {
        StateListDrawable states = new StateListDrawable();
        states.addState(new int[]{-android.R.attr.state_enabled}, tile(R.color.hyrule_background, 0));
        states.addState(new int[]{android.R.attr.state_pressed}, tile(R.color.hyrule_selected, R.color.hyrule_focus));
        states.addState(new int[]{android.R.attr.state_focused}, tile(R.color.hyrule_selected, R.color.hyrule_focus));
        states.addState(new int[]{}, tile(R.color.hyrule_tile, 0));
        return states;
    }

    private GradientDrawable tile(int color, int border) {
        GradientDrawable tile = new GradientDrawable();
        tile.setCornerRadius(dp(9));
        tile.setColor(getColor(color));
        if (border != 0) tile.setStroke(dp(2), getColor(border));
        return tile;
    }

    private int dp(int value) {
        return Math.round(value * getResources().getDisplayMetrics().density);
    }
}
