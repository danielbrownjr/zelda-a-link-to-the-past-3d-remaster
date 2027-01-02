package com.danielbrownjr.pockethyrule;

import android.content.Context;
import android.graphics.Bitmap;
import android.graphics.BitmapFactory;
import android.graphics.Canvas;
import android.graphics.Paint;
import android.graphics.Path;
import android.graphics.Rect;
import android.graphics.RectF;
import android.view.MotionEvent;
import android.view.View;
import android.view.ViewConfiguration;
import java.io.IOException;
import java.io.InputStream;

/** Paused, surface-scaled editor. This view has no path to SDL, haptics or gameplay. */
final class TouchPreview extends View {
    interface Drag {
        void select(int index);
        void translate(float dx, float dy);
        void finish(boolean cancel);
    }

    private static final String[] THEMES = {"royal", "woodland", "moonlit", "clear"};
    // Texel bounds from android/touch-art/atlas.csv. Checked for every theme in TouchEditorTest.
    static final Rect[] TILES = {
        tile(454, 2, 320, 320), tile(2, 870, 192, 84), tile(786, 782, 192, 84),
        tile(326, 458, 128, 128), tile(458, 458, 128, 128), tile(590, 458, 128, 128),
        tile(722, 458, 128, 128), tile(2, 782, 192, 84), tile(198, 782, 192, 84),
        tile(854, 458, 128, 128), tile(2, 454, 320, 320), tile(454, 326, 128, 128)
    };
    private static Rect tile(int x, int y, int w, int h) { return new Rect(x, y, x + w, y + h); }

    private final Paint paint = new Paint(Paint.ANTI_ALIAS_FLAG | Paint.FILTER_BITMAP_FLAG);
    private final RectF box = new RectF();
    private final Path star = new Path();
    private final int slop;
    private final Drag drag;
    private TouchGeometry.Area area;
    private TouchGeometry layout;
    private TouchConfig config;
    private int loaded = -1, selected, pointer = -1;
    private Bitmap atlas;
    private boolean editable, guides, moved;
    private float scale, left, top, downX, downY;

    TouchPreview(Context context, Drag drag) {
        super(context);
        this.drag = drag;
        slop = ViewConfiguration.get(context).getScaledTouchSlop();
        setImportantForAccessibility(IMPORTANT_FOR_ACCESSIBILITY_NO);
        // The adjacent native controls expose the same operations, including selection.
        for (int i = 0; i < 16; i++) {
            double angle = Math.PI * i / 8;
            float radius = i % 2 == 1 ? .18f : i % 4 == 0 ? 1f : .57f;
            float x = (float) Math.cos(angle) * radius, y = (float) Math.sin(angle) * radius;
            if (i == 0) star.moveTo(x, y);
            else star.lineTo(x, y);
        }
        star.close();
    }

    // The PNG already holds premultiplied RGB. Preserve its bytes and mark the
    // decoded bitmap as associated before Canvas samples it.
    private void load(int theme) {
        if (loaded == theme) return;
        loaded = theme;
        atlas = null;
        try (InputStream stream = getContext().getAssets().open("touch/" + THEMES[theme] + ".png")) {
            BitmapFactory.Options options = new BitmapFactory.Options();
            options.inPremultiplied = false;
            options.inScaled = false;
            options.inPreferredConfig = Bitmap.Config.ARGB_8888;
            Bitmap page = BitmapFactory.decodeStream(stream, null, options);
            if (page != null && page.getWidth() == 1024 && page.getHeight() == 1024) {
                page.setPremultiplied(true);
                atlas = page;
            }
        } catch (IOException | RuntimeException | OutOfMemoryError ignored) {
            atlas = null;
        }
    }

    boolean show(TouchConfig c, TouchGeometry.Area surface, TouchGeometry geometry,
                 boolean editing, int target, boolean drawRegions) {
        config = c;
        area = surface;
        layout = geometry;
        selected = target;
        editable = editing;
        load(c.contrast ? 3 : c.theme);
        guides = drawRegions || atlas == null;
        project();
        invalidate();
        return atlas != null;
    }

    private void project() {
        if (area == null || area.width <= 0 || area.height <= 0) {
            scale = 0;
            return;
        }
        scale = Math.min((float)getWidth() / area.width, (float)getHeight() / area.height);
        left = (getWidth() - scale * area.width) * .5f;
        top = (getHeight() - scale * area.height) * .5f;
    }

    @Override protected void onSizeChanged(int w, int h, int oldW, int oldH) {
        project();
    }

    private void plate(Canvas canvas, int index, float x, float y, float w, float h) {
        Rect src = TILES[index];
        float factor = Math.min(w / src.width(), h / src.height());
        float u = factor * src.width() / 2, v = factor * src.height() / 2;
        box.set(x - u, y - v, x + u, y + v);
        canvas.drawBitmap(atlas, src, box, paint);
        // Match the native batch. Only the legend is reinforced as the plate
        // fades. With source-over, opacity + boost * (1 - opacity) reaches 90%.
        int alpha = paint.getAlpha();
        float opacity = alpha / 255f;
        if (index >= 1 && index <= TouchConfig.QD && opacity < .90f) {
            float halfW = box.width() * (index == TouchConfig.QD ? .28f :
                    index <= 2 ? .31f : index <= 6 ? .175f : .09f);
            float halfH = box.height() * (index <= 2 ? .17f : .22f);
            canvas.save();
            canvas.clipRect(x - halfW, y - halfH, x + halfW, y + halfH);
            paint.setAlpha(Math.round(255 * (.90f - opacity) / (1 - opacity)));
            canvas.drawBitmap(atlas, src, box, paint);
            paint.setAlpha(alpha);
            canvas.restore();
        }
    }

    private void chart(Canvas canvas, float hairline) {
        int w = area.width, h = area.height;
        paint.setStyle(Paint.Style.FILL);
        paint.setColor(0xff102e2d);
        canvas.drawRect(0, 0, w, h, paint);
        paint.setColor(0xff1c403d);
        paint.setStrokeWidth(hairline);
        float step = h / 10f;
        for (float x = w / 2f; x < w; x += step) {
            canvas.drawLine(x, 0, x, h, paint);
            canvas.drawLine(w - x, 0, w - x, h, paint);
        }
        for (float y = step; y < h; y += step) canvas.drawLine(0, y, w, y, paint);
        canvas.save();
        canvas.translate(w * .5f, h * .5f);
        paint.setColor(0xff33504a);
        paint.setStyle(Paint.Style.STROKE);
        canvas.drawCircle(0, 0, step * 1.45f, paint);
        canvas.drawCircle(0, 0, step * 1.6f, paint);
        canvas.scale(step * 2, step * 2);
        paint.setStyle(Paint.Style.FILL);
        canvas.drawPath(star, paint);
        canvas.restore();
        if (guides) {
            paint.setColor(0x5689692b);
            canvas.drawRect(0, 0, w, area.top, paint);
            canvas.drawRect(0, h - area.bottom, w, h, paint);
            canvas.drawRect(0, area.top, area.left, h - area.bottom, paint);
            canvas.drawRect(w - area.right, area.top, w, h - area.bottom, paint);
            for (Rect rect : layout.obstacles) canvas.drawRect(rect, paint);
        }
    }

    @Override protected void onDraw(Canvas canvas) {
        if (scale <= 0) return;
        canvas.save();
        canvas.translate(left, top);
        canvas.scale(scale, scale);
        canvas.clipRect(0, 0, area.width, area.height);
        float unit = getResources().getDisplayMetrics().density / scale;
        chart(canvas, unit);
        float[] t = layout.targets;
        for (int i = 0; i < TouchConfig.COUNT; i++) {
            float x = t[4*i], y = t[4*i+1], w = t[4*i+2], h = t[4*i+3];
            if (w <= 0 || h <= 0) continue;
            if (atlas != null) {
                paint.setStyle(Paint.Style.FILL);
                paint.setAlpha(config.contrast ? 255 : Math.max(51, Math.round(
                        255f * config.opacity * config.groupOpacity[TouchConfig.group(i)] / 10000)));
                if (i == 0 && config.analog) {
                    float d = Math.min(w, h);
                    plate(canvas, 10, x, y, d, d);
                    plate(canvas, 11, x, y, .48f * d, .48f * d);
                } else {
                    plate(canvas, i, x, y, w, h);
                }
            }
            if (guides) {
                boolean active = editable && selected == i;
                paint.setColor(active ? 0xffffd77a : 0xffaeddd4);
                paint.setStyle(Paint.Style.STROKE);
                paint.setStrokeWidth((active ? 2 : 1) * unit);
                box.set(x - w / 2, y - h / 2, x + w / 2, y + h / 2);
                canvas.drawRect(box, paint);
                if (active) {
                    paint.setStyle(Paint.Style.FILL);
                    float marker = 3 * unit;
                    canvas.drawCircle(box.left, box.top, marker, paint);
                    canvas.drawCircle(box.right, box.bottom, marker, paint);
                }
            }
        }
        paint.setColor(0xff789488);
        paint.setStyle(Paint.Style.STROKE);
        paint.setStrokeWidth(unit * 2);
        canvas.drawRect(0, 0, area.width, area.height, paint);
        canvas.restore();
    }

    private int hit(float x, float y) {
        float[] t = layout.targets;
        for (int i = 0; i < TouchConfig.COUNT; i++) {
            int j = 4 * i;
            if (Math.abs(x - t[j]) < t[j + 2] * .5f && Math.abs(y - t[j + 1]) < t[j + 3] * .5f)
                return i;
        }
        return -1;
    }

    void interrupt() {
        if (pointer != -1) {
            pointer = -1;
            drag.finish(true);
        }
    }

    @Override public boolean onTouchEvent(MotionEvent event) {
        if (!isEnabled() || !editable || scale <= 0) return false;
        int action = event.getActionMasked();
        if (action == MotionEvent.ACTION_DOWN) {
            interrupt();
            downX = event.getX();
            downY = event.getY();
            int target = hit((downX - left) / scale, (downY - top) / scale);
            if (target < 0) return false;
            getParent().requestDisallowInterceptTouchEvent(true);
            pointer = event.getPointerId(0);
            moved = false;
            drag.select(target);
            return true;
        }
        if (pointer < 0) return false;
        int index = event.findPointerIndex(pointer);
        if (action == MotionEvent.ACTION_CANCEL || event.getPointerCount() != 1 || index < 0) {
            interrupt();
            return true;
        }
        float dx = event.getX(index) - downX, dy = event.getY(index) - downY;
        if (action == MotionEvent.ACTION_MOVE || action == MotionEvent.ACTION_UP) {
            if (moved || Math.hypot(dx, dy) >= slop) {
                moved = true;
                drag.translate(dx / scale, dy / scale);
            }
        }
        if (action == MotionEvent.ACTION_UP) {
            pointer = -1;
            drag.finish(false);
        }
        return true;
    }
}
