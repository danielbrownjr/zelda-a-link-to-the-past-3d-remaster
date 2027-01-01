#!/bin/sh
# Inspect a local ARM64 debug APK on Linux. Pass the reference alpha.5.5 APK as the
# second argument to check update signing continuity. CI uses a disposable key.
set -eu
if [ "$#" -lt 1 ] || [ "$#" -gt 2 ]; then
    echo "Usage: $0 candidate.apk [reference-alpha.5.5.apk]" >&2
    exit 2
fi
: "${ANDROID_HOME:?Set ANDROID_HOME to the pinned Android SDK}"
: "${JAVA_HOME:?Set JAVA_HOME to the JDK 17 installation}"
export PATH="$JAVA_HOME/bin:$PATH"
exec python3 -B "$(dirname "$0")/tests/verify-apk.py" "$@"
