package com.danielbrownjr.pockethyrule;

import android.app.Activity;
import android.graphics.drawable.GradientDrawable;
import android.view.Gravity;
import android.view.MotionEvent;
import android.view.View;
import android.widget.Button;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.ScrollView;

/** Native settings only. No SDL events, physical bindings or gameplay touch targets. */
final class SettingsNavigation {
    interface Channel {
        boolean post(long token, int action);
        void cancel();
    }

    private static native boolean submit(long token, int action);
    private static native void interrupt();
    static final Channel NATIVE = new Channel() {
        public boolean post(long token, int action) { return submit(token, action); }
        public void cancel() { interrupt(); }
    };

    // kKeys_Controls offsets. Flags come from Hd2dSettings_Navigation, shifted above the action.
    private static final int CONFIRM = 6, BACK = 7, WAITING = 32, OVERWRITE = 64;
    private final Activity activity;
    private final View surface;
    private final Button menu;
    private final Channel channel;
    private final ScrollView rail;
    private final Button[] buttons = new Button[8];
    private long token;
    private boolean sent;

    SettingsNavigation(Activity activity, View surface, Button menu, Channel channel) {
        this.activity = activity;
        this.surface = surface;
        this.menu = menu;
        this.channel = channel;
        rail = new ScrollView(activity);
        rail.setBackgroundColor(activity.getColor(R.color.hyrule_background));
        rail.setVisibility(View.GONE);
        rail.setFocusable(false);
        rail.setMotionEventSplittingEnabled(false);
        LinearLayout stack = new LinearLayout(activity);
        stack.setOrientation(LinearLayout.VERTICAL);
        stack.setPadding(dp(3), dp(3), dp(3), dp(3));
        stack.setMotionEventSplittingEnabled(false);
        Button session = button("Menu");
        session.setContentDescription(menu.getContentDescription());
        session.setOnClickListener(v -> menu.performClick());
        stack.addView(session, -1, -2);
        row(stack, 0, "Up", "Down");
        row(stack, 2, "Left", "Right");
        row(stack, CONFIRM, "Confirm", "Back");
        rail.addView(stack);
        activity.addContentView(rail, new FrameLayout.LayoutParams(dp(170), -2, Gravity.LEFT | Gravity.TOP));
    }

    private int dp(int value) {
        return Math.round(value * activity.getResources().getDisplayMetrics().density);
    }

    private Button button(String label) {
        Button b = new Button(activity);
        b.setText(label);
        b.setAllCaps(false);
        b.setTextSize(14);
        b.setMinHeight(dp(48));
        b.setPadding(dp(2), dp(3), dp(2), dp(3));
        b.setFocusable(false); // SDL owns hardware keys. TalkBack uses performClick.
        b.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_YES);
        b.setTextColor(activity.getColor(R.color.hyrule_text));
        GradientDrawable tile = new GradientDrawable();
        tile.setColor(activity.getColor(R.color.hyrule_tile));
        tile.setCornerRadius(dp(6));
        tile.setStroke(Math.max(1, dp(1)), activity.getColor(R.color.hyrule_focus));
        b.setBackground(new android.graphics.drawable.InsetDrawable(tile, dp(2)));
        return b;
    }

    private void row(LinearLayout stack, int first, String a, String b) {
        LinearLayout row = new LinearLayout(activity);
        row.setMotionEventSplittingEnabled(false);
        for (int i = first; i <= first + 1; ++i) {
            int action = i;
            Button key = buttons[i] = button(i == first ? a : b);
            key.setOnClickListener(v -> {
                if (active() && !sent && v.isEnabled() && v.isShown()) sent = channel.post(token, action);
            });
            key.setOnTouchListener(this::contact);
            row.addView(key, new LinearLayout.LayoutParams(0, -1, 1));
        }
        stack.addView(row, -1, -2);
    }

    // Synchronous click only on the matching release. A new revision, scroll,
    // second pointer or platform cancellation disarms even a held confirm.
    private boolean contact(View v, MotionEvent event) {
        int action = event.getActionMasked();
        boolean inside = event.getX() >= 0 && event.getX() < v.getWidth()
                && event.getY() >= 0 && event.getY() < v.getHeight();
        if (action == MotionEvent.ACTION_DOWN) {
            v.setPressed(inside && v.isEnabled() && active() && !sent);
        } else if (action != MotionEvent.ACTION_MOVE || !inside) {
            boolean click = v.isPressed() && inside && action == MotionEvent.ACTION_UP
                    && (event.getFlags() & MotionEvent.FLAG_CANCELED) == 0;
            v.setPressed(false);
            if (click) v.performClick();
        }
        v.setAlpha(v.isPressed() ? .7f : 1f);
        return true;
    }

    boolean active() { return token != 0; }

    void suspend() {
        channel.cancel();
        present(0);
    }

    void present(long value) {
        if (value == token) return;
        token = value;
        sent = false;
        boolean waiting = (token & WAITING) != 0;
        for (Button b : buttons) {
            if (b == null) continue;
            b.setPressed(false);
            b.setAlpha(1);
            b.setVisibility(waiting && b != buttons[BACK] ? View.GONE : View.VISIBLE);
        }
        buttons[BACK].setText(waiting ? "Cancel" : "Back");
        buttons[CONFIRM].setText((token & OVERWRITE) != 0 ? "Overwrite" : "Confirm");
        menu.setVisibility(active() ? View.INVISIBLE : View.VISIBLE);
        rail.setVisibility(active() ? View.VISIBLE : View.GONE);
        if (active()) layout();
        else {
            surface.setScaleX(1);
            surface.setScaleY(1);
            surface.setTranslationX(0);
            surface.setTranslationY(0);
        }
    }

    // Refit the whole SDL picture beside the rail at the Android compositor.
    // No resize of the EGL drawable, input layout or save preview.
    void layout() {
        if (!active()) return;
        TouchGeometry.Area area = TouchBounds.measure((View)rail.getParent());
        if (area.width <= 0 || area.height <= 0) return;
        FrameLayout.LayoutParams p = (FrameLayout.LayoutParams)rail.getLayoutParams();
        int left = area.left + dp(4), top = area.top + dp(4), bottom = area.bottom + dp(4);
        if (p.leftMargin != left || p.topMargin != top || p.bottomMargin != bottom) {
            p.setMargins(left, top, 0, bottom);
            rail.setLayoutParams(p);
        }
        int start = left + p.width + dp(4);
        float scale = Math.min((area.width - start - area.right) / (float)area.width,
                (area.height - area.top - area.bottom) / (float)area.height);
        if (scale <= 0) return;
        surface.setScaleX(scale);
        surface.setScaleY(scale);
        surface.setTranslationX((start - area.right) / 2f);
        surface.setTranslationY((area.top - area.bottom) / 2f);
    }
}
