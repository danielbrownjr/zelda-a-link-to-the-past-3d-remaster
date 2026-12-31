package com.danielbrownjr.pockethyrule;

import android.content.Context;
import java.io.File;
import java.io.FileInputStream;
import java.io.IOException;
import java.nio.charset.StandardCharsets;

final class AppStorage {
    enum AssetStatus { CHECKING, MISSING, INVALID, READY, UNAVAILABLE }

    private final File engineRoot;

    AppStorage(Context context) {
        engineRoot = new File(context.getFilesDir(), "engine");
    }

    AssetStatus validate() {
        File asset = new File(engineRoot, "zelda3_assets.dat");
        if (!asset.exists()) return AssetStatus.MISSING;
        try {
            System.loadLibrary("pocket_hyrule");
            return switch (validateAssets(asset.getAbsolutePath())) {
                case 0 -> AssetStatus.MISSING;
                case 1 -> AssetStatus.INVALID;
                case 2 -> AssetStatus.READY;
                default -> AssetStatus.UNAVAILABLE;
            };
        } catch (LinkageError error) {
            return AssetStatus.UNAVAILABLE;
        }
    }

    boolean hasSave() {
        return new File(engineRoot, "saves/sram.dat").isFile();
    }

    String lastSession() {
        File log = new File(engineRoot, "logs/last-session.txt");
        if (!log.isFile()) return "No native session recorded.";
        try (FileInputStream stream = new FileInputStream(log)) {
            byte[] bytes = new byte[8704];
            int length = 0, count;
            while (length < bytes.length &&
                    (count = stream.read(bytes, length, bytes.length - length)) > 0) {
                length += count;
            }
            return length > 0 ? new String(bytes, 0, length, StandardCharsets.UTF_8).trim()
                              : "No native events recorded.";
        } catch (IOException error) {
            return "The last session could not be read.";
        }
    }

    private static native int validateAssets(String absolutePath);
}
