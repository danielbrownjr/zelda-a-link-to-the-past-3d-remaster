package com.danielbrownjr.pockethyrule;

import org.libsdl.app.SDLActivity;

public final class EngineActivity extends SDLActivity {
    static final String GRAPHICS_CHECK = "graphicsCheck";
    static final String MUTE = "mute";

    @Override
    protected String[] getLibraries() {
        return new String[]{"SDL2", "pocket_hyrule"};
    }

    @Override
    protected String[] getArguments() {
        if (getIntent().getBooleanExtra(GRAPHICS_CHECK, false)) return new String[]{"--graphics-check"};
        return getIntent().getBooleanExtra(MUTE, false) ? new String[]{"--mute"} : new String[0];
    }

    @Override
    protected void onDestroy() {
        // SDL joins its native thread here. The dedicated process owns the engine's
        // process-lifetime state and starts cleanly for a later session.
        super.onDestroy();
        if (isFinishing()) System.exit(0);
    }
}
