package com.danielbrownjr.pockethyrule;

import java.util.Arrays;

/** A private, mutable edit draft. Copy before handing off to another thread. */
final class TouchConfig {
    static final int QD = 9, COUNT = 10;
    static final int DISABLED = 0, VISIBLE = 1, INVISIBLE = 2;
    static final int PHONE = 0, TABLET = 1;

    long revision;
    int mode = VISIBLE, theme, opacity = 82, preset;
    boolean left, analog, autoHide = true, haptics, contrast, reducedMotion, tapSelect;
    final int[] groupOpacity = {100, 100, 100, 100};

    // One independent layout for each (phone/tablet, right/left) preset.
    // A negative anchor pair selects the automatic placement for that target.
    final int[][] sizes = new int[4][COUNT];
    final float[][] anchors = new float[4][2 * COUNT];

    TouchConfig() {
        for (int i = 0; i < sizes.length; i++) reset(i);
    }

    private int profile() { return preset * 2 + (left ? 1 : 0); }
    int[] scales() { return sizes[profile()]; }
    float[] positions() { return anchors[profile()]; }

    // Movement, Select, Start, A, B, X, Y, L, R, Quick Draw.
    static int group(int target) {
        return target == 0 ? 0 : target < 3 ? 1 : target < 7 || target == QD ? 2 : 3;
    }

    void resetLayout() { reset(profile()); }

    private void reset(int profile) {
        Arrays.fill(sizes[profile], profile < 2 ? 100 : 125);
        Arrays.fill(anchors[profile], -1f);
    }

    TouchConfig copy() {
        TouchConfig c = new TouchConfig();
        c.revision = revision;
        c.mode = mode;
        c.theme = theme;
        c.opacity = opacity;
        c.preset = preset;
        c.left = left;
        c.analog = analog;
        c.autoHide = autoHide;
        c.haptics = haptics;
        c.contrast = contrast;
        c.reducedMotion = reducedMotion;
        c.tapSelect = tapSelect;
        System.arraycopy(groupOpacity, 0, c.groupOpacity, 0, groupOpacity.length);
        for (int i = 0; i < sizes.length; i++) {
            System.arraycopy(sizes[i], 0, c.sizes[i], 0, COUNT);
            System.arraycopy(anchors[i], 0, c.anchors[i], 0, 2 * COUNT);
        }
        return c;
    }

    boolean valid() {
        if (mode < DISABLED || mode > INVISIBLE || theme < 0 || theme > 3 ||
                preset < PHONE || preset > TABLET || opacity < 20 || opacity > 100) return false;
        for (int v : groupOpacity) if (v < 20 || v > 100) return false;
        for (int i = 0; i < sizes.length; i++) {
            for (int j = 0; j < COUNT; j++) {
                if (sizes[i][j] < 75 || sizes[i][j] > 150) return false;
                float x = anchors[i][2 * j], y = anchors[i][2 * j + 1];
                if (!(x == -1f && y == -1f) && !(x >= 0 && x <= 1 && y >= 0 && y <= 1))
                    return false;
            }
        }
        return true;
    }
}
