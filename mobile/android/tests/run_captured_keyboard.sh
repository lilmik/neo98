#!/bin/sh
# SPDX-License-Identifier: GPL-2.0-or-later
# Exercise CapturedKeyboard against minimal host fixtures with JDK 17 or later.
set -eu

tests_dir=$(CDPATH= cd -- "$(dirname -- "$0")" && pwd)
fixture="$tests_dir/captured_keyboard"
classes=$(mktemp -d)
trap 'rm -rf "$classes"' EXIT

javac=javac
java=java
if [ -n "${JAVA_HOME:-}" ]; then
    javac="$JAVA_HOME/bin/javac"
    java="$JAVA_HOME/bin/java"
fi

"$javac" -d "$classes" \
    "$fixture/android/view/KeyEvent.java" \
    "$fixture/io/flutter/embedding/android/KeyboardMap.java" \
    "$tests_dir/../app/src/main/java/org/neo98/mobile/CapturedKeyboard.java" \
    "$fixture/org/neo98/mobile/TestCapturedKeyboard.java"
"$java" -cp "$classes" org.neo98.mobile.TestCapturedKeyboard
