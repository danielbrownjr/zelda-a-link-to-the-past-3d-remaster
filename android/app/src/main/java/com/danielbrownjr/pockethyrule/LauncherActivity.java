package com.danielbrownjr.pockethyrule;

import android.app.Activity;
import android.content.ActivityNotFoundException;
import android.content.Context;
import android.content.Intent;
import android.content.SharedPreferences;
import android.graphics.Typeface;
import android.graphics.drawable.GradientDrawable;
import android.graphics.drawable.StateListDrawable;
import android.hardware.input.InputManager;
import android.net.Uri;
import android.os.Handler;
import android.os.Looper;
import android.os.Bundle;
import android.view.Gravity;
import android.view.KeyEvent;
import android.view.MotionEvent;
import android.view.View;
import android.widget.Button;
import android.widget.ImageView;
import android.widget.LinearLayout;
import android.widget.ProgressBar;
import android.widget.ScrollView;
import android.widget.TextView;
import java.io.IOException;
import java.util.ArrayList;
import java.util.concurrent.ExecutorService;
import java.util.concurrent.Executors;

public final class LauncherActivity extends Activity {
    private static final int PICK = 1, SESSION = 2, CREATE_REPORT = 3, PICK_LAB = 4, LAB_SESSION = 5;
    private static final int PICK_SPRITE = 6;
    private static final int LAB_IMPORT = View.generateViewId(), FIELD = View.generateViewId();
    private static final int ROUTES = View.generateViewId();
    private static final int PLAY = View.generateViewId(), IMPORT = View.generateViewId();
    private static final int SETTINGS = View.generateViewId(), AUDIO = View.generateViewId();
    private static final int GRAPHICS = View.generateViewId(), BACK = View.generateViewId();
    private static final int EXPORT = View.generateViewId(), SPRITE = View.generateViewId();
    private static final int TOUCH = View.generateViewId();
    private TouchSettings touchSettings;
    private String touchStatus = "";
    private static final String MUTE = "mute";
    private final ExecutorService transfers = Executors.newSingleThreadExecutor();
    private final ArrayList<Button> actions = new ArrayList<>();
    private final LabGesture secret = new LabGesture(new Handler(Looper.getMainLooper()), this::openLab);
    private LauncherWork work;
    private SharedPreferences settings;
    private LinearLayout content;
    private boolean preferences, launching, returned, exporting, resumed, spriteReturn;
    private int picker;
    private String notice, exportMessage;
    private int nextFocus = View.NO_ID;

    @Override
    protected void onCreate(Bundle state) {
        super.onCreate(state);
        settings = getSharedPreferences("launcher", MODE_PRIVATE);
        work = (LauncherWork)getLastNonConfigurationInstance();
        if (work == null) work = new LauncherWork(new AppStorage(this));
        work.render = this::render;
        if (state != null) {
            preferences = state.getBoolean("settings");
            launching = state.getBoolean("launching");
            picker = state.getInt("picker");
            nextFocus = state.getInt("focus", View.NO_ID);
        }

        LinearLayout root = new LinearLayout(this);
        root.setBackgroundColor(getColor(R.color.hyrule_background));
        boolean narrow = getResources().getConfiguration().screenWidthDp < 550;
        root.setOrientation(narrow ? LinearLayout.VERTICAL : LinearLayout.HORIZONTAL);
        LinearLayout brand = new LinearLayout(this);
        brand.setOrientation(narrow ? LinearLayout.HORIZONTAL : LinearLayout.VERTICAL);
        brand.setGravity(Gravity.CENTER);
        brand.setBackground(new GradientDrawable(GradientDrawable.Orientation.TL_BR,
                new int[]{0xff174f50, 0xff072f2c, 0xff09231f}));
        int side = dp(narrow ? 52 : 104);
        ImageView mark = new ImageView(this);
        mark.setImageResource(getApplicationInfo().icon);
        mark.setOnClickListener(v -> { if (home()) secret.tap(); });
        mark.setFocusable(false);
        brand.addView(mark, side, side);
        TextView title = label("Pocket Hyrule", narrow ? 19 : 26, R.color.hyrule_text);
        title.setTypeface(Typeface.SERIF, Typeface.BOLD);
        brand.addView(title);
        TextView build = label("   " + BuildConfig.VERSION_NAME, 13, R.color.hyrule_focus);
        brand.addView(build);
        root.addView(brand, narrow ? new LinearLayout.LayoutParams(-1, -2)
                : new LinearLayout.LayoutParams(0, -1, 0.38f));

        ScrollView viewport = new ScrollView(this);
        viewport.setFillViewport(true);
        content = new LinearLayout(this);
        content.setOrientation(LinearLayout.VERTICAL);
        content.setGravity(Gravity.CENTER_VERTICAL);
        content.setPadding(dp(24), dp(16), dp(24), dp(16));
        viewport.addView(content, new ScrollView.LayoutParams(-1, -2));
        root.addView(viewport, narrow ? new LinearLayout.LayoutParams(-1, 0, 1)
                : new LinearLayout.LayoutParams(0, -1, 0.62f));
        setContentView(root);
        render();
    }

    @Override protected void onResume() {
        super.onResume();
        resumed = true;
        readTouchStatus();
        if (work.touchDraft != null) {
            content.post(() -> {
                if (!isDestroyed() && work.touchDraft != null) openTouch();
            });
        }
        getSystemService(InputManager.class).registerInputDeviceListener(secret, null);
        // Returning from the sprite picker alone must not start game cleanup or save migration.
        if (!launching && picker == 0 && (!spriteReturn || work.status == AppStorage.AssetStatus.CHECKING))
            work.check();
        spriteReturn = false;
        render();
    }

    @Override protected void onPause() {
        resumed = false;
        secret.reset();
        getSystemService(InputManager.class).unregisterInputDeviceListener(secret);
        super.onPause();
    }

    @Override protected void onSaveInstanceState(Bundle state) {
        state.putBoolean("settings", preferences);
        state.putInt("picker", picker);
        state.putBoolean("launching", launching);
        if (content.findFocus() != null) state.putInt("focus", content.findFocus().getId());
        super.onSaveInstanceState(state);
    }

    @Override public Object onRetainNonConfigurationInstance() { return work; }

    @Override protected void onDestroy() {
        if (touchSettings != null) {
            if (isChangingConfigurations()) work.touchDraft = touchSettings.draft();
            touchSettings.close();
        }
        transfers.shutdown();
        work.render = null;
        if (!isChangingConfigurations()) work.close();
        super.onDestroy();
    }

    @Override public void onWindowFocusChanged(boolean focused) {
        super.onWindowFocusChanged(focused);
        if (!focused) secret.reset();
    }

    private boolean home() {
        return resumed && !launching && picker == 0 && !preferences && !work.laboratory &&
                !exporting && !work.importing();
    }

    private void openLab() {
        if (!home()) return;
        work.laboratory = true;
        work.labMessage = null;
        nextFocus = LAB_IMPORT;
        render();
    }

    private void exitLab() {
        work.laboratory = false;
        work.labMessage = null;
        nextFocus = work.status == AppStorage.AssetStatus.READY ? PLAY : IMPORT;
        render();
    }

    private void pick(int request) {
        if (picker != 0 || launching || work.importing() || work.checking) return;
        if (request == PICK_SPRITE && exporting) return;
        Intent intent = new Intent(Intent.ACTION_OPEN_DOCUMENT).setType("*/*")
                .addCategory(Intent.CATEGORY_OPENABLE).addFlags(Intent.FLAG_GRANT_READ_URI_PERMISSION);
        picker = request;
        notice = null;
        if (request == PICK_SPRITE) work.spriteMessage = null;
        else work.result = null;
        try {
            startActivityForResult(intent, request);
        } catch (ActivityNotFoundException | SecurityException error) {
            picker = 0;
            notice = "Android’s file picker is unavailable. Enable the Files app and try again.";
            render();
        }
    }

    private void exportRecording() {
        if (picker != 0 || launching || exporting || work.importing()) return;
        exporting = true;
        Context app = getApplicationContext();
        transfers.execute(() -> {
            try {
                DiagnosticStore.Export copy = DiagnosticStore.prepareExport(app, System.currentTimeMillis());
                runOnUiThread(() -> {
                    exporting = false;
                    if (!resumed || isFinishing() || !preferences || launching || picker != 0) return;
                    if (copy == null) {
                        exportNotice("No recording yet. Start recording from the in-game menu.");
                        return;
                    }
                    Intent create = new Intent(Intent.ACTION_CREATE_DOCUMENT)
                            .addCategory(Intent.CATEGORY_OPENABLE)
                            .setType("application/x-ndjson")
                            .putExtra(Intent.EXTRA_TITLE, copy.title)
                            .addFlags(Intent.FLAG_GRANT_WRITE_URI_PERMISSION);
                    work.pendingExport = copy;
                    picker = CREATE_REPORT;
                    try {
                        startActivityForResult(create, CREATE_REPORT);
                    } catch (ActivityNotFoundException | SecurityException error) {
                        work.pendingExport = null;
                        picker = 0;
                        exportNotice("Android’s file picker is unavailable. Enable Files and try again.");
                    }
                });
            } catch (IOException | RuntimeException error) {
                runOnUiThread(() -> exportNotice("Could not read the latest recording. Check app storage."));
            }
        });
    }

    private void exportNotice(String message) {
        exporting = false;
        exportMessage = message;
        if (isDestroyed() || isFinishing() || !preferences || launching) return;
        nextFocus = EXPORT;
        render();
    }

    private void writeRecording(DiagnosticStore.Export copy, Uri destination) {
        exporting = true;
        exportMessage = "Exporting the latest recording…";
        Context app = getApplicationContext();
        transfers.execute(() -> {
            try {
                copy.write(app, destination);
                runOnUiThread(() -> exportNotice("Latest recording exported."));
            } catch (IOException | RuntimeException error) {
                runOnUiThread(() -> exportNotice(
                        "Export failed. The destination may be incomplete. Your private recording is unchanged."));
            }
        });
    }

    @Override protected void onActivityResult(int request, int result, Intent data) {
        super.onActivityResult(request, result, data);
        // Only the outstanding picker can deliver a document, including after rotation.
        if (request == PICK || request == PICK_LAB || request == PICK_SPRITE || request == CREATE_REPORT) {
            if (request != picker) return;
            picker = 0;
        }
        if (request == PICK_SPRITE) {
            if (!preferences || work.laboratory) return;
            spriteReturn = !resumed;
            nextFocus = SPRITE;
            if (result != RESULT_OK) work.spriteMessage = LauncherWork.SPRITE_CANCELLED;
            else if (data == null || data.getData() == null)
                work.spriteMessage = "No document received. Choose a .zspr file in Android Files.";
            else work.importSprite(getApplicationContext(), data.getData());
        } else if (request == PICK_LAB) {
            // Never send a late lab result to the game-data importer.
            if (!work.laboratory) return;
            nextFocus = LAB_IMPORT;
            Uri selection = result == RESULT_OK && data != null ? data.getData() : null;
            if (selection == null) work.labMessage = "Import cancelled. No saves changed.";
            else work.importLab(selection);
        } else if (request == PICK) {
            Uri selection = result == RESULT_OK && data != null ? data.getData() : null;
            if (selection == null) {
                notice = "Nothing imported. Your data is unchanged.";
                nextFocus = IMPORT;
            } else {
                work.install(selection);
            }
        } else if (request == CREATE_REPORT) {
            nextFocus = EXPORT;
            DiagnosticStore.Export copy = work.pendingExport;
            work.pendingExport = null;
            Uri destination = result == RESULT_OK && data != null ? data.getData() : null;
            if (destination == null) exportMessage = "Export cancelled. Your private recording is unchanged.";
            else if (copy == null) exportMessage = "Export interrupted. Choose Export again.";
            else writeRecording(copy, destination);
        } else if (request == LAB_SESSION) {
            launching = false;
            work.laboratory = false;
            notice = result == EngineActivity.LAB_REJECTED
                    ? "Laboratory unavailable. Reopen the lab and check the selected bank." : null;
            returned = notice == null;
            nextFocus = PLAY;
        } else if (request == SESSION) {
            launching = false;
            returned = true;
            nextFocus = preferences ? GRAPHICS : PLAY;
        }
    }

    private void startEngine(boolean graphicsCheck) {
        startEngine(graphicsCheck, null);
    }

    private void startEngine(boolean graphicsCheck, LabBank bank) {
        if (work.laboratory != (bank != null) ||
                (bank != null && (!work.ready(bank) || graphicsCheck))) return;
        secret.reset();
        if (launching || picker != 0 || work.importing() || work.checking ||
                (!graphicsCheck && work.status != AppStorage.AssetStatus.READY)) return;
        launching = true;
        work.result = null;
        notice = null;
        Intent intent = new Intent(this, EngineActivity.class)
                .putExtra(EngineActivity.ADVENTURE, bank == null ? "vanilla" : bank.id)
                .putExtra(EngineActivity.GRAPHICS_CHECK, graphicsCheck)
                .putExtra(EngineActivity.MUTE, settings.getBoolean(MUTE, false));
        try {
            startActivityForResult(intent, bank == null ? SESSION : LAB_SESSION);
        } catch (ActivityNotFoundException | SecurityException error) {
            launching = false;
            work.laboratory = false;
            notice = "Could not start the native session. Check the app installation.";
            render();
        }
    }

    private void labPage() {
        text("Royal Laboratory", 24, R.color.hyrule_text);
        text("QA MODE   ·   Separate saves and game settings", 15, R.color.hyrule_focus);
        if (work.labJob != null) {
            text(work.cancelling() ? "Cancelling…" : "Checking the QA-01 bank…", 16, R.color.hyrule_text);
            if (!work.cancelling()) action(BACK, "Cancel import", work::cancel);
            return;
        }
        if (work.labMessage != null) text(work.labMessage, 15, R.color.hyrule_focus);
        if (work.checking) text("Checking private storage…", 16, R.color.hyrule_muted);
        else {
            action(LAB_IMPORT, "Import QA save bank", () -> pick(PICK_LAB));
            text("Choose one original QA-01 sram.dat from the unpacked kit. Existing banks stay intact.",
                    14, R.color.hyrule_muted);
            boolean ready = work.status == AppStorage.AssetStatus.READY;
            if (!ready) text("Set up game data on the vanilla launcher before playing.", 15, R.color.hyrule_focus);
            for (LabBank bank : LabBank.values()) {
                if (ready && work.ready(bank)) {
                    action(bank == LabBank.FIELD ? FIELD : ROUTES, "Launch " + bank.title,
                            () -> startEngine(false, bank));
                } else {
                    text(bank.title + (work.ready(bank) ? "   ·   Installed" : "   ·   Unavailable"),
                            16, R.color.hyrule_text);
                }
                text(bank == LabBank.FIELD
                        ? "QAALL · 23 choices    QALAST · last bomb    QATWO · two bombs"
                        : "QALAMP · lantern    QAFOG · forest    Route starts only",
                        14, R.color.hyrule_muted);
            }
        }
        action(BACK, "Return to vanilla", this::exitLab);
    }

    private void render() {
        int focus = nextFocus;
        nextFocus = View.NO_ID;
        if (focus == View.NO_ID && content.findFocus() != null) focus = content.findFocus().getId();
        actions.clear();
        content.removeAllViews();
        if (returned && !work.checking) {
            if (!work.session.endsWith("Native session stopped"))
                notice = "Session interrupted. See Settings for the last native log.";
            returned = false;
        }
        if (work.stage != null) {
            text("Preparing your adventure", 24, R.color.hyrule_text);
            text(work.cancelling() ? "Cancelling after the current step…" : switch (work.stage) {
                case READING -> "Reading your file and checking its revision…";
                case PREPARING -> "Preparing game data on this device. This may take a few minutes.";
                case VALIDATING -> "Checking the prepared data…";
                case INSTALLING -> "Finishing setup…";
            }, 16, R.color.hyrule_muted);
            ProgressBar progress = new ProgressBar(this, null, android.R.attr.progressBarStyleHorizontal);
            progress.setIndeterminate(true);
            content.addView(progress, -1, dp(24));
            if (!work.cancelling() && work.stage != GameImport.Stage.INSTALLING)
                action(BACK, "Cancel import", work::cancel);
        } else if (work.spriteJob != null) {
            text("Import Character Sprite", 24, R.color.hyrule_text);
            text(work.cancelling() ? "Cancelling…" : "Checking the selected sprite…", 16, R.color.hyrule_muted);
            if (!work.cancelling()) action(BACK, "Cancel import", work::cancel);
            nextFocus = SPRITE;
        } else if (work.laboratory) {
            labPage();
        } else if (preferences) {
            text("Settings", 24, R.color.hyrule_text);
            boolean muted = settings.getBoolean(MUTE, false);
            action(AUDIO, muted ? "Game audio   ·   Off" : "Game audio   ·   On", () -> {
                settings.edit().putBoolean(MUTE, !muted).apply();
                render();
            });
            action(GRAPHICS, "Run graphics check", () -> startEngine(true));
            action(EXPORT, "Export latest recording", this::exportRecording);
            action(SPRITE, "Import Character Sprite", () -> pick(PICK_SPRITE));
            text(work.spriteMessage == null
                    ? "Choose a .zspr file. You select the character separately for each save in Look of Link."
                    : work.spriteMessage, 14, work.spriteMessage == null ? R.color.hyrule_muted : R.color.hyrule_focus);
            action(TOUCH, "Touch controls" + touchStatus, this::openTouch);
            action(BACK, "Back", () -> showSettings(false));
            if (exportMessage != null) text(exportMessage, 14, R.color.hyrule_focus);
            if (notice != null) text(notice, 14, R.color.hyrule_focus);
            text("Recordings stay private until you export. Choose a local folder to keep the copy on this device.",
                    14, R.color.hyrule_muted);
            text("Last graphics check", 16, R.color.hyrule_focus);
            text(work.graphics, 14, R.color.hyrule_muted);
            text("Last native session", 16, R.color.hyrule_focus);
            text(work.session, 14, R.color.hyrule_muted);
        } else {
            boolean ready = work.status == AppStorage.AssetStatus.READY;
            text(ready ? "Vanilla adventure" : "Set up your adventure", 24, R.color.hyrule_text);
            if (notice != null) text(notice, 15, R.color.hyrule_focus);
            if (work.result != null) text(outcome(work.result), 15, R.color.hyrule_focus);
            text(switch (work.status) {
                case CHECKING -> "Checking private game data…";
                case MISSING -> "Choose your original USA .sfc or .smc file. Setup runs entirely on this device.";
                case INVALID -> "Installed game data is incomplete. Import the original USA file again to repair it.";
                case UNAVAILABLE -> "Could not open private storage or the native validator. Check available space and retry.";
                case READY -> "Save in the game before leaving. Use Android Back or press both sticks to return.";
            }, 16, R.color.hyrule_muted);
            if (ready) action(PLAY, work.hasSave ? "Continue" : "Play", () -> startEngine(false));
            if (work.status == AppStorage.AssetStatus.UNAVAILABLE)
                action(IMPORT, "Retry setup", work::check);
            else if (work.status != AppStorage.AssetStatus.CHECKING)
                action(IMPORT, ready ? "Reimport game data" : "Import game", () -> pick(PICK));
            if (work.status != AppStorage.AssetStatus.CHECKING)
                action(SETTINGS, "Settings", () -> showSettings(true));
        }
        for (int i = 0; i < actions.size(); ++i) {
            Button button = actions.get(i);
            button.setNextFocusUpId(actions.get((i + actions.size() - 1) % actions.size()).getId());
            button.setNextFocusDownId(actions.get((i + 1) % actions.size()).getId());
        }
        View candidate = focus == View.NO_ID ? null : content.findViewById(focus);
        if (candidate != null) candidate.requestFocus();
        else if (!actions.isEmpty()) actions.get(0).requestFocus();
    }

    private static String outcome(GameImport.Result result) {
        return switch (result) {
            case SUCCESS -> "Game data installed. Your adventure is ready.";
            case CANCELLED -> "Import cancelled. Previous data is unchanged.";
            case INVALID_INPUT -> "Unsupported file. Select an unmodified USA copy, unpacked from any archive.";
            case READ_FAILED -> "Could not read that document. Choose an accessible local copy.";
            case STORAGE_FAILED -> "Could not save game data. Free some device storage and retry.";
            case PREPARATION_FAILED -> "Preparation stopped. Check free space and retry with your original file.";
            case VALIDATION_FAILED -> "Prepared game data failed validation. Retry the import. Existing data is unchanged.";
        };
    }

    private void readTouchStatus() {
        TouchStore store = new TouchStore(getFilesDir());
        transfers.execute(() -> {
            TouchStore.Result state = store.read();
            runOnUiThread(() -> {
                if (isDestroyed()) return;
                touchStatus = "   ·   " + (state.warning != null ? "Review settings"
                        : switch (state.config.mode) {
                            case TouchConfig.VISIBLE -> "Visible";
                            case TouchConfig.INVISIBLE -> "Invisible";
                            default -> "Disabled";
                        });
                Button label = content.findViewById(TOUCH);
                if (label != null) label.setText("Touch controls" + touchStatus);
            });
        });
    }

    private void openTouch() {
        if (touchSettings != null || isFinishing() || isDestroyed()) return;
        TouchConfig retained = work.touchDraft;
        work.touchDraft = null;
        touchSettings = TouchSettings.launch(this, retained, () -> {
            touchSettings = null;
            if (isDestroyed() || isFinishing()) return;
            readTouchStatus();
            View label = content.findViewById(TOUCH);
            if (label != null) label.requestFocus();
        });
    }

    private void showSettings(boolean open) {
        secret.reset();
        preferences = open;
        nextFocus = open ? AUDIO : SETTINGS;
        render();
    }

    @Override public boolean dispatchGenericMotionEvent(MotionEvent event) {
        if (home()) secret.motion(event);
        return super.dispatchGenericMotionEvent(event);
    }

    @Override public boolean dispatchKeyEvent(KeyEvent event) {
        if (home()) secret.key(event);
        int key = event.getKeyCode();
        if (key == KeyEvent.KEYCODE_BUTTON_A || key == KeyEvent.KEYCODE_BUTTON_B ||
                key == KeyEvent.KEYCODE_ESCAPE) {
            if (event.getAction() == KeyEvent.ACTION_UP && !event.isCanceled()) {
                if (key == KeyEvent.KEYCODE_BUTTON_A) {
                    View focused = content.findFocus();
                    if (focused instanceof Button && focused.isEnabled()) focused.performClick();
                } else onBackPressed();
            }
            return true;
        }
        return super.dispatchKeyEvent(event);
    }

    @Override public void onBackPressed() {
        if (work.importing()) work.cancel();
        else if (work.laboratory) exitLab();
        else if (preferences) showSettings(false);
        else super.onBackPressed();
    }

    private TextView label(String text, int size, int color) {
        TextView view = new TextView(this);
        view.setText(text);
        view.setTextSize(size);
        view.setTextColor(getColor(color));
        return view;
    }

    private void text(String text, int size, int color) {
        TextView view = label(text, size, color);
        if (size >= 20) view.setTypeface(Typeface.SERIF, Typeface.BOLD);
        LinearLayout.LayoutParams layout = new LinearLayout.LayoutParams(-1, -2);
        layout.bottomMargin = dp(8);
        content.addView(view, layout);
    }

    private void action(int id, String label, Runnable run) {
        Button button = new Button(this);
        button.setId(id);
        button.setText(label);
        button.setAllCaps(false);
        button.setTextSize(16);
        button.setFocusableInTouchMode(true);
        // Keep a visible controller target after touch. Move focus on down, so
        // the first tap on a different button still activates on release.
        button.setOnTouchListener((view, event) -> {
            if (event.getActionMasked() == MotionEvent.ACTION_DOWN) view.requestFocus();
            return false;
        });
        button.setGravity(Gravity.CENTER_VERTICAL | Gravity.START);
        button.setPadding(dp(16), 0, dp(16), 0);
        button.setMinimumHeight(dp(50));
        StateListDrawable states = new StateListDrawable();
        states.addState(new int[]{android.R.attr.state_pressed}, tile(true));
        states.addState(new int[]{android.R.attr.state_focused}, tile(true));
        states.addState(new int[]{}, tile(false));
        button.setBackground(states);
        button.setTextColor(getColor(R.color.hyrule_text));
        button.setOnClickListener(view -> run.run());
        actions.add(button);
        LinearLayout.LayoutParams layout = new LinearLayout.LayoutParams(-1, -2);
        layout.bottomMargin = dp(6);
        content.addView(button, layout);
    }

    private GradientDrawable tile(boolean selected) {
        GradientDrawable tile = new GradientDrawable();
        tile.setCornerRadius(dp(10));
        tile.setColor(getColor(selected ? R.color.hyrule_selected : R.color.hyrule_tile));
        if (selected) tile.setStroke(dp(2), getColor(R.color.hyrule_focus));
        return tile;
    }

    private int dp(int value) {
        return Math.round(value * getResources().getDisplayMetrics().density);
    }
}
