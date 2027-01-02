package com.danielbrownjr.pockethyrule;

import android.app.Activity;
import android.app.AlertDialog;
import android.graphics.drawable.GradientDrawable;
import android.view.KeyEvent;
import android.view.View;
import android.view.MotionEvent;
import android.widget.Button;
import android.widget.FrameLayout;
import android.os.Build;
import android.window.OnBackInvokedDispatcher;
import java.util.function.Supplier;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

/** Keep a single dialog window throughout navigation so SDL stays unfocused. */
final class GameMenu {
    private final Activity activity;
    private final GameDiagnostics diagnostics;
    private final AlertDialog dialog;
    private final TextView message;
    private enum Action { RESUME, DIAGNOSTICS, SAVES, RETURN, TOUCH, OVERLAY, RECORD, DETAIL, BACK }
    private static final Action[] MAIN = {Action.RESUME, Action.DIAGNOSTICS, Action.SAVES, Action.RETURN};
    private static final Action[] OPTIONS = {Action.OVERLAY, Action.RECORD, Action.DETAIL, Action.BACK};
    private final Button[] buttons = new Button[MAIN.length];
    private final Button touch;
    private final FrameLayout body, page;
    private final ScrollView viewport;
    private final Supplier<TouchGeometry.Area> area;
    private TouchSettings editor;
    private final Runnable openSettings;
    private boolean options;

    GameMenu(Activity activity, GameDiagnostics diagnostics, Runnable openSettings, Runnable onDismiss) {
        this(activity, diagnostics, openSettings, onDismiss, () -> TouchBounds.launcher(activity));
    }

    GameMenu(Activity activity, GameDiagnostics diagnostics, Runnable openSettings, Runnable onDismiss,
            Supplier<TouchGeometry.Area> area) {
        this.area = area;
        this.openSettings = openSettings;
        this.activity = activity;
        this.diagnostics = diagnostics;
        body = new FrameLayout(activity);
        page = new FrameLayout(activity);
        viewport = new ScrollView(activity);
        LinearLayout items = new LinearLayout(activity);
        items.setOrientation(LinearLayout.VERTICAL);
        int pad = dp(12);
        items.setPadding(pad, pad / 2, pad, pad);
        items.setBackgroundColor(activity.getColor(R.color.hyrule_background));
        message = new TextView(activity);
        message.setTextSize(14);
        message.setTextColor(activity.getColor(R.color.hyrule_text));
        message.setPadding(pad, pad / 2, pad, pad / 2);
        items.addView(message, -1, -2);
        touch = button();
        touch.setText("Touch controls");
        touch.setOnClickListener(v -> select(Action.TOUCH));
        for (int i = 0; i < buttons.length; ++i) {
            Button button = buttons[i] = button();
            int index = i;
            button.setOnClickListener(view -> select(actions()[index]));
            LinearLayout.LayoutParams params = new LinearLayout.LayoutParams(-1, -2);
            params.topMargin = pad / 3;
            if (MAIN[i] == Action.SAVES) {
                LinearLayout row = new LinearLayout(activity);
                row.addView(button, new LinearLayout.LayoutParams(0, -1, 1));
                LinearLayout.LayoutParams other = new LinearLayout.LayoutParams(0, -1, 1);
                other.setMarginStart(pad / 3);
                row.addView(touch, other);
                items.addView(row, params);
            } else {
                items.addView(button, params);
            }
        }
        viewport.addView(items);
        body.addView(viewport, -1, -2);
        body.addView(page, -1, -1);
        page.setVisibility(View.GONE);
        dialog = new AlertDialog.Builder(activity).setView(body).create();
        dialog.setOnDismissListener(ignored -> {
            if (editor != null) editor.close();
            diagnostics.onStatus(null);
            onDismiss.run();
        });
        dialog.setOnKeyListener((ignored, key, event) -> handle(key, event));
    }

    private Action[] actions() { return options ? OPTIONS : MAIN; }

    private Button button() {
        Button b = new Button(activity);
        b.setAllCaps(false);
        b.setFocusableInTouchMode(true);
        b.setMinimumHeight(dp(48));
        b.setOnTouchListener((v, e) -> {
            if (e.getActionMasked() == MotionEvent.ACTION_DOWN) v.requestFocus();
            return false;
        });
        b.setTextColor(activity.getColor(R.color.hyrule_text));
        b.setOnFocusChangeListener((v, focused) -> v.setBackground(tile(focused)));
        b.setBackground(tile(false));
        return b;
    }

    private int dp(int size) {
        return Math.round(size * activity.getResources().getDisplayMetrics().density);
    }

    private GradientDrawable tile(boolean focused) {
        GradientDrawable tile = new GradientDrawable();
        tile.setColor(activity.getColor(focused ? R.color.hyrule_selected : R.color.hyrule_tile));
        if (focused) tile.setStroke(dp(2), activity.getColor(R.color.hyrule_focus));
        tile.setCornerRadius(dp(8));
        return tile;
    }

    void show() {
        diagnostics.event("menu_open");
        diagnostics.onStatus(this::render);
        render();
        dialog.show();
        if (Build.VERSION.SDK_INT >= 33)
            dialog.getOnBackInvokedDispatcher().registerOnBackInvokedCallback(
                    OnBackInvokedDispatcher.PRIORITY_DEFAULT, this::back);
        buttons[0].requestFocus();
    }

    void dismiss() { dialog.dismiss(); }

    private void render() {
        touch.setVisibility(options ? View.GONE : View.VISIBLE);
        if (options) {
            message.setText("Diagnostics  ·  " + diagnostics.status() + "\nRecordings stay on this device.");
            buttons[0].setText("Overlay  ·  " + diagnostics.mode().label);
            buttons[1].setText(diagnostics.recording() ? "Stop recording" : "Start recording");
            buttons[2].setText("Full detail  ·  " + diagnostics.detail().label);
            buttons[3].setText("Back");
        } else {
            message.setText("Leaving will lose unsaved progress. Resume to save in the game first.");
            buttons[0].setText("Resume");
            buttons[1].setText("Diagnostics");
            buttons[2].setText("Game settings & saves");
            buttons[3].setText("Return to launcher");
        }
    }

    void resize() {
        if (editor != null) editor.resize(area.get());
    }

    private void edit() {
        dialog.setCanceledOnTouchOutside(false);
        viewport.setVisibility(View.GONE);
        page.setVisibility(View.VISIBLE);
        dialog.getWindow().setLayout(-1, -1);
        editor = new TouchSettings(activity, page, area.get(), null, () -> {
            editor.close();
            editor = null;
            page.removeAllViews();
            page.setVisibility(View.GONE);
            viewport.setVisibility(View.VISIBLE);
            dialog.getWindow().setLayout(-2, -2);
            dialog.setCanceledOnTouchOutside(true);
            touch.requestFocus();
        });
    }

    private void back() {
        if (editor != null) editor.back();
        else if (options) select(Action.BACK);
        else dismiss();
    }

    private void select(Action action) {
        if (editor != null) return;
        switch (action) {
            case TOUCH -> edit();
            case DIAGNOSTICS, BACK -> {
                options = action == Action.DIAGNOSTICS;
                render();
                buttons[options ? 0 : 1].requestFocus();
            }
            case OVERLAY -> { diagnostics.cycleOverlay(); render(); }
            case RECORD -> { diagnostics.toggleRecording(); render(); }
            case DETAIL -> { diagnostics.toggleDetail(); render(); }
            case SAVES -> { openSettings.run(); dismiss(); }
            case RETURN -> {
                diagnostics.event("return_selected");
                activity.finish();
                dismiss();
            }
            case RESUME -> dismiss();
        }
    }

    private boolean handle(int key, KeyEvent event) {
        if (editor != null) return editor.key(key, event);
        int focused = 0;
        for (int i = 0; i < buttons.length; ++i)
            if (buttons[i].hasFocus() || (touch.hasFocus() && actions()[i] == Action.SAVES)) focused = i;
        if (actions()[focused] == Action.SAVES &&
                (key == KeyEvent.KEYCODE_DPAD_LEFT || key == KeyEvent.KEYCODE_DPAD_RIGHT)) {
            if (event.getAction() == KeyEvent.ACTION_DOWN && event.getRepeatCount() == 0)
                (touch.hasFocus() ? buttons[focused] : touch).requestFocus();
            return true;
        }
        switch (key) {
            case KeyEvent.KEYCODE_DPAD_UP:
            case KeyEvent.KEYCODE_DPAD_DOWN:
                if (event.getAction() == KeyEvent.ACTION_DOWN) {
                    int direction = key == KeyEvent.KEYCODE_DPAD_UP ? -1 : 1;
                    int count = buttons.length;
                    buttons[(focused + direction + count) % count].requestFocus();
                }
                return true;
            case KeyEvent.KEYCODE_BUTTON_A:
            case KeyEvent.KEYCODE_DPAD_CENTER:
            case KeyEvent.KEYCODE_ENTER:
                if (event.getAction() == KeyEvent.ACTION_UP && !event.isCanceled())
                    (touch.hasFocus() ? touch : buttons[focused]).performClick();
                return true;
            case KeyEvent.KEYCODE_BUTTON_B:
            case KeyEvent.KEYCODE_BACK:
            case KeyEvent.KEYCODE_ESCAPE:
                if (event.getAction() == KeyEvent.ACTION_UP && !event.isCanceled()) {
                    back();
                }
                return true;
            default:
                return false;
        }
    }
}
