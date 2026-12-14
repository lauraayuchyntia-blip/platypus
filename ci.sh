#!/usr/bin/env bash
# Dijalankan oleh GitHub Actions. Menyiapkan + membangun APK, dan menulis error penting
# sebagai anotasi (terlihat di halaman run tanpa perlu login).
cd "$(dirname "$0")" || exit 1

annotate() {
  grep -nE "error:|What went wrong|FAILED|Execution failed|Android NDK:|fatal error|undefined reference|No such file|Could not|not found|cannot find|BUILD FAILED|Unsupported|incompatible" "$1" \
    | head -10 | cut -c1-300 | sed 's/%/%25/g' \
    | while IFS= read -r line; do echo "::error::$line"; done
}

yes | "$ANDROID_HOME/cmdline-tools/latest/bin/sdkmanager" --licenses > /dev/null 2>&1

bash prepare_android.sh 2>&1 | tee prepare.log
rc=${PIPESTATUS[0]}
if [ "$rc" -ne 0 ]; then annotate prepare.log; exit "$rc"; fi

cd build/android || exit 1
chmod +x gradlew 2>/dev/null
./gradlew assembleDebug --no-daemon --stacktrace 2>&1 | tee ../gradle.log
rc=${PIPESTATUS[0]}
if [ "$rc" -ne 0 ]; then annotate ../gradle.log; fi
exit "$rc"
