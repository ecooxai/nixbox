#!/bin/bash
# Builds the APK without Gradle, SDK or NDK: aapt2, javac, D8, apksigner; clang against Android's own headers and the phone's libraries.
# BETA=1 makes NixBox-beta.apk, an app of its own (org.nixbox.beta) that installs beside NixBox; DEV=1 NixBox-dev.apk (org.nixbox.dev), to try things without touching either.
# ROOTFS=1 puts the root file system in; without it the app takes files/rootfs.tar.zst from its own storage (run-as) or Android/data.
set -euo pipefail
cd "$(dirname "$0")"; W=${NIX_WORK:-$HOME/nixbox-work}; A=${AOSP:-$HOME/droidbox-work/aosp}; J=$W/sdk/android-all.jar; V=${DEV:+dev}; V=${V:-${BETA:+beta}}; N=NixBox${V:+-$V}; B=$W/build/apk${V:+-$V}; L=$B/lib/arm64-v8a
rm -rf "$B"; mkdir -p "$B"/{gen,classes,dex,res,jni} "$L"
cp "$(dirname "$(readlink -f "$(which javac)")")/../include/jni.h" "$B/jni/"; printf '#pragma once\n#include <stdint.h>\n#define JNIEXPORT __attribute__((visibility("default")))\n#define JNIIMPORT\n#define JNICALL\ntypedef int jint; typedef int64_t jlong; typedef signed char jbyte;\n' > "$B/jni/jni_md.h"
C=$A/bionic/libc
clang-15 --target=aarch64-linux-android33 -O2 -mno-outline-atomics -fPIC -shared -s -fuse-ld=lld-15 -nostdlib -Wall -Wno-unused-parameter -Wno-availability -nostdinc -isystem "$(clang-15 -print-resource-dir)/include" \
  -isystem "$C/include" -isystem "$C/kernel/uapi" -isystem "$C/kernel/uapi/asm-arm64" -isystem "$C/kernel/android/uapi" -I "$A/frameworks_native/include" -I "$A/frameworks_native/libs/nativewindow/include" -I "$A/frameworks_native/libs/arect/include" -I "$A/system_logging/liblog/include" -I "$B/jni" \
  -Wl,-z,max-page-size=16384 -Wl,-z,common-page-size=16384 -Wl,-z,separate-loadable-segments -Wl,-soname,libnbdisplay.so -Wl,--allow-shlib-undefined -o "$L/libnbdisplay.so" native/*.c "$W/phonelibs/"{libandroid,libnativewindow,liblog,libc}.so &
CP=$!
"$W/sdk/aapt2d/aapt2" compile --dir res -o "$B/res.zip"
cp AndroidManifest.xml "$B/"; P=(); [ -z "$V" ] || { sed -i "s/\"org.nixbox.clip\"/\"org.nixbox.$V.clip\"/; s/android:label=\"NixBox\"/android:label=\"NixBox ${V^}\"/" "$B/AndroidManifest.xml"; P=(--rename-manifest-package "org.nixbox.$V"); }
"$W/sdk/aapt2d/aapt2" link "${P[@]}" -o "$B/base.apk" -I "$J" --manifest "$B/AndroidManifest.xml" --java "$B/gen" --debug-mode "$B/res.zip"
javac --release 17 -nowarn -Xlint:-options -classpath "$W/sdk/android-17.jar" -d "$B/classes" $(find src "$B/gen" -name '*.java')
java -cp "$W/sdk/r8.jar" com.android.tools.r8.D8 --release --min-api 33 --lib "$J" --output "$B/dex" $(find "$B/classes" -name '*.class')
wait $CP; cp "$W/out/libnixbox.so" "$W/out/libunpack.so" "$W/out/libvirgl.so" "$L/"
cp "$B/base.apk" "$B/un.apk"; (cd "$B/dex" && zip -qX ../un.apk classes.dex); (cd "$B" && zip -qX0rD un.apk lib)   # stored + 16KB aligned: no compression, no directory entries (apksigner would remove them)
if [ -n "${ROOTFS:-}" ]; then mkdir -p "$B/assets"; ln "$W/out/rootfs.tar.zst" "$B/assets/" 2>/dev/null || cp "$W/out/rootfs.tar.zst" "$B/assets/"; (cd "$B" && zip -qX0 un.apk assets/rootfs.tar.zst); fi
python3 -I align.py "$B/un.apk" "$B/al.apk"
[ -e "$W/debug.keystore" ] || keytool -genkeypair -keystore "$W/debug.keystore" -storepass android -keypass android -alias nixbox -keyalg RSA -keysize 2048 -validity 10000 -dname CN=NixBox >/dev/null 2>&1
apksigner sign --ks "$W/debug.keystore" --ks-pass pass:android --out "$W/out/$N.apk" "$B/al.apk"; ls -lh "$W/out/$N.apk"
