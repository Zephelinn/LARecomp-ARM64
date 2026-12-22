#!/bin/bash
# stage-android-prebuilt.sh: the Android part of the kit, from a finished Release build (build-sdk-android.sh +
# build-larecomp-android.sh with -DLARECOMP_GPU=ON). Runs on the Linux build host inside the build container.
# Output: $OUT/android/{lib,include,template.apk}. Nothing in it comes from the game: the recompiled code
# (CMakeFiles/larecomp_recomp.dir) and main.cpp (which includes it) are left out; the kit compiles those on the
# player's machine.
set -euo pipefail
L=${LARECOMP_ANDROID_ROOT:-$HOME/larecomp-android}
B=${BUILD_DIR:-$L/build/larecomp-android-release}
I=$L/install/sdk-android-release
OUT=${1:?usage: stage-android-prebuilt.sh <out dir> [icon dir]}
ICON_DIR=${2:-$L/icon-public}
NDK=${NDK:-$L/android-ndk-r30}/toolchains/llvm/prebuilt/linux-x86_64
A=${ANDROID_TOOLS:-$L/android}; SDK=$A/sdk; BT=$SDK/build-tools/35.0.0; JAR=$SDK/platforms/android-35/android.jar
SRC=$L/LARecomp/android
SDLJ=$L/sdk/thirdparty/sdl3/android-project/app/src/main/java
VERSION_CODE=${VERSION_CODE:-2}; VERSION_NAME=${VERSION_NAME:-0.2-kit}
rm -rf "$OUT/android"; mkdir -p "$OUT/android/lib" "$OUT/android/include"
W=$(mktemp -d "$OUT/apkwork.XXXX")

# 1. LARecomp's own code (everything linked into libmain.so except the recompiled code and main.cpp)
( cd $B && find CMakeFiles/larecomp.dir src/gpu/CMakeFiles/larecomp_gpu.dir -name '*.o' ! -path '*/src/main.cpp.o' \
    | sort > $W/objs.txt )
grep -q larecomp_recomp $W/objs.txt && { echo "recompiled objects in the list"; exit 1; }
( cd $B && $NDK/bin/llvm-ar qcs "$OUT/android/lib/liblarecomp_app.a" $(cat $W/objs.txt) )
echo "liblarecomp_app.a: $(wc -l < $W/objs.txt) objects"
cp $B/thirdparty/plume/libplume.a $B/adrenotools/libadrenotools.a $B/adrenotools/lib/linkernsbypass/liblinkernsbypass.a \
   $I/lib/libspdlog.a $I/lib/libfmt.a $I/lib/libSDL3.a "$OUT/android/lib/"
$NDK/bin/llvm-strip --strip-unneeded -o "$OUT/android/lib/librexruntime.so" $I/lib/librexruntime.so
for a in "$OUT"/android/lib/*.a; do $NDK/bin/llvm-strip --strip-debug "$a"; done  # debug info only; symbols stay
cp -r $I/include/. "$OUT/android/include/"

# 2. the template APK: manifest, icon, licences, dex, the SDK runtime libraries; no libmain.so, no libc++_shared.so
# (the kit adds both), unsigned (the kit signs with the player's own key)
mkdir -p $W/classes $W/dex $W/gen/org/larecomp/android $W/pkg/lib/arm64-v8a $W/assets/licenses $W/res/mipmap-xxxhdpi \
         $W/res/mipmap-anydpi-v26
cat > $W/gen/org/larecomp/android/BuildConfigNames.java <<EOT
package org.larecomp.android;
final class BuildConfigNames {
    static final String RUNTIME = "rexruntime";
}
EOT
find $SDLJ $SRC/java $W/gen -name "*.java" > $W/sources.txt
javac -nowarn -source 8 -target 8 -bootclasspath $JAR -d $W/classes @$W/sources.txt 2> $W/javac.log
$BT/d8 --release --min-api 30 --lib $JAR --output $W/dex $(find $W/classes -name "*.class") > $W/d8.log 2>&1
cp $L/sdk/LICENSE $W/assets/licenses/rexglue-sdk.txt
cp $L/sdk/thirdparty/sdl3/LICENSE.txt $W/assets/licenses/sdl3.txt
cp $L/LARecomp/thirdparty/sgsr1/LICENSE.txt $W/assets/licenses/sgsr1.txt
cp $ICON_DIR/icon-192.png $W/res/mipmap-xxxhdpi/ic_launcher.png
cp $ICON_DIR/icon-bg-432.png $W/res/mipmap-xxxhdpi/ic_launcher_background.png
cp $ICON_DIR/icon-fg-432.png $W/res/mipmap-xxxhdpi/ic_launcher_foreground.png
cat > $W/res/mipmap-anydpi-v26/ic_launcher.xml <<EOT
<?xml version="1.0" encoding="utf-8"?>
<adaptive-icon xmlns:android="http://schemas.android.com/apk/res/android">
    <background android:drawable="@mipmap/ic_launcher_background" />
    <foreground android:drawable="@mipmap/ic_launcher_foreground" />
</adaptive-icon>
EOT
$BT/aapt2 compile --dir $W/res -o $W/res.zip > $W/aapt2-compile.log 2>&1
sed -e 's#<application#<application android:icon="@mipmap/ic_launcher"#' \
    -e "s#android:versionCode=\"[0-9]*\"#android:versionCode=\"$VERSION_CODE\"#" \
    -e "s#android:versionName=\"[^\"]*\"#android:versionName=\"$VERSION_NAME\"#" \
    $SRC/AndroidManifest.xml > $W/AndroidManifest.xml
$BT/aapt2 link -o $W/base.apk --manifest $W/AndroidManifest.xml -I $JAR $W/res.zip -A $W/assets > $W/aapt2.log 2>&1
cp "$OUT/android/lib/librexruntime.so" $W/pkg/lib/arm64-v8a/
$NDK/bin/llvm-strip --strip-unneeded -o $W/pkg/lib/arm64-v8a/librexgpu-xenos.so $I/lib/librexgpu-xenos.so
for f in $B/adrenotools/src/hook/lib*.so; do
  $NDK/bin/llvm-strip --strip-unneeded -o $W/pkg/lib/arm64-v8a/$(basename $f) $f
done
cp $W/dex/classes.dex $W/pkg/
(cd $W/pkg && zip -q -0 -r ../base.apk lib && zip -q -r ../base.apk classes.dex)
cp $W/base.apk "$OUT/android/template.apk"
unzip -l "$OUT/android/template.apk"
rm -rf $W
du -sh "$OUT/android"/*
