#!/bin/sh
# From repo root, with JDK 17 on PATH, run sh android/tests/run-character-sprites.sh.
# All host tests use isolated temporary files. Optionally set HYRULE_TEST_ZSPR to
# a private .zspr file and HYRULE_TEST_ZSPR_SHA256 to its expected lowercase digest.
# Set EXPORT_SPRITES to a new or empty private directory
# to retain the two installed fixtures for native tests (requires HYRULE_TEST_ZSPR).
set -eu
umask 077
android=$(CDPATH= cd -- "$(dirname -- "$0")/.." && pwd)
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
javac --release 17 -Xlint:all -Werror -d "$work" \
    "$android/app/src/main/java/com/danielbrownjr/pockethyrule/CharacterSprites.java" \
    "$android/app/src/test/java/com/danielbrownjr/pockethyrule/ZsprFixture.java" \
    "$android/tests/CharacterSpritesTest.java"
java -cp "$work" com.danielbrownjr.pockethyrule.CharacterSpritesTest "$work"
