#!/usr/bin/env bash
# Menyiapkan proyek Gradle Android dari template resmi SDL2 + sumber kita.
# Hasil: build/android (siap dibangun dengan ./gradlew assembleDebug)
set -euo pipefail

SDL_TAG="${SDL_TAG:-release-2.30.9}"
APP_ID="${APP_ID:-com.platypus.port}"
ROOT="$(cd "$(dirname "$0")" && pwd)"
BUILD="$ROOT/build/android"

rm -rf "$ROOT/build"
mkdir -p "$ROOT/build"

git clone --depth 1 --branch "$SDL_TAG" https://github.com/libsdl-org/SDL.git "$ROOT/build/SDL"
rm -rf "$ROOT/build/SDL/.git"

cp -r "$ROOT/build/SDL/android-project" "$BUILD"
rm -rf "$BUILD/app/jni/SDL"
cp -r "$ROOT/build/SDL" "$BUILD/app/jni/SDL"

SRC="$BUILD/app/jni/src"
mkdir -p "$SRC"
rm -f "$SRC"/*.c "$SRC"/*.cpp
cp "$ROOT"/*.cpp "$ROOT"/*.h "$SRC/"
cp "$ROOT/app_CMakeLists.txt" "$SRC/CMakeLists.txt"
cp "$ROOT/app_Android.mk" "$SRC/Android.mk"
curl -fsSL -o "$SRC/stb_vorbis.c" https://raw.githubusercontent.com/nothings/stb/master/stb_vorbis.c


# Template SDL tidak menautkan libc++; kode kita memakai std::string dkk.
APPMK="$BUILD/app/jni/Application.mk"
touch "$APPMK"
printf '\nAPP_STL := c++_static\n' >> "$APPMK"
echo "== Application.mk =="
cat "$APPMK"

GRADLE="$BUILD/app/build.gradle"
MANIFEST="$BUILD/app/src/main/AndroidManifest.xml"
STRINGS="$BUILD/app/src/main/res/values/strings.xml"

# Package id, nama app, ABI (HP target: ARM 32/64-bit), layar landscape, OpenGL ES 3.0
sed -i -E "s/applicationId ['\"]org\.libsdl\.app['\"]/applicationId \"$APP_ID\"/" "$GRADLE"
sed -i -E "s/abiFilters .*/abiFilters 'armeabi-v7a', 'arm64-v8a'/" "$GRADLE"
sed -i -E 's|<string name="app_name">.*</string>|<string name="app_name">Platypus</string>|' "$STRINGS"
sed -i -E 's/android:screenOrientation="[A-Za-z]+"/android:screenOrientation="sensorLandscape"/' "$MANIFEST"
sed -i 's/0x00020000/0x00030000/' "$MANIFEST"
sed -i 's|<application|<uses-permission android:name="android.permission.READ_EXTERNAL_STORAGE" />\n    <application android:requestLegacyExternalStorage="true"|' "$MANIFEST"

echo "== Template =="
grep -n "ndkBuild\|cmake\|Android.mk\|CMakeLists" "$GRADLE" || true
ls "$BUILD" "$BUILD/app/jni" || true
echo "== Hasil patch =="
grep -n "applicationId\|abiFilters" "$GRADLE" || true
grep -n "screenOrientation\|glEsVersion" "$MANIFEST" || true
echo "Siap: $BUILD"
