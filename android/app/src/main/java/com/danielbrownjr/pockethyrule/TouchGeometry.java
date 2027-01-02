package com.danielbrownjr.pockethyrule;

import android.graphics.Rect;
import java.util.Arrays;

/** Surface-local pixels, fixed top-left origin. Publish the complete result as one snapshot. */
final class TouchGeometry {
    private static final String[] NAMES = {"Movement", "Select", "Start", "A", "B", "X", "Y", "L", "R", "Quick Draw"};

    static final class Area {
        final int width, height, left, top, right, bottom;
        final float density;
        final Rect[] exclusions;

        // Insets are unconsumed distances from the four edges. Rectangles are surface-local.
        Area(int width, int height, float density, int left, int top, int right, int bottom,
                Rect[] exclusions) {
            this.width = width;
            this.height = height;
            this.density = density;
            this.left = left;
            this.top = top;
            this.right = right;
            this.bottom = bottom;
            this.exclusions = exclusions == null ? new Rect[0] : new Rect[exclusions.length];
            for (int i = 0; i < this.exclusions.length; i++) this.exclusions[i] = new Rect(exclusions[i]);
        }

        private boolean valid() {
            return width >= height && width > 0 && height > 0 && density > 0 && Float.isFinite(density)
                    && left >= 0 && top >= 0 && right >= 0 && bottom >= 0
                    && width - left > right && height - top > bottom;
        }
    }

    // Ten consecutive center X, center Y, full width, full height entries.
    // Order is shared with the native router. The editor can inspect a rejected layout.
    final float[] targets;
    // Modal 3x3 grid with an inward rail. Center X/Y, cell pitch in pixels, rail sign.
    final float[] wheel;
    final Rect[] obstacles;
    final String error;

    private TouchGeometry(float[] targets, float[] wheel, Rect[] obstacles, String error) {
        this.wheel = wheel;
        this.targets = targets;
        this.obstacles = obstacles;
        this.error = error;
    }

    static TouchGeometry solve(TouchConfig c, Area a) {
        if (a == null || !a.valid() || c == null || !c.valid()) {
            return new TouchGeometry(new float[4 * TouchConfig.COUNT], null, new Rect[0],
                    "Check the control values and turn the screen to landscape.");
        }
        Rect[] reserved = reserve(a);
        // Choose a base size from the screen and preset alone. A drag or resize must
        // never silently select a different preset or shrink the user's other keys.
        TouchConfig base = new TouchConfig();
        base.preset = c.preset;
        base.left = c.left;
        boolean compact = layout(base, a, reserved, false).error != null;
        return layout(c, a, reserved, compact);
    }

    // Classic counters use the top of the game picture. HD-2D centers
    // 224 rows at an integer pixel scale (hd2d/shaders.h). Its counter
    // strip extends 32 scaled rows below that origin, including the clock.
    static int hudBottom(int height) {
        int scale = Math.max(1, height / 224);
        int counters = (height - 224 * scale) / 2 + 32 * scale + 1;
        return Math.max(Math.round(.19f * height), counters);
    }

    private static Rect[] reserve(Area a) {
        Rect[] r = Arrays.copyOf(a.exclusions, a.exclusions.length + 3);
        int i = a.exclusions.length;
        int center = a.width / 2;
        int hud = hudBottom(a.height);
        int notice = Math.round(.86f * a.height);
        int half = Math.round(Math.min(.13f * a.width, .30f * a.height));
        int text = Math.round(Math.min(.16f * a.width, .33f * a.height));
        r[i] = new Rect(0, 0, a.width, hud);
        r[i + 1] = new Rect(center - half, hud, center + half, notice);
        r[i + 2] = new Rect(center - text, notice, center + text, a.height);
        return r;
    }

    private static TouchGeometry layout(TouchConfig c, Area a, Rect[] reserved, boolean compact) {
        float[] t = new float[4 * TouchConfig.COUNT];
        float d = a.density;
        for (int i = 0; i < TouchConfig.COUNT; i++) {
            // Compact tablet presets use the phone footprint at their default 125%.
            float scale = c.scales()[i] / (compact && c.preset == TouchConfig.TABLET ? 125f : 100f);
            int width;
            if (i == 0) width = compact ? 136 : 168;
            else if (i <= 2) width = compact ? 72 : 96;
            else if (TouchConfig.group(i) == 2) width = compact ? 48 : 56;
            else width = compact ? 56 : 76;
            int height = i == 0 || TouchConfig.group(i) == 2 ? width : 48;
            t[i * 4 + 2] = Math.max(48, width * scale) * d;
            t[i * 4 + 3] = Math.max(48, height * scale) * d;
        }
        grip(t, c, a, reserved, compact, true);
        grip(t, c, a, reserved, compact, false);
        float[] anchors = c.positions();
        for (int i = 0; i < t.length; i += 4) {
            if (anchors[i / 2] < 0) continue;
            t[i] = a.left + t[i + 2] / 2 + anchors[i / 2] * (a.width - a.left - a.right - t[i + 2]);
            t[i + 1] = a.top + t[i + 3] / 2 + anchors[i / 2 + 1] * (a.height - a.top - a.bottom - t[i + 3]);
        }
        int q = 4 * TouchConfig.QD;
        float sign = c.left ? 1 : -1;
        if (anchors[2 * TouchConfig.QD] < 0) {
            // Start above the inward face button, on X's row. Keep a visible
            // target for editing even if no legal automatic position exists.
            t[q] = c.left ? t[12] : t[24];
            t[q + 1] = t[21];
            float[] point = nearest(t, a, reserved, false, sign, t[q + 2], t[q + 3], t[q], t[q + 1]);
            if (point == null)
                return new TouchGeometry(t, null, reserved, "No room for Quick Draw. Reduce key sizes or reset this layout.");
            t[q] = point[0];
            t[q + 1] = point[1];
        }
        String error = validate(t, a, reserved);
        if (error != null) return new TouchGeometry(t, null, reserved, error);
        // The wheel is modal. Only the movement thumb and persistent exclusions
        // must stay clear. Prefer the initiating position over larger artwork.
        float[] wheel = null;
        float distance = Float.POSITIVE_INFINITY;
        for (int dp = compact ? 48 : c.preset == TouchConfig.TABLET ? 60 : 54; dp >= 48; dp -= 6) {
            float pitch = dp * d;
            float[] point = nearest(t, a, reserved, true, sign, 4 * pitch, 3 * pitch,
                    t[q] + sign * pitch / 2, t[q + 1]);
            if (point == null) continue;
            float x = point[0] - sign * pitch / 2, y = point[1];
            float offset = (float) Math.hypot(x - t[q], y - t[q + 1]);
            if (offset < distance) {
                distance = offset;
                wheel = new float[]{x, y, pitch, sign};
            }
            if (distance < 1) break;
        }
        if (wheel == null || distance > 64 * d)
            error = "Move Quick Draw closer to the action keys or reset the layout.";
        return new TouchGeometry(t, wheel, reserved, error);
    }

    // Solve a nearest free center against axis-aligned exclusions. After inflating
    // each obstacle by the half-extents, each nearest coordinate is either the
    // requested coordinate, a safe boundary or an inflated obstacle edge.
    private static float[] nearest(float[] t, Area a, Rect[] reserved, boolean modal, float sign,
            float width, float height, float x, float y) {
        // Leave an extra quarter dp for float rounding on anchor round trips.
        float margin = (modal ? .25f : 25.25f) * a.density;
        float left = a.left + margin + width / 2, top = a.top + margin + height / 2;
        float right = a.width - a.right - margin - width / 2;
        float bottom = a.height - a.bottom - margin - height / 2;
        float gap = 2.25f * a.density;
        if (modal) {
            // The inner rail starts one pitch from the full rectangle's center.
            // Keep it clear of every possible QD down point.
            int q = 4 * TouchConfig.QD;
            float clearance = width / 4 - t[q + 2] / 2 - gap;
            if (sign < 0) right = Math.min(right, t[q] + clearance);
            else left = Math.max(left, t[q] - clearance);
        } else {
            // Automatic placement must stay on the action thumb's side.
            if (sign < 0) left = Math.max(left, a.width / 2f + width / 2);
            else right = Math.min(right, a.width / 2f - width / 2);
        }
        if (left > right || top > bottom) return null;
        int keys = modal ? 1 : TouchConfig.QD;
        int n = reserved.length + keys;
        float[] xs = new float[1 + 2 * n], ys = new float[xs.length];
        xs[0] = clamp(x, left, right);
        ys[0] = clamp(y, top, bottom);
        int end = 1;
        for (int i = 0; i < n; i++) {
            if (i < keys) {
                int j = 4 * i;
                float dx = (width + t[j + 2]) / 2 + gap, dy = (height + t[j + 3]) / 2 + gap;
                xs[end] = t[j] - dx;
                xs[end + 1] = t[j] + dx;
                ys[end] = t[j + 1] - dy;
                ys[end + 1] = t[j + 1] + dy;
            } else {
                int j = i - keys;
                if (modal && j == reserved.length - 2) continue; // central play field
                Rect r = reserved[j];
                if (r.left >= r.right || r.top >= r.bottom) continue;
                xs[end] = r.left - width / 2 - gap;
                xs[end + 1] = r.right + width / 2 + gap;
                ys[end] = r.top - height / 2 - gap;
                ys[end + 1] = r.bottom + height / 2 + gap;
            }
            end += 2;
        }
        float best = Float.POSITIVE_INFINITY;
        float[] point = null;
        for (int i = 0; i < end; i++) {
            float px = xs[i];
            if (px < left || px > right) continue;
            candidate: for (int j = 0; j < end; j++) {
                float py = ys[j];
                if (py < top || py > bottom) continue;
                float score = (px - x) * (px - x) + (py - y) * (py - y);
                if (score >= best) continue;
                for (int k = 1; k < end; k += 2)
                    if (px > xs[k] && px < xs[k + 1] && py > ys[k] && py < ys[k + 1]) continue candidate;
                best = score;
                point = new float[]{px, py};
                if (i == 0 && j == 0) return point;
            }
        }
        return point;
    }

    private static float clamp(float value, float low, float high) {
        return Math.max(low, Math.min(value, high));
    }

    private static void grip(float[] t, TouchConfig c, Area a, Rect[] reserved, boolean compact,
            boolean movement) {
        boolean onLeft = movement != c.left;
        float d = a.density, gap = d * (compact ? 3 : 5);
        boolean large = c.preset == TouchConfig.TABLET && !compact;
        float side = onLeft ? a.left : a.right;
        Rect center = reserved[reserved.length - 2];
        Rect notice = reserved[reserved.length - 1];
        float inner = (onLeft ? notice.left : a.width - notice.right) - gap;
        float button = Math.max(Math.max(t[14], t[18]), Math.max(t[22], t[26]));
        float step = button + gap;
        float radius = movement ? t[2] / 2 : step + button / 2;
        float reach = clamp(side + d * (large ? 143 : 119), side + gap + radius, inner - radius);
        float x = onLeft ? reach : a.width - reach;
        int shoulder = (movement ? 7 : 8) * 4;
        int menu = (movement ? 1 : 2) * 4;
        float rowHeight = Math.max(t[shoulder + 3], t[menu + 3]);
        float rowWidth = t[shoulder + 2] + gap + t[menu + 2];
        float rowEnd = (onLeft ? center.left : a.width - center.right) - gap;
        float rowStart = clamp(reach - t[shoulder + 2] / 2, side + gap, rowEnd - rowWidth);
        float top = Math.max(a.top, center.top) + gap;
        float bottom = a.height - a.bottom - gap;
        // Avoid measured QA, recording and diagnostic views as well as insets.
        for (Rect r : a.exclusions) {
            if (r.left >= r.right || r.top >= r.bottom) continue;
            float near = onLeft ? r.left : a.width - r.right;
            float far = onLeft ? r.right : a.width - r.left;
            if (r.top < a.height / 2 && near < rowStart + rowWidth + gap && far > rowStart - gap)
                top = Math.max(top, r.bottom + gap);
            if (r.top >= a.height / 2 && near < reach + radius + gap && far > reach - radius - gap)
                bottom = Math.min(bottom, r.top - gap);
        }
        // Compact diamonds can close the vertical gap. The outer
        // keys stay a full button and gap away from the inner column.
        float vertical = compact ? step - 8 * d : step;
        if (!movement) radius = vertical + button / 2;
        float depth = large ? 155 : movement ? 121 : 126;
        float y = clamp(a.height - a.bottom - depth * d, top + rowHeight + gap + radius, bottom - radius);
        float row = clamp(y - radius - rowHeight / 2 - 14 * d, top + rowHeight / 2,
                y - radius - gap - rowHeight / 2);
        float outer = rowStart + t[shoulder + 2] / 2;
        float inside = rowStart + rowWidth - t[menu + 2] / 2;
        t[shoulder] = onLeft ? outer : a.width - outer;
        t[menu] = onLeft ? inside : a.width - inside;
        t[shoulder + 1] = t[menu + 1] = row;
        if (movement) {
            t[0] = x;
            t[1] = y;
        } else {
            // Mirror the entire grip, never the letters or face-button order.
            t[12] = x + step; t[13] = y;            // A
            t[16] = x;        t[17] = y + vertical; // B
            t[20] = x;        t[21] = y - vertical; // X
            t[24] = x - step; t[25] = y;            // Y
        }
    }

    // Save travel fractions after subtracting half extents, never raw display pixels.
    static void move(TouchConfig c, Area a, int index, float x, float y) {
        if (index < 0 || index >= TouchConfig.COUNT || !Float.isFinite(x) || !Float.isFinite(y)
                || a == null || !a.valid() || !c.valid()) return;
        float[] t = solve(c, a).targets;
        float w = t[index * 4 + 2], h = t[index * 4 + 3];
        float travelX = a.width - a.left - a.right - w;
        float travelY = a.height - a.top - a.bottom - h;
        if (travelX <= 0 || travelY <= 0) return;
        c.positions()[2 * index] = clamp((x - a.left - w / 2) / travelX, 0, 1);
        c.positions()[2 * index + 1] = clamp((y - a.top - h / 2) / travelY, 0, 1);
    }

    private static String validate(float[] t, Area a, Rect[] reserved) {
        float gap = 2 * a.density;
        for (int i = 0; i < t.length; i += 4) {
            String name = NAMES[i / 4];
            float x = t[i], y = t[i + 1], w = t[i + 2], h = t[i + 3];
            if (!(w >= 48 * a.density && h >= 48 * a.density && x - w / 2 >= a.left &&
                    x + w / 2 <= a.width - a.right && y - h / 2 >= a.top &&
                    y + h / 2 <= a.height - a.bottom))
                return name + " needs more space. Reduce its size or reset this layout.";
            float aim = 25 * a.density;
            if (i == 4 * TouchConfig.QD && (x - w / 2 < a.left + aim || x + w / 2 > a.width - a.right - aim ||
                    y - h / 2 < a.top + aim || y + h / 2 > a.height - a.bottom - aim))
                return "Move Quick Draw at least 25 dp from the safe edges to leave room to slide.";
            for (Rect r : reserved) {
                if (r.left < r.right && r.top < r.bottom &&
                        x + w / 2 + gap > r.left && x - w / 2 - gap < r.right &&
                        y + h / 2 + gap > r.top && y - h / 2 - gap < r.bottom)
                    return "Move " + name + " out of the reserved area or reset the layout.";
            }
            for (int j = 0; j < i; j += 4) {
                if (Math.abs(x - t[j]) < (w + t[j + 2]) / 2 + gap &&
                        Math.abs(y - t[j + 1]) < (h + t[j + 3]) / 2 + gap)
                    return "Leave at least 2 dp between " + name + " and " + NAMES[j / 4] + ".";
            }
        }
        return null;
    }
}
