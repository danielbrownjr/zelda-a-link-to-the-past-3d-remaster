#!/bin/sh
# Linux, JDK 17 and a C17 compiler. Run at the repository root.
# This probe loads the production JNI bindings into a host JVM, without SDL or a device.
set -eu
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
jdk=${JAVA_HOME:-$(dirname "$(dirname "$(readlink -f "$(command -v javac)")")")}
cat > "$work/fixture.c" <<'C'
#include <jni.h>
#include "src/qualification.h"

JNIEXPORT void JNICALL Java_com_danielbrownjr_pockethyrule_Bridge_start(JNIEnv *env, jclass type) {
  Qual_Start();
  Qual_Graphics("OpenGL ES 3.0", "fixture", "synthetic", true, true, 2, 2, 2048);
  Qual_SwapPolicy(1, true);
  Qual_Audio("off");
}

JNIEXPORT void JNICALL Java_com_danielbrownjr_pockethyrule_Bridge_steps(JNIEnv *env, jclass type) {
  for (int i = 0; i < 80; ++i) {
    Qual_BeginStep(kQualPlay);
    Qual_EndSimulation(kQualPlay);
    Qual_BeginRender();
    Qual_BeforeSwap();
    Qual_AfterSwap();
    Qual_EndStep();
  }
}
C
cat > "$work/Bridge.java" <<'JAVA'
package com.danielbrownjr.pockethyrule;
final class Bridge {
    private static native void start();
    private static native void steps();
    public static void main(String[] args) {
        System.load(args[0]);
        start();
        steps();
        System.out.println(NativeDiagnostics.poll(false));
        long before = NativeDiagnostics.sessionMillis();
        NativeDiagnostics.enable(true);
        steps();
        System.out.println(NativeDiagnostics.poll(false));
        System.out.println(NativeDiagnostics.poll(true));
        if (NativeDiagnostics.sessionMillis() < before) throw new AssertionError();
        NativeDiagnostics.enable(false);
        steps();
        System.out.println(NativeDiagnostics.poll(false));
    }
}
JAVA
cc -std=c17 -pthread -shared -fPIC -O2 -I. -I"$jdk/include" -I"$jdk/include/linux" \
    src/pacing.c src/qualification.c android/app/src/main/cpp/diagnostics.c "$work/fixture.c" -o "$work/probe.so"
"$jdk/bin/javac" -d "$work" android/app/src/main/java/com/danielbrownjr/pockethyrule/NativeDiagnostics.java "$work/Bridge.java"
"$jdk/bin/java" -Xcheck:jni -cp "$work" com.danielbrownjr.pockethyrule.Bridge "$work/probe.so" > "$work/actual"
python3 - "$work/actual" <<'PY'
import json, sys
if not __debug__:
    raise SystemExit("Run with assertions enabled")
with open(sys.argv[1]) as source:
    before, live, stop, after = map(json.loads, source)
assert all(p['live'] is None and not p['windows'] and not p['history_ms'] for p in (before, after))
assert live['live']['presented'] == live['live']['steps'] == 80
assert live['live']['intervals'] == 79 and live['gpu']['renderer'] == 'synthetic'
assert len(live['history_ms']) == 32 and all(ms >= 0 for ms in live['history_ms'])
assert stop['windows'] == [live['live']] and stop['live'] is None and stop['history_ms'] == []
print('PASS host JVM -Xcheck:jni enable, session clock, live snapshot, bounded history, seal and disable')
PY
