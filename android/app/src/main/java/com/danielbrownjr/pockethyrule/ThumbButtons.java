package com.danielbrownjr.pockethyrule;

import android.view.KeyEvent;
import java.util.function.Consumer;

/** Wait for a single click to finish before SDL can run a remapped quick command. */
final class ThumbButtons {
    private KeyEvent pending;

    void clear() { pending = null; }

    boolean handle(KeyEvent event, Consumer<KeyEvent> toSdl, Runnable session) {
        int key = event.getKeyCode();
        if (key != KeyEvent.KEYCODE_BUTTON_THUMBL && key != KeyEvent.KEYCODE_BUTTON_THUMBR)
            return false;
        if (event.getAction() == KeyEvent.ACTION_DOWN && event.getRepeatCount() == 0) {
            if (pending == null || pending.getDeviceId() != event.getDeviceId()) {
                pending = new KeyEvent(event);
            } else if (pending.getKeyCode() != key) {
                clear();
                session.run();
            }
        } else if (event.getAction() == KeyEvent.ACTION_UP && pending != null
                && event.getDeviceId() == pending.getDeviceId() && key == pending.getKeyCode()) {
            KeyEvent down = pending;
            clear();
            if (!event.isCanceled()) {
                toSdl.accept(down);
                toSdl.accept(event);
            }
        }
        return true;
    }
}
