#!/bin/sh
# Run sh android/tests/run-adventure-store.sh with JDK 17 on PATH from the repository root.
# All compilation and synthetic storage checks use a disposable private directory.
set -eu
android=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
javac --release 17 -Xlint:all -Werror -d "$work" \
    "$android/app/src/main/java/com/danielbrownjr/pockethyrule/AdventureStore.java" \
    "$android/tests/AdventureStoreTest.java"
java -cp "$work" com.danielbrownjr.pockethyrule.AdventureStoreTest "$work"
