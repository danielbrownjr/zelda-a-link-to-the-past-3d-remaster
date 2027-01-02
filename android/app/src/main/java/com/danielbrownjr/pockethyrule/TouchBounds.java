package com.danielbrownjr.pockethyrule;

import android.app.Activity;
import android.graphics.Rect;
import android.graphics.drawable.ColorDrawable;
import android.graphics.drawable.InsetDrawable;
import android.os.Build;
import android.view.Gravity;
import android.view.View;
import android.view.WindowInsets;
import android.widget.Button;
import android.widget.FrameLayout;
import java.util.ArrayList;
import java.util.Arrays;

/** Intersect window exclusions with the actual surface, which may already be inset. */
final class TouchBounds {
    static Rect remaining(Rect insets, int x, int y, int rightGap, int bottomGap) {
        return new Rect(Math.max(0, insets.left - x), Math.max(0, insets.top - y),
                Math.max(0, insets.right - rightGap), Math.max(0, insets.bottom - bottomGap));
    }

    private static Rect edges(WindowInsets bars) {
        if (bars == null) return new Rect();
        if (Build.VERSION.SDK_INT >= 30) {
            android.graphics.Insets i = bars.getInsets(WindowInsets.Type.systemBars()
                    | WindowInsets.Type.systemGestures() | WindowInsets.Type.displayCutout());
            return new Rect(i.left, i.top, i.right, i.bottom);
        }
        Rect r = new Rect(bars.getSystemWindowInsetLeft(), bars.getSystemWindowInsetTop(),
                bars.getSystemWindowInsetRight(), bars.getSystemWindowInsetBottom());
        if (Build.VERSION.SDK_INT >= 28 && bars.getDisplayCutout() != null) {
            android.view.DisplayCutout c = bars.getDisplayCutout();
            r.set(Math.max(r.left, c.getSafeInsetLeft()), Math.max(r.top, c.getSafeInsetTop()),
                    Math.max(r.right, c.getSafeInsetRight()), Math.max(r.bottom, c.getSafeInsetBottom()));
        }
        if (Build.VERSION.SDK_INT >= 29) {
            android.graphics.Insets i = bars.getSystemGestureInsets();
            r.set(Math.max(r.left, i.left), Math.max(r.top, i.top),
                    Math.max(r.right, i.right), Math.max(r.bottom, i.bottom));
        }
        return r;
    }

    static boolean same(TouchGeometry.Area a, TouchGeometry.Area b) {
        return a != null && b != null && a.width == b.width && a.height == b.height
                && a.left == b.left && a.right == b.right && a.top == b.top && a.bottom == b.bottom
                && a.density == b.density && Arrays.equals(a.exclusions, b.exclusions);
    }

    static TouchGeometry.Area measure(View surface, View... overlays) {
        int w = surface.getWidth(), h = surface.getHeight();
        View root = surface.getRootView();
        int[] pos = new int[2];
        surface.getLocationInWindow(pos);
        int x = pos[0], y = pos[1];
        Rect r = remaining(edges(surface.getRootWindowInsets()), x, y,
                root.getWidth() - w - x, root.getHeight() - h - y);
        ArrayList<Rect> blocked = new ArrayList<>();
        for (View view : overlays) {
            if (view == null || !view.isShown()) continue;
            view.getLocationInWindow(pos);
            int left = pos[0] - x, top = pos[1] - y;
            Rect b = new Rect(left, top, left + view.getWidth(), top + view.getHeight());
            if (b.intersect(0, 0, w, h)) blocked.add(b);
        }
        return new TouchGeometry.Area(w, h, surface.getResources().getDisplayMetrics().density,
                r.left, r.top, r.right, r.bottom, blocked.toArray(new Rect[0]));
    }

    static TouchGeometry.Area launcher(Activity a) {
        TouchGeometry.Area area = measure(a.findViewById(android.R.id.content));
        int cx = (area.width + area.left - area.right) / 2;
        int dx = Math.round(32 * area.density);
        int h = Math.round(48 * area.density);
        int y = menuTop(area, h);
        Rect menu = new Rect(cx - dx, y, cx + dx, y + h);
        return new TouchGeometry.Area(area.width, area.height, area.density, area.left, area.top,
                area.right, area.bottom, new Rect[]{menu});
    }

    // An Android sibling of the SDL surface. Independent of theme, opacity and mode.
    static Button menu(Activity activity, Runnable open) {
        Button button = new Button(activity);
        float density = activity.getResources().getDisplayMetrics().density;
        button.setText("Menu");
        button.setContentDescription("Menu, game settings and touch controls");
        button.setAllCaps(false);
        button.setTextSize(14);
        button.setTextColor(activity.getColor(R.color.hyrule_text));
        button.setMinWidth(Math.round(64 * density));
        button.setMinHeight(Math.round(48 * density));
        button.setPadding(Math.round(6 * density), 0, Math.round(6 * density), 0);
        // Keep the full tap box, but limit the ink to the label and its rim.
        int inset = Math.round(6 * density);
        button.setBackground(new InsetDrawable(new ColorDrawable(0xda092d29), 0, inset, 0, inset));
        button.setOnClickListener(v -> open.run());
        // Do not take D-pad focus away from SDL. TalkBack can still activate the button.
        button.setFocusable(false);
        button.setImportantForAccessibility(View.IMPORTANT_FOR_ACCESSIBILITY_YES);
        activity.addContentView(button, new FrameLayout.LayoutParams(-2, -2, Gravity.TOP | Gravity.CENTER_HORIZONTAL));
        return button;
    }

    private static int menuTop(TouchGeometry.Area area, int h) {
        return Math.max(area.top, Math.min(TouchGeometry.hudBottom(area.height),
                area.height - area.bottom - h));
    }

    static void positionMenu(View button) {
        View content = (View)button.getParent();
        TouchGeometry.Area area = measure(content);
        button.setTranslationX((area.left - area.right) / 2f);
        button.setTranslationY(menuTop(area, button.getHeight()));
    }
}
