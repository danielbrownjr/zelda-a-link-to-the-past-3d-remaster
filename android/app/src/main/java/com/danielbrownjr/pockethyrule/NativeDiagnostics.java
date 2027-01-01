package com.danielbrownjr.pockethyrule;

/** Read-only snapshots. No renderer or SDL calls are made from this thread. */
final class NativeDiagnostics {
    private NativeDiagnostics() {}

    static native void enable(boolean active);
    static native long sessionMillis();
    static native void resetTimeline();
    static native String poll(boolean finish);
}
