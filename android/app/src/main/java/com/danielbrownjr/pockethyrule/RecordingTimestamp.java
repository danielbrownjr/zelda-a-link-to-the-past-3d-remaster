package com.danielbrownjr.pockethyrule;

import android.content.Context;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Typeface;
import android.view.View;

/** UI-thread sample of the telemetry clock. No polling, GL resources or timer. */
final class RecordingTimestamp extends View {
    private final GameDiagnostics.Probe probe;
    private final Paint ink = new Paint(Paint.ANTI_ALIAS_FLAG);
    private final char[] digits = new char[24];
    private final int pad;
    private long start = -1;

    RecordingTimestamp(Context context, int padding, GameDiagnostics.Probe probe) {
        super(context);
        this.probe = probe;
        pad = padding;
        ink.setTypeface(Typeface.MONOSPACE);
        ink.setTextSize(1.75f * pad);
        ink.setTextAlign(Paint.Align.RIGHT);
        setVisibility(GONE);
    }

    void showFrom(long origin) {
        start = origin;
        setVisibility(origin < 0 ? GONE : VISIBLE);
        if (origin >= 0) invalidate();
    }

    // Fill backwards so hours can grow past 99 without wrapping or allocating.
    static int format(char[] dst, long elapsed) {
        int pos = dst.length;
        for (int i = 0; i < 3; ++i) {
            dst[--pos] = (char) ('0' + elapsed % 10);
            elapsed /= 10;
        }
        for (int i = 0; i < 2; ++i) {
            dst[--pos] = i == 0 ? '.' : ':';
            dst[--pos] = (char) ('0' + elapsed % 10);
            dst[--pos] = (char) ('0' + elapsed / 10 % 6);
            elapsed /= 60;
        }
        dst[--pos] = ':';
        int hoursEnd = pos;
        do {
            dst[--pos] = (char) ('0' + elapsed % 10);
            elapsed /= 10;
        } while (elapsed > 0 || hoursEnd - pos < 2);
        return pos;
    }

    @Override protected void onMeasure(int width, int height) {
        setMeasuredDimension(resolveSize((int) Math.ceil(ink.measureText("0000000:00:00.000")) + 2 * pad, width),
                resolveSize((int) Math.ceil(ink.descent() - ink.ascent()) + pad, height));
    }

    @Override protected void onDraw(Canvas canvas) {
        if (start < 0) return;
        int first = format(digits, Math.max(0, probe.sessionMillis() - start));
        int count = digits.length - first;
        float right = getWidth() - pad;
        ink.setColor(0xed09221f);
        canvas.drawRoundRect(right - ink.measureText(digits, first, count) - pad, 0,
                getWidth(), getHeight(), pad / 2f, pad / 2f, ink);
        ink.setColor(0xffeee6d3);
        canvas.drawText(digits, first, count, right, (getHeight() - ink.ascent() - ink.descent()) / 2, ink);
        postInvalidateOnAnimation();
    }
}
