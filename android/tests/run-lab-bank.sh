#!/bin/sh
# JDK 17. Run from the checkout root. Optional argument is the private QA-01
# kit's profiles directory. No game files are required for the negative cases.
set -eu
test "$#" -le 1
work=$(mktemp -d)
trap 'rm -rf -- "$work"' EXIT
src=android/app/src/main/java/com/danielbrownjr/pockethyrule
javac --release 17 -Xlint:all -Werror -d "$work" "$src/AdventureStore.java" "$src/LabBank.java" android/tests/LabBankTest.java
java -cp "$work" com.danielbrownjr.pockethyrule.LabBankTest "$work" "$@"
