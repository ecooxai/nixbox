#!/bin/bash
# Builds libvirgl.so, the program that draws for Linux with Android's OpenGL (phones without a Qualcomm GPU). No NDK: Android's headers and the
# phone's libraries. Sources: $NIX_WORK/dl/{libepoxy,virglrenderer}
set -euo pipefail; cd "$(dirname "$0")"; H=$PWD; W=${NIX_WORK:-$HOME/nixbox-work}; A=${AOSP:-$HOME/droidbox-work/aosp}; S=$W/build/android-sys; C=$A/bionic/libc; mkdir -p "$W/dl" "$S/usr/include" "$S/usr/lib/pkgconfig"
get() { [ -d "$W/dl/$1" ] || { git init -q "$W/dl/$1"; git -C "$W/dl/$1" fetch -q --depth 1 "$2" "$3"; git -C "$W/dl/$1" checkout -q FETCH_HEAD; }; }
get libepoxy https://github.com/anholt/libepoxy.git d1f952c4565c389d82fd1657153e84e050f35b27; get virglrenderer https://gitlab.freedesktop.org/virgl/virglrenderer.git 605ec0aa315efe8d703a391f81de7b627c7bf986
grep -q "or with_host_android$" "$W/dl/virglrenderer/meson.build" || patch -s -d "$W/dl/virglrenderer" -p1 < android-egl.patch      # it knows EGL without GBM only on Windows
for d in "$C"/include "$C"/kernel/uapi "$C"/kernel/android/uapi "$C"/kernel/uapi/asm-arm64 "$A"/frameworks_native/{include,opengl/include,libs/nativewindow/include,libs/arect/include} "$A"/system_logging/liblog/include; do cp -r "$d/." "$S/usr/include/"; done
cp "$W"/phonelibs/*.so "$S/usr/lib/"; I=$(clang-15 -print-resource-dir)/include
cat > "$W/build/android.ini" <<X
[binaries]
c = ['clang-15','--target=aarch64-linux-android33','--sysroot=$S','-nostdinc','-isystem','$I','-isystem','$S/usr/include','-Wno-availability','-mno-outline-atomics']
ar = 'llvm-ar-15'
strip = 'llvm-strip-15'
pkg-config = 'pkg-config'
[built-in options]
c_link_args = ['-fuse-ld=lld-15','-nostdlib','-L$S/usr/lib','-lc','-lm','-ldl','-Wl,--allow-shlib-undefined']
[properties]
pkg_config_libdir = '$S/usr/lib/pkgconfig'
needs_exe_wrapper = true
[host_machine]
system='android'
cpu_family='aarch64'
cpu='aarch64'
endian='little'
X
O=(--cross-file "$W/build/android.ini" --prefix="$S/usr" --libdir=lib --default-library=static --buildtype=release)
cd "$W/build"; [ -e and-epoxy/build.ninja ] || meson setup and-epoxy ../dl/libepoxy "${O[@]}" -Dglx=no -Dx11=false -Degl=yes -Dtests=false >/dev/null; ninja -C and-epoxy install >/dev/null
[ -e and-virgl/build.ninja ] || meson setup and-virgl ../dl/virglrenderer "${O[@]}" -Dplatforms=egl -Dtests=false >/dev/null
V=and-virgl; ninja -C $V vtest/libvtest.a src/libvirglrenderer.a src/libvirgl.a src/mesa/libmesa.a src/gallium/libgallium.a >/dev/null
clang-15 --target=aarch64-linux-android33 --sysroot="$S" -nostdinc -isystem "$I" -isystem "$S/usr/include" -Wno-availability -Wall -O2 -fPIE -pie -s -nostdlib -fuse-ld=lld-15 -Wl,-dynamic-linker,/system/bin/linker64 -Wl,-z,max-page-size=16384 -Wl,-z,common-page-size=16384 -Wl,-z,separate-loadable-segments -Wl,--gc-sections \
  -Wl,--allow-shlib-undefined -o "$W/out/libvirgl.so" "$H/main.c" -Wl,--start-group $V/vtest/libvtest.a $V/src/{libvirglrenderer.a,libvirgl.a,mesa/libmesa.a,gallium/libgallium.a} "$S/usr/lib/libepoxy.a" -Wl,--end-group -L"$S/usr/lib" -lEGL -lGLESv2 -llog -lnativewindow -lm -ldl -lc
ls -l "$W/out/libvirgl.so"
