#!/bin/sh
# JDK 17 host tests for the on-disk protocol and two independent JVMs.
# Run sh android/tests/run-touch-config.sh from the repository root.
# Use temporary files only. The Robolectric suite also exercises real Android rectangles.
set -eu
umask 077
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
java=android/app/src/main/java/com/danielbrownjr/pockethyrule
cat > "$work/Rect.java" <<'EOF_RECT'
package android.graphics;
public final class Rect {
    public int left, top, right, bottom;
    public Rect(Rect r) { this(r.left, r.top, r.right, r.bottom); }
    public Rect(int l, int t, int r, int b) { left = l; top = t; right = r; bottom = b; }
}
EOF_RECT
javac --release 17 -Xlint:all -Werror -d "$work" "$work/Rect.java" \
    "$java/TouchConfig.java" "$java/TouchStore.java" "$java/TouchGeometry.java" \
    android/tests/TouchConfigHost.java
java -ea -cp "$work" com.danielbrownjr.pockethyrule.TouchConfigHost "$work"
