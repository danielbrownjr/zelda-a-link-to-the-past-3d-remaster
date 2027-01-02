package com.danielbrownjr.pockethyrule;

import android.content.Context;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.StateListDrawable;
import android.view.Gravity;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewGroup;
import android.widget.Button;
import android.widget.FrameLayout;
import android.widget.LinearLayout;
import android.widget.ScrollView;
import android.widget.SeekBar;
import android.widget.TextView;
import java.util.ArrayDeque;
import java.util.function.IntConsumer;

/** One paused surface for both launcher and session. Only Apply hands a copy to the host. */
final class TouchEditor extends LinearLayout implements TouchPreview.Drag {
    interface Listener {
        void apply(TouchConfig draft, boolean explicitRestore);
        void cancel();
    }

    private static final String[] TABS = {"Mode", "Style", "Layout", "Access"};
    private static final String[] TARGETS = {"Movement", "Select", "Start", "A", "B", "X", "Y", "L", "R", "Quick Draw"};
    private static final String[] GROUPS = {"Movement", "Start and Select", "Face buttons and QD", "Shoulders"};
    private static final String[] THEMES = {"Royal Relic", "Woodland Runecraft", "Moonlit Arcana", "Clear Ink"};
    private static final int LAYOUT = 2;
    private static final int NONE = 0, HIDE = 1, RESTORE = 2;
    private static final int WRAP = LayoutParams.WRAP_CONTENT, FILL = LayoutParams.MATCH_PARENT;
    private final Listener listener;
    private final boolean gameplay;
    private final String warning;
    private final ArrayDeque<TouchConfig> history = new ArrayDeque<>();
    private final int text, muted, gold, tile, selected;
    private final Button[] tabs = new Button[TABS.length];
    private final TouchPreview preview;
    private final ScrollView scroll;
    private final LinearLayout tools, stage;
    private FrameLayout expanded;
    private LayoutParams previewParams;
    private int previewIndex;
    private final TextView message, readout;
    private final Button apply, undo;
    private TouchConfig draft, origin;
    private TouchGeometry.Area area;
    private TouchGeometry geometry;
    private float[] starts;
    private int page, target, confirm;
    private boolean grouped, moving, saving, restored, artReady;
    private String issue;
    private final boolean stacked;

    TouchEditor(Context c, TouchConfig initial, TouchGeometry.Area area, String warning, Listener listener) {
        super(c);
        this.area = area;
        this.listener = listener;
        this.warning = warning;
        draft = initial.copy();
        text = c.getColor(R.color.hyrule_text);
        muted = c.getColor(R.color.hyrule_muted);
        tile = c.getColor(R.color.hyrule_tile);
        gold = c.getColor(R.color.hyrule_focus);
        selected = c.getColor(R.color.hyrule_selected);
        var screen = getResources().getConfiguration();
        stacked = screen.fontScale > 1.25f || screen.screenWidthDp < 540 ||
                screen.screenHeightDp < 296 || screen.screenWidthDp < screen.screenHeightDp;
        setOrientation(VERTICAL);
        setBackgroundColor(c.getColor(R.color.hyrule_background));
        setMotionEventSplittingEnabled(false);
        int gap = dp(8);
        setPadding(gap, gap, gap, gap);
        LinearLayout main = this;
        if (stacked) {
            ScrollView wrapper = new ScrollView(c);
            addView(wrapper, FILL, FILL);
            main = column();
            wrapper.addView(main);
        }
        LinearLayout heading = stacked ? column() : row();
        main.addView(heading, FILL, WRAP);
        LinearLayout title = column();
        if (stacked) heading.addView(title, FILL, WRAP);
        else heading.addView(title, new LayoutParams(0, WRAP, 1));
        title.addView(label("Touch controls", 21, text, true));
        gameplay = getResources().getBoolean(R.bool.touch_gameplay);
        title.addView(label(gameplay ? "Gameplay touch available" : "Preview only. Gameplay touch is off.",
                14, muted, false));
        LinearLayout actions = row();
        heading.addView(actions, stacked ? FILL : WRAP, WRAP);
        undo = button("Undo", this::undo);
        apply = button("Apply", this::apply);
        for (Button action : new Button[]{undo, button("Cancel", this::cancel), apply}) {
            if (stacked) share(actions, action);
            else actions.addView(action, params(dp(84), WRAP));
        }

        LinearLayout body = stacked ? column() : row();
        main.addView(body, stacked ? new LayoutParams(FILL, WRAP) : new LayoutParams(FILL, 0, 1));
        stage = column();
        body.addView(stage, stacked ? new LayoutParams(FILL, WRAP) : new LayoutParams(0, FILL, 1.4f));
        readout = label("", 15, gold, true);
        readout.setGravity(Gravity.CENTER);
        if (stacked || screen.screenHeightDp >= 380) stage.addView(readout, FILL, WRAP);
        preview = new TouchPreview(c, this);
        stage.addView(preview, stacked ? params(FILL, dp(224)) : new LayoutParams(FILL, 0, 1));
        LinearLayout nav = row();
        for (int i = 0; i < tabs.length; i++) {
            if (stacked && i == 2) nav = row();
            if (nav.getParent() == null) stage.addView(nav, FILL, WRAP);
            int index = i;
            tabs[i] = button(TABS[i], () -> {
                confirm = NONE;
                page = index;
                panel(true);
            });
            share(nav, tabs[i]);
        }
        tools = column();
        tools.setPadding(gap, 0, gap, gap);
        scroll = new ScrollView(c);
        scroll.setVerticalFadingEdgeEnabled(false);
        scroll.setFillViewport(true);
        scroll.addView(tools);
        body.addView(scroll, stacked ? params(FILL, WRAP) : new LayoutParams(0, FILL, 1));
        message = label("", 14, gold, true);
        message.setAccessibilityLiveRegion(ACCESSIBILITY_LIVE_REGION_POLITE);
        panel(true);
    }

    TouchConfig draft() { return draft.copy(); }

    void setArea(TouchGeometry.Area next) {
        preview.interrupt();
        if (expanded != null) collapse();
        area = next;
        confirm = NONE;
        panel(false);
    }

    void error(String reason) {
        saving = false;
        confirm = NONE;
        issue = reason;
        enable(this, true);
        panel(true);
        message.setFocusableInTouchMode(true);
        message.requestFocus();
    }

    boolean back() {
        if (saving) return true;
        if (expanded != null) {
            collapse();
        } else if (confirm != NONE) {
            confirm = NONE;
            panel(true);
            tabs[page].requestFocus();
        } else cancel();
        return true;
    }

    private int dp(int size) {
        return Math.round(size * getResources().getDisplayMetrics().density);
    }

    private LinearLayout column() {
        LinearLayout layout = new LinearLayout(getContext());
        layout.setOrientation(VERTICAL);
        return layout;
    }

    private LinearLayout row() {
        LinearLayout layout = new LinearLayout(getContext());
        layout.setGravity(Gravity.CENTER_VERTICAL);
        return layout;
    }

    private LayoutParams params(int w, int h) {
        LayoutParams p = new LayoutParams(w, h);
        p.setMargins(dp(2), dp(3), dp(2), dp(3));
        return p;
    }

    private void share(LinearLayout row, View view) {
        LayoutParams p = params(0, WRAP);
        p.weight = 1;
        row.addView(view, p);
    }

    private TextView label(String name, int sp, int color, boolean bold) {
        TextView v = new TextView(getContext());
        v.setText(name);
        v.setTextColor(color);
        v.setTextSize(sp);
        v.setPadding(dp(4), dp(2), dp(4), dp(2));
        if (bold) v.setTypeface(Typeface.DEFAULT_BOLD);
        return v;
    }

    private GradientDrawable surface(int color, int stroke) {
        GradientDrawable bg = new GradientDrawable();
        bg.setColor(color);
        bg.setCornerRadius(dp(8));
        if (stroke != 0) bg.setStroke(dp(2), stroke);
        return bg;
    }

    private Button button(String name, Runnable action) {
        Button b = new Button(getContext());
        b.setAllCaps(false);
        // Match the launcher. Keep the last button reachable by a D-pad after a touch.
        b.setFocusableInTouchMode(true);
        b.setOnTouchListener((v, event) -> {
            if (event.getActionMasked() == MotionEvent.ACTION_DOWN) v.requestFocus();
            return false;
        });
        b.setSingleLine(false);
        b.setEllipsize(null);
        b.setContentDescription(name);
        b.setText(name);
        b.setTextSize(15);
        b.setTextColor(text);
        b.setMinWidth(dp(48));
        b.setMinHeight(dp(48));
        b.setPadding(dp(4), dp(6), dp(4), dp(6));
        b.setGravity(Gravity.CENTER);
        b.setStateListAnimator(null);
        StateListDrawable bg = new StateListDrawable();
        bg.addState(new int[]{android.R.attr.state_pressed}, surface(selected, text));
        bg.addState(new int[]{android.R.attr.state_focused}, surface(selected, gold));
        bg.addState(new int[]{android.R.attr.state_selected}, surface(selected, 0xff85d8c4));
        bg.addState(new int[]{}, surface(tile, 0));
        if (name.equals("Apply") || name.equals("Apply Invisible")) {
            b.setTextColor(0xff09221f);
            bg = new StateListDrawable();
            bg.addState(new int[]{android.R.attr.state_focused}, surface(text, gold));
            bg.addState(new int[]{android.R.attr.state_pressed}, surface(text, gold));
            bg.addState(new int[]{}, surface(gold, 0));
        }
        b.setBackground(bg);
        b.setOnClickListener(view -> { if (!saving) action.run(); });
        return b;
    }

    private void choose(Button b, String label, boolean chosen) {
        b.setContentDescription(label);
        b.setSelected(chosen);
        b.setText(chosen ? "✓ " + label : label);
    }

    private Button choice(String label, boolean chosen, Runnable change) {
        Button b = button(label, () -> {
            if (chosen) return;
            remember(draft);
            change.run();
            panel(false);
        });
        choose(b, label, chosen);
        return b;
    }

    private void pair(String first, String second, boolean secondOn, Runnable toggle) {
        LinearLayout pair = row();
        share(pair, choice(first, !secondOn, toggle));
        share(pair, choice(second, secondOn, toggle));
        tools.addView(pair, FILL, WRAP);
    }

    private void heading(String title) {
        TextView heading = label(title, 17, gold, true);
        heading.setAccessibilityLiveRegion(ACCESSIBILITY_LIVE_REGION_POLITE);
        tools.addView(heading, FILL, WRAP);
    }

    private void hint(String description) {
        tools.addView(label(description, 14, muted, false), FILL, WRAP);
    }

    private void action(String name, Runnable run) {
        tools.addView(button(name, run), params(FILL, WRAP));
    }

    private static void enable(View view, boolean enabled) {
        view.setEnabled(enabled);
        if (view instanceof ViewGroup group)
            for (int i = 0; i < group.getChildCount(); ++i) enable(group.getChildAt(i), enabled);
    }

    // Never let an off-screen error or a stale confirmation authorize a write.
    private void apply() {
        if (draft.revision < 0 && !restored) {
            confirm = RESTORE;
            panel(true);
        } else if (geometry.error != null) {
            error(geometry.error);
        } else if (!artReady && draft.mode != TouchConfig.DISABLED) {
            error("Choose another theme or Disabled. The selected artwork could not be opened.");
        } else if (draft.mode == TouchConfig.INVISIBLE && confirm != HIDE) {
            confirm = HIDE;
            panel(true);
        } else {
            saving = true;
            enable(this, false);
            listener.apply(draft(), restored);
        }
    }

    private void cancel() {
        if (!saving) listener.cancel();
    }

    private void remember(TouchConfig before) {
        if (history.size() == 32) history.removeFirst();
        history.addLast(before.copy());
        issue = null;
        undo.setEnabled(true);
        undo.setAlpha(1f);
    }

    private void undo() {
        if (history.isEmpty()) return;
        draft = history.removeLast();
        issue = null;
        confirm = NONE;
        panel(false);
    }

    private void defaults() {
        long revision = draft.revision;
        if (revision < 0) {
            // Never turn a corrupted file into a writable draft implicitly.
            restored = true;
            history.clear();
        } else remember(draft);
        draft = new TouchConfig();
        draft.revision = revision;
        target = page = confirm = 0;
        issue = null;
        panel(true);
    }

    private void update() {
        geometry = TouchGeometry.solve(draft, area);
        artReady = preview.show(draft, area, geometry, page == LAYOUT && confirm == NONE, target,
                page == LAYOUT || draft.mode == TouchConfig.INVISIBLE || confirm == HIDE);
        String theme = THEMES[draft.contrast ? 3 : draft.theme];
        String movement = draft.analog ? "Analog" : "D-pad";
        if (page == LAYOUT && confirm == NONE && area.density > 0) {
            int w = Math.round(geometry.targets[4*target + 2] / area.density);
            int h = Math.round(geometry.targets[4*target + 3] / area.density);
            readout.setText(TARGETS[target] + "   ·   " + w + " × " + h + " dp   ·   " +
                    draft.scales()[target] + "%");
        } else {
            readout.setText(theme + "   ·   " + movement + "   ·   " +
                    (draft.contrast ? 100 : draft.opacity) + "%");
        }
        String note = issue;
        if (note == null && geometry.error != null) note = geometry.error;
        if (note == null && !artReady) note = "Artwork unavailable. Choose Style to switch themes.";
        if (note == null && warning != null && !restored) note = warning;
        if (note == null && restored) note = "Apply to save a new copy and preserve the old data.";
        if (note == null && !draft.contrast) {
            for (int value : draft.groupOpacity)
                if (draft.opacity * value < 6000) note = "Faint controls. Access offers opaque Clear Ink.";
        }
        message.setText(note);
        message.setVisibility(note == null ? GONE : VISIBLE);
    }

    private void panel(boolean top) {
        View focused = tools.findFocus();
        CharSequence prior = focused == null ? null : focused.getContentDescription();
        tools.removeAllViews();
        tools.addView(message, FILL, WRAP);
        undo.setEnabled(!history.isEmpty() && confirm == NONE && !saving);
        undo.setAlpha(undo.isEnabled() ? 1f : .5f);
        apply.setVisibility(confirm == NONE ? VISIBLE : GONE);
        for (int i = 0; i < tabs.length; i++) choose(tabs[i], TABS[i], page == i);
        if (confirm == HIDE) {
            heading("Invisible touch regions");
            hint(gameplay
                    ? "The outlined areas still respond. Buttons disappear during play. The item wheel stays visible while open."
                    : "In a touch-enabled build these areas respond without visible buttons.");
            hint("Use Menu or system Back, then Touch controls, Visible and Apply. The launcher also has Touch controls.");
            action("Go back", this::back);
            action("Apply Invisible", this::apply);
        } else if (confirm == RESTORE) {
            heading("Recover touch controls");
            hint("Restore the defaults in this preview. Apply saves a new copy and preserves the damaged or newer data.");
            action("Go back", this::back);
            action("Restore defaults", this::defaults);
        } else switch (page) {
            case 0 -> modes();
            case 1 -> style();
            case LAYOUT -> layoutOptions();
            case 3 -> access();
        }
        update();
        if (saving) enable(this, false);
        if (top) scroll.scrollTo(0, 0);
        if (prior != null && !top) focusByName(tools, prior);
    }

    private boolean focusByName(View view, CharSequence name) {
        if (name.equals(view.getContentDescription()) && view.requestFocus()) return true;
        if (view instanceof ViewGroup group)
            for (int i = 0; i < group.getChildCount(); i++)
                if (focusByName(group.getChildAt(i), name)) return true;
        return false;
    }

    private void modes() {
        heading("Controller mode");
        String[] names = {"Disabled", "Visible", "Invisible"};
        for (int mode : new int[]{1, 2, 0}) {
            tools.addView(choice(names[mode], draft.mode == mode, () -> draft.mode = mode), params(FILL, WRAP));
        }
        hint(!gameplay ? "Apply saves this mode for a touch-enabled build." : switch (draft.mode) {
            case TouchConfig.INVISIBLE -> "The item wheel still appears when opened. Menu or Back restores access.";
            case TouchConfig.DISABLED -> "Game touches are off. Menu and Back still work. Choose Visible and Apply to restore controls.";
            default -> "Show controls and accept touches during play.";
        });
        heading("Quick Draw");
        pair("Gesture", "Tap selection", draft.tapSelect, () -> draft.tapSelect = !draft.tapSelect);
        hint(draft.tapSelect
                ? "Tap QD to open the wheel. Tap an item to equip, Swap for the last item or the center to cancel. " +
                    "Use the arrows to change pages."
                : "Tap QD to swap recent items. Hold for 250 ms, slide toward an item and release. " +
                    "Return to your start to cancel. Release on a page arrow, then tap an item.");
        action("Restore defaults", this::defaults);
    }

    private void slider(String name, int low, int high, int value, IntConsumer change) {
        TextView caption = label(name + "   " + value + "%", 15, text, true);
        tools.addView(caption);
        SeekBar bar = new SeekBar(getContext());
        bar.setMin(low);
        bar.setMax(high);
        bar.setProgress(value);
        bar.setKeyProgressIncrement(1);
        bar.setContentDescription(name);
        bar.setMinimumHeight(dp(48));
        bar.setOnSeekBarChangeListener(new SeekBar.OnSeekBarChangeListener() {
            boolean sliding;
            @Override public void onStartTrackingTouch(SeekBar bar) {
                sliding = true;
                remember(draft);
            }
            @Override public void onStopTrackingTouch(SeekBar bar) { sliding = false; }
            @Override public void onProgressChanged(SeekBar bar, int progress, boolean user) {
                if (!user || saving) return;
                if (!sliding) remember(draft);
                change.accept(progress);
                caption.setText(name + "   " + progress + "%");
                update();
            }
        });
        tools.addView(bar, FILL, dp(48));
    }

    private void style() {
        heading("Theme");
        if (draft.contrast) hint("Choosing a theme turns off the high contrast override.");
        for (int i = 0; i < THEMES.length; i++) {
            int theme = i;
            tools.addView(choice(THEMES[i], !draft.contrast && draft.theme == i, () -> {
                draft.theme = theme;
                draft.contrast = false;
            }), params(FILL, WRAP));
        }
        slider("Overall opacity", 20, 100, draft.opacity, v -> draft.opacity = v);
        heading("Group opacity");
        hint("Groups use a percentage of overall opacity, down to 20%. Button labels keep at least 90% opacity.");
        for (int i = 0; i < GROUPS.length; i++) {
            int group = i;
            slider(GROUPS[i], 20, 100, draft.groupOpacity[group], v -> draft.groupOpacity[group] = v);
        }
    }

    private void toggle(String label, boolean on, Runnable change) {
        Button b = button(label + (on ? "   On" : "   Off"), () -> {
            remember(draft);
            change.run();
            panel(false);
        });
        b.setContentDescription(label);
        b.setSelected(on);
        tools.addView(b, params(FILL, WRAP));
    }

    private void access() {
        heading("Visibility and feedback");
        toggle("High contrast", draft.contrast, () -> draft.contrast = !draft.contrast);
        hint("Use Clear Ink at full opacity. Your saved style is kept.");
        toggle("Reduced motion", draft.reducedMotion, () -> draft.reducedMotion = !draft.reducedMotion);
        hint("Skip the button press animation.");
        toggle("Hide on pad use", draft.autoHide, () -> draft.autoHide = !draft.autoHide);
        hint("Hide visible artwork after pad activity. Touch stays active and the next touch reveals the controls.");
        toggle("Touch haptics", draft.haptics, () -> draft.haptics = !draft.haptics);
        hint("Use short ticks for accepted presses when your device and system settings allow.");
    }

    private void layoutOptions() {
        action("Full size preview", this::expand);
        heading("Layout");
        pair("Phone", "Tablet", draft.preset == TouchConfig.TABLET, () -> draft.preset ^= 1);
        pair("Right hand", "Left hand", draft.left, () -> draft.left = !draft.left);
        pair("D-pad", "Analog", draft.analog, () -> draft.analog = !draft.analog);
        hint("Drag a target or choose it below. Gold areas are reserved. Preview only.");
        action("Choose Quick Draw", () -> {
            target = TouchConfig.QD;
            grouped = false;
            panel(false);
        });
        heading("Adjust " + TARGETS[target]);
        LinearLayout which = row();
        share(which, button("Previous", () -> selectStep(-1)));
        share(which, button("Next", () -> selectStep(1)));
        tools.addView(which, FILL, WRAP);
        Button group = button(grouped ? "Edit group   On" : "Edit group   Off", () -> {
            grouped = !grouped;
            panel(false);
        });
        group.setContentDescription("Edit group");
        group.setSelected(grouped);
        tools.addView(group, params(FILL, WRAP));
        slider("Size", 75, 150, draft.scales()[target], this::resize);
        heading("Move by 1 dp");
        LinearLayout vertical = row(), horizontal = row();
        share(vertical, button("Up", () -> nudge(0, -1)));
        share(vertical, button("Down", () -> nudge(0, 1)));
        share(horizontal, button("Left", () -> nudge(-1, 0)));
        share(horizontal, button("Right", () -> nudge(1, 0)));
        tools.addView(vertical, FILL, WRAP);
        tools.addView(horizontal, FILL, WRAP);
        action("Reset layout", () -> {
            remember(draft);
            draft.resetLayout();
            panel(false);
        });
    }

    // Reuse the same editor view and atlas, in this same dialog. Full-size
    // targets are easier to grab than the scaled overview on compact phones.
    private void expand() {
        previewIndex = stage.indexOfChild(preview);
        previewParams = (LayoutParams)preview.getLayoutParams();
        stage.removeView(preview);
        for (int i = 0; i < getChildCount(); i++) getChildAt(i).setVisibility(GONE);
        setPadding(0, 0, 0, 0);
        expanded = new FrameLayout(getContext());
        expanded.setMotionEventSplittingEnabled(false);
        addView(expanded, FILL, FILL);
        expanded.addView(preview, FILL, FILL);
        Button done = button("Done", this::collapse);
        FrameLayout.LayoutParams p = new FrameLayout.LayoutParams(dp(112), WRAP,
                Gravity.CENTER_HORIZONTAL | Gravity.TOP);
        p.topMargin = Math.max(dp(4), Math.min(getHeight() / 3, area.top));
        expanded.addView(done, p);
        done.requestFocus();
    }

    private void collapse() {
        preview.interrupt();
        expanded.removeView(preview);
        removeView(expanded);
        expanded = null;
        int gap = dp(8);
        setPadding(gap, gap, gap, gap);
        for (int i = 0; i < getChildCount(); i++) getChildAt(i).setVisibility(VISIBLE);
        stage.addView(preview, previewIndex, previewParams);
        focusByName(tools, "Full size preview");
    }

    private void selectStep(int step) {
        target = (target + step + TouchConfig.COUNT) % TouchConfig.COUNT;
        panel(false);

    }

    private boolean changes(int i) {
        return target == i || grouped && TouchConfig.group(target) == TouchConfig.group(i);
    }

    private void resize(int size) {
        for (int i = 0; i < TouchConfig.COUNT; i++) if (changes(i)) draft.scales()[i] = size;
    }

    private void shift(float[] positions, float x, float y) {
        for (int i = 0; i < TouchConfig.COUNT; i++) {
            if (changes(i)) TouchGeometry.move(draft, area, i, positions[4*i] + x, positions[4*i+1] + y);
        }
        update();
    }

    private void nudge(int x, int y) {
        remember(draft);
        shift(geometry.targets, x * area.density, y * area.density);
    }

    @Override public void select(int index) {
        target = index;
        origin = draft.copy();
        starts = geometry.targets;
        moving = false;
        panel(false);
    }

    @Override public void translate(float x, float y) {
        moving = true;
        shift(starts, x, y);
    }

    @Override public void finish(boolean cancelled) {
        if (moving) {
            if (cancelled) draft = origin;
            else remember(origin);
        }
        moving = false;
        origin = null;
        starts = null;
        panel(false);
    }
}
