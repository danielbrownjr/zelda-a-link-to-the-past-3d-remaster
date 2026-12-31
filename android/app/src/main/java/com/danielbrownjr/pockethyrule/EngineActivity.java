package com.danielbrownjr.pockethyrule;

import org.libsdl.app.SDLActivity;

public final class EngineActivity extends SDLActivity {
    @Override
    protected String[] getLibraries() {
        return new String[]{"SDL2", "pocket_hyrule"};
    }
}
