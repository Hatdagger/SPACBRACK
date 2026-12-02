#!/bin/sh
# Assemble the Android Studio / Gradle project for the APK in build-android/.
#   sh port/android/make_project.sh [SDL2 source folder]
# Needs python3 with pillow numpy scipy, ffmpeg (for the Ogg music), curl.
# Then: cd build-android && ./gradlew assembleRelease
set -e
cd "$(dirname "$0")/../.."
SDLV=2.30.9
SDL=${1:-}
if [ -z "$SDL" ]; then
  mkdir -p build-dl
  [ -d build-dl/SDL2-$SDLV ] || curl -sSL https://github.com/libsdl-org/SDL/releases/download/release-$SDLV/SDL2-$SDLV.tar.gz | tar xz -C build-dl
  SDL=build-dl/SDL2-$SDLV
fi
python3 tools/make_art.py
[ -f src/assets/cdda/track02_title.wav ] || python3 tools/make_audio.py
python3 port/pack_assets.py

P=build-android
rm -rf $P
cp -r "$SDL/android-project" $P
rm -rf $P/app/jni/src
mkdir -p $P/app/jni/src
cp -r "$SDL" $P/app/jni/SDL
sh port/gather.sh $P/app/jni/src
cp port/android/Android.mk $P/app/jni/src/Android.mk
cp port/android/build.gradle $P/app/build.gradle
cp port/android/spacbrack.keystore $P/spacbrack.keystore
sed -i 's/APP_ABI := .*/APP_ABI := armeabi-v7a arm64-v8a x86_64/' $P/app/jni/Application.mk || true
sed -i 's|<string name="app_name">.*</string>|<string name="app_name">SPACBRACK</string>|' $P/app/src/main/res/values/strings.xml
# landscape, keep the screen on
sed -i 's|android:name="SDLActivity"|android:name="SDLActivity"\n            android:screenOrientation="sensorLandscape"|' $P/app/src/main/AndroidManifest.xml
python3 port/android/make_icon.py $P/app/src/main/res

A=$P/app/src/main/assets
mkdir -p $A/sfx $A/music
cp src/assets/sfx/*.wav $A/sfx/
for f in src/assets/cdda/track0*.wav; do
  n=$(basename "$f" | cut -c6-7)
  ffmpeg -loglevel error -y -i "$f" -c:a libvorbis -q:a 4 "$A/music/track$n.ogg"
done
chmod +x $P/gradlew
echo "project in $P"
