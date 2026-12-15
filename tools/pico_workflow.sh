#!/bin/bash
set -euo pipefail
ROOT="$(cd "$(dirname "$0")/.." && pwd)"
BLENDER="${BLENDER_BIN:-/Applications/Blender.app/Contents/MacOS/Blender}"
APK="$ROOT/dist/BlackrockDescent.apk"
PKG="com.blackrock.descent"
ACT="android.app.NativeActivity"

usage() {
  cat <<EOF
Blackrock Descent · PICO CLI & Blender Workflow
Usage: $0 <command>
  art        Rebuild bike.glb and world.glb using local Blender
  build      Build and sign BlackrockDescent.apk
  all        Rebuild Blender art + APK
  doctor     Run pico-cli environment & device diagnostics
  deploy     Install and launch APK on connected PICO device/emulator via pico-cli
  screenshot Capture a screenshot from the PICO target via pico-cli
  logs       Stream Blackrock logcat via pico-cli
  perf       Record a 10s performance trace via pico-cli
  update-cli Check for and install latest pico-cli
EOF
}

cmd="${1:-help}"
case "$cmd" in
  art)
    HOME=/tmp "$BLENDER" --background --factory-startup --python "$ROOT/art/bikegen.py"
    HOME=/tmp "$BLENDER" --background --factory-startup --python "$ROOT/art/worldgen.py"
    ;;
  build)
    "$ROOT/build.sh"
    ;;
  all)
    HOME=/tmp "$BLENDER" --background --factory-startup --python "$ROOT/art/bikegen.py"
    HOME=/tmp "$BLENDER" --background --factory-startup --python "$ROOT/art/worldgen.py"
    "$ROOT/build.sh"
    ;;
  doctor)
    pico-cli doctor
    ;;
  deploy)
    pico-cli app install "$APK"
    pico-cli app launch "$PKG"
    ;;
  screenshot)
    mkdir -p "$ROOT/dist/captures"
    pico-cli capture screenshot -o "$ROOT/dist/captures/capture_$(date +%Y%m%d_%H%M%S).png"
    ;;
  logs)
    pico-cli log --filter "BlackrockMain|BlackrockGame|BlackrockRender|BlackrockAudio|BlackrockTrack"
    ;;
  perf)
    mkdir -p "$ROOT/dist/perf"
    pico-cli perf record --duration 10 -o "$ROOT/dist/perf/trace_$(date +%Y%m%d_%H%M%S).perfetto-trace"
    ;;
  update-cli)
    pico-cli update
    ;;
  *)
    usage
    ;;
esac
