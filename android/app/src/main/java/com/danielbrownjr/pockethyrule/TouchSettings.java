package com.danielbrownjr.pockethyrule;

import android.app.Activity;
import android.app.Dialog;
import android.graphics.Color;
import android.graphics.drawable.ColorDrawable;
import android.os.Build;
import android.view.KeyEvent;
import android.view.View;
import android.view.Window;
import android.widget.FrameLayout;
import android.widget.TextView;
import android.window.OnBackInvokedDispatcher;
import java.io.IOException;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

/** Android-only transaction. No editor gesture can reach the SDL surface. */
final class TouchSettings implements TouchEditor.Listener {
    private final Activity activity;
    private final TouchStore store;
    private final ExecutorService worker = Executors.newSingleThreadExecutor();
    private final FrameLayout parent;
    private final Runnable exit;
    private TouchGeometry.Area area;
    private TouchEditor editor;
    private boolean closed, saving;
    private Dialog launcher;

    TouchSettings(Activity activity, FrameLayout parent, TouchGeometry.Area area,
            TouchConfig retained, Runnable exit) {
        this.activity = activity;
        this.parent = parent;
        this.area = area;
        this.exit = exit;
        store = new TouchStore(activity.getFilesDir());
        TextView wait = new TextView(activity);
        wait.setText("Opening touch controls…");
        wait.setTextSize(18);
        wait.setTextColor(activity.getColor(R.color.hyrule_text));
        parent.setBackgroundColor(activity.getColor(R.color.hyrule_background));
        parent.addView(wait);
        worker.execute(() -> {
            TouchStore.Result saved = store.read();
            activity.runOnUiThread(() -> {
                if (closed) return;
                parent.removeView(wait);
                TouchConfig initial = retained != null && retained.revision == saved.config.revision
                        ? retained : saved.config.copy();
                editor = new TouchEditor(activity, initial, this.area, saved.warning, this);
                parent.addView(editor, -1, -1);
            });
        });
    }

    static TouchSettings launch(Activity a, TouchConfig retained, Runnable done) {
        Dialog dialog = new Dialog(a);
        dialog.requestWindowFeature(Window.FEATURE_NO_TITLE);
        FrameLayout container = new FrameLayout(a);
        dialog.setContentView(container);
        dialog.setCanceledOnTouchOutside(false);
        TouchSettings settings = new TouchSettings(a, container, TouchBounds.launcher(a), retained, dialog::dismiss);
        settings.launcher = dialog;
        dialog.setOnKeyListener((d, key, event) -> settings.key(key, event));
        dialog.setOnDismissListener(d -> {
            settings.close();
            done.run();
        });
        dialog.show();
        Window window = dialog.getWindow();
        window.setBackgroundDrawable(new ColorDrawable(Color.TRANSPARENT));
        window.setLayout(-1, -1);
        if (Build.VERSION.SDK_INT >= 33)
            dialog.getOnBackInvokedDispatcher().registerOnBackInvokedCallback(
                    OnBackInvokedDispatcher.PRIORITY_DEFAULT, settings::back);
        container.addOnLayoutChangeListener((v, l, t, r, b, ol, ot, or, ob) ->
                settings.resize(TouchBounds.launcher(a)));
        return settings;
    }

    void resize(TouchGeometry.Area next) {
        if (closed || TouchBounds.same(area, next)) return;
        area = next;
        if (editor != null) editor.setArea(next);
    }

    TouchConfig draft() {
        return editor == null || saving ? null : editor.draft().copy();
    }

    @Override public void apply(TouchConfig draft, boolean explicitRestore) {
        if (closed || saving) return;
        saving = true;
        TouchConfig frozen = draft.copy();
        TouchGeometry.Area bounds = area;
        worker.execute(() -> {
            try {
                store.apply(frozen, bounds, explicitRestore);
                activity.runOnUiThread(() -> {
                    if (!closed) exit.run();
                });
            } catch (IOException | SecurityException e) {
                activity.runOnUiThread(() -> {
                    if (closed) return;
                    saving = false;
                    editor.error(e.getMessage() == null
                            ? "Could not save. Cancel to reload your touch controls." : e.getMessage());
                });
            }
        });
    }

    @Override public void cancel() {
        if (!saving && !closed) exit.run();
    }

    void back() {
        if (saving || closed) return;
        if (editor == null || !editor.back()) cancel();
    }

    boolean key(int key, KeyEvent event) {
        if (key == KeyEvent.KEYCODE_BACK || key == KeyEvent.KEYCODE_BUTTON_B || key == KeyEvent.KEYCODE_ESCAPE) {
            if (event.getAction() == KeyEvent.ACTION_UP && !event.isCanceled()) back();
            return true;
        }
        if (key == KeyEvent.KEYCODE_BUTTON_A) {
            View focused = parent.findFocus();
            if (event.getAction() == KeyEvent.ACTION_UP && !event.isCanceled() && focused != null)
                focused.performClick();
            return true;
        }
        return false;
    }

    void close() {
        closed = true;
        worker.shutdown();
        if (launcher != null && launcher.isShowing()) launcher.dismiss();
    }
}
