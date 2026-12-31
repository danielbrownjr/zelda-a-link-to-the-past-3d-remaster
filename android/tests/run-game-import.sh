#!/bin/sh
# From the repository root, run sh android/tests/run-game-import.sh with JDK 17 on PATH.
# Compiles the production transaction and host tests into an isolated temporary directory.
set -eu
android=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
javac --release 17 -Xlint:all -Werror -d "$work" \
    "$android/app/src/main/java/com/danielbrownjr/pockethyrule/GameImport.java" \
    "$android/tests/GameImportTest.java"
java -cp "$work" com.danielbrownjr.pockethyrule.GameImportTest "$work"
