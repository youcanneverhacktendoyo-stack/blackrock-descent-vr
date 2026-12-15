#!/bin/bash
set -euo pipefail
ROOT="$(cd "$(dirname "$0")" && pwd)"
SDK="$HOME/Library/Android/sdk"
NDK="$SDK/ndk/30.0.14904198"
BUILD_TOOLS="$SDK/build-tools/36.1.0"
PLATFORM="$SDK/platforms/android-35/android.jar"
CMAKE="${CMAKE_BIN:-/opt/homebrew/bin/cmake}"
OUT="$ROOT/build"
APK_UNSIGNED="$OUT/app-unsigned.apk"
APK_ALIGNED="$OUT/app-aligned.apk"
APK_FINAL="$ROOT/dist/BlackrockDescent.apk"

mkdir -p "$OUT" "$ROOT/dist"

echo "[1/4] Native build"
NDK_ROOT="$NDK" "$CMAKE" -S "$ROOT/app/jni" -B "$OUT/native" \
  -DCMAKE_TOOLCHAIN_FILE="$NDK/build/cmake/android.toolchain.cmake" \
  -DANDROID_ABI=arm64-v8a \
  -DANDROID_PLATFORM=android-29 \
  -DCMAKE_BUILD_TYPE=RelWithDebInfo \
  -DCMAKE_C_FLAGS="-O2" \
  -DCMAKE_CXX_FLAGS="-O2" > "$OUT/cmake-configure.log" 2>&1
"$CMAKE" --build "$OUT/native" -j8 > "$OUT/native-build.log" 2>&1

echo "[2/4] Package resources and assets"
rm -rf "$OUT/apk"
mkdir -p "$OUT/apk"
"$BUILD_TOOLS/aapt2" compile --dir "$ROOT/app/res" -o "$OUT/res.zip"
"$BUILD_TOOLS/aapt2" link \
  "$OUT/res.zip" \
  -o "$APK_UNSIGNED" \
  -I "$PLATFORM" \
  --manifest "$ROOT/app/AndroidManifest.xml" \
  -A "$ROOT/app/assets" \
  --min-sdk-version 29 \
  --target-sdk-version 35 \
  --version-code 1 \
  --rename-manifest-package com.blackrock.descent \
  --version-name 1.0.0 \
  --auto-add-overlay

echo "[3/4] Add native libraries"
cd "$OUT/apk"
rm -rf lib
mkdir -p lib/arm64-v8a
cp "$OUT/native/libmtb.so" lib/arm64-v8a/
cp "$ROOT/app/libs/arm64-v8a/libopenxr_loader.so" lib/arm64-v8a/
cd "$ROOT"
(cd "$OUT/apk" && zip -q -r "$APK_UNSIGNED" lib)

"$BUILD_TOOLS/zipalign" -f -p 4 "$APK_UNSIGNED" "$APK_ALIGNED"

echo "[4/4] Sign"
"$BUILD_TOOLS/apksigner" sign \
  --ks "$HOME/.android/debug.keystore" \
  --ks-pass pass:android \
  --key-pass pass:android \
  --ks-key-alias androiddebugkey \
  --out "$APK_FINAL" \
  "$APK_ALIGNED"

"$BUILD_TOOLS/apksigner" verify "$APK_FINAL"
ls -lh "$APK_FINAL"
echo "APK: $APK_FINAL"
