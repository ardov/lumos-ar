#!/usr/bin/env bash
set -euo pipefail
cd "$(dirname "$0")/.."
if [[ -z "${JAVA_HOME:-}" && -d /opt/homebrew/opt/openjdk@21 ]]; then
    export JAVA_HOME=/opt/homebrew/opt/openjdk@21
fi
if [[ -n "${JAVA_HOME:-}" ]]; then export PATH="$JAVA_HOME/bin:$PATH"; fi
mkdir -p build/check
c++ -std=c++17 tests/gestures.cpp -o build/check/gestures
build/check/gestures
src=app/src/main/java/dev/ardov/lumosar
javac --release 17 -d build/check "$src"/{LightProvider,DemoLights,Home}.java tests/LightsTest.java
java -ea -cp build/check dev.ardov.lumosar.LightsTest
