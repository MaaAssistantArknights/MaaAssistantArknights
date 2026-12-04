#!/usr/bin/env bash
# 构建截图代理，产物写入 resource/screencap_agent/agent.dex。
# 依赖：JDK 11+，Android SDK（platforms 与 build-tools 各至少一个版本）。
set -euo pipefail

cd "$(dirname "$0")"

SDK="${ANDROID_HOME:-${ANDROID_SDK_ROOT:-$HOME/Library/Android/sdk}}"
PLATFORM_JAR="$(ls -d "$SDK"/platforms/android-*/android.jar | sort -V | tail -n 1)"
D8="$(ls -d "$SDK"/build-tools/*/d8 | sort -V | tail -n 1)"
OUT=build
DEST=../../resource/screencap_agent

rm -rf "$OUT"
mkdir -p "$OUT/classes" "$DEST"

find src -name '*.java' -print0 | xargs -0 javac --release 11 -Xlint:-options -cp "$PLATFORM_JAR" -d "$OUT/classes"
find "$OUT/classes" -name '*.class' -print0 | xargs -0 "$D8" --release --min-api 26 --lib "$PLATFORM_JAR" --output "$OUT"

cp "$OUT/classes.dex" "$DEST/agent.dex"
echo "built $DEST/agent.dex ($(wc -c <"$DEST/agent.dex" | tr -d ' ') bytes)"
