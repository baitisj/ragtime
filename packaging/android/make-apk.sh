#!/usr/bin/env bash
# Builds Raggety, the Android app, tests it with no phone (lint and the
# JVM's unit tests) and copies the APK to dist/ as
# Raggety-<versionName>-b<versionCode>-<commit>-arm64-debug.apk.
#
# Needs JDK 17 (JAVA_HOME) and an Android SDK (ANDROID_HOME) holding the
# platform, NDK and CMake that android/README.md pins; the Gradle wrapper
# fetches Gradle, and the first build clones OpenJPEG and sotto. The APK
# must carry libsotto and the Codec 2 it links, each a library of its own,
# or voice is missing: that is checked here. The APK is signed
# with the debug key: there is no store signing yet.
set -euo pipefail
cd "$(dirname "$0")/../.."
: "${ANDROID_HOME:?Set ANDROID_HOME to an Android SDK}"

gradle_file=android/app/build.gradle.kts
name=$(sed -n 's/^ *versionName = "\(.*\)"/\1/p' "$gradle_file")
code=$(sed -n 's/^ *versionCode = \([0-9]*\)/\1/p' "$gradle_file")
commit=$(git rev-parse --short=7 HEAD 2>/dev/null || echo nogit)

(cd android && ./gradlew --no-daemon :app:assembleDebug :app:lintDebug :app:testDebugUnitTest)

mkdir -p dist
apk=$(ls android/app/build/outputs/apk/debug/*-debug.apk | head -1)
# The native libraries, voice's two among them.
listing=$(unzip -l "$apk")
for lib in libragtime_jni.so libsotto.so libcodec2.so; do
    if ! grep -q "lib/arm64-v8a/$lib\$" <<<"$listing"; then
        echo "$apk has no lib/arm64-v8a/$lib" >&2
        exit 1
    fi
done
out="dist/Raggety-$name-b$code-$commit-arm64-debug.apk"
cp "$apk" "$out"
echo "$out"
