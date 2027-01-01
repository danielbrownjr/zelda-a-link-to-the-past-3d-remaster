package com.danielbrownjr.pockethyrule;

import android.app.Activity;
import android.app.AlertDialog;
import android.graphics.drawable.GradientDrawable;
import android.view.KeyEvent;
import android.view.View;
import android.view.MotionEvent;
import android.widget.Button;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.TextView;

/** Keep a single dialog window throughout navigation so SDL stays unfocused. */
final class GameMenu {
    private final Activity activity;
    private final GameDiagnostics diagnostics;
    private final AlertDialog dialog;
    private final TextView message;
    private final Button[] buttons = new Button[4];
    private final Runnable openSettings;
    private boolean options;

    GameMenu(Activity activity, GameDiagnostics diagnostics, Runnable openSettings, Runnable onDismiss) {
        this.openSettings = openSettings;
        this.activity = activity;
        this.diagnostics = diagnostics;
        ScrollView viewport = new ScrollView(activity);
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
        for (int i = 0; i < buttons.length; ++i) {
            Button button = buttons[i] = new Button(activity);
            button.setAllCaps(false);
            button.setFocusableInTouchMode(true);
            button.setOnTouchListener((view, event) -> {
                if (event.getActionMasked() == MotionEvent.ACTION_DOWN) view.requestFocus();
                return false;
            });
            button.setTextColor(activity.getColor(R.color.hyrule_text));
            button.setOnFocusChangeListener((view, focused) -> view.setBackground(tile(focused)));
            button.setBackground(tile(false));
            int index = i;
            button.setOnClickListener(view -> select(index));
            LinearLayout.LayoutParams params = new LinearLayout.LayoutParams(-1, -2);
            params.topMargin = pad / 3;
            items.addView(button, params);
        }
        viewport.addView(items);
        dialog = new AlertDialog.Builder(activity).setView(viewport).create();
        dialog.setOnDismissListener(ignored -> {
            diagnostics.onStatus(null);
            onDismiss.run();
        });
        dialog.setOnKeyListener((ignored, key, event) -> handle(key, event));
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
        buttons[0].requestFocus();
    }

    void dismiss() { dialog.dismiss(); }

    private void render() {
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

    private void select(int index) {
        if (options) {
            if (index == 0) diagnostics.cycleOverlay();
            else if (index == 1) diagnostics.toggleRecording();
            else if (index == 2) diagnostics.toggleDetail();
            else options = false;
            render();
            if (!options) buttons[1].requestFocus();
        } else if (index == 1) {
            options = true;
            render();
            buttons[0].requestFocus();
        } else {
            if (index == 2) openSettings.run();
            if (index == 3) {
                diagnostics.event("return_selected");
                activity.finish();
            }
            dismiss();
        }
    }

    private boolean handle(int key, KeyEvent event) {
        int focused = 0;
        for (int i = 0; i < buttons.length; ++i) if (buttons[i].hasFocus()) focused = i;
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
                    buttons[focused].performClick();
                return true;
            case KeyEvent.KEYCODE_BUTTON_B:
            case KeyEvent.KEYCODE_BACK:
            case KeyEvent.KEYCODE_ESCAPE:
                if (event.getAction() == KeyEvent.ACTION_UP && !event.isCanceled()) {
                    if (options) select(3);
                    else dismiss();
                }
                return true;
            default:
                return false;
        }
    }
}
