#!/bin/bash
# Runs inside the ARM64 builder container. Sources are under /src, output under /out.
set -euo pipefail
: "${LIBHYBRIS_REV:?}" "${SYSVK_REV:?}" "${WSI_REV:?}" "${VKHEADERS_REV:?}" "${ANDROID_HEADERS_REV:?}"
OUT=/out
PREFIX=/usr/lib/nixbox/vulkan
DEST=$OUT$PREFIX
rm -rf "$OUT"/*

log() { printf 'nixbox-vulkan-build: %s\n' "$*"; }

log "building libhybris $LIBHYBRIS_REV"
rm -rf /tmp/libhybris
cp -a /src/libhybris /tmp/libhybris
cd /tmp/libhybris/hybris
./autogen.sh \
    --prefix=/usr \
    --libdir="$PREFIX/lib" \
    --with-android-headers=/android-headers \
    --with-default-hybris-ld-library-path=/system/lib64:/system_ext/lib64:/product/lib64:/vendor/lib64:/vendor/lib64/egl:/vendor/lib64/hw:/odm/lib64:/apex/com.android.runtime/lib64/bionic \
    --enable-arch=arm64 \
    --enable-mali-quirks \
    --enable-property-cache \
    --enable-experimental \
    --enable-debug \
    CFLAGS='-O2 -g -Wa,--noexecstack' \
    CXXFLAGS='-O2 -g -Wa,--noexecstack' \
    LDFLAGS='-Wl,-z,noexecstack' >/tmp/libhybris-configure.log 2>&1
make -C common -j"$(nproc)" >/tmp/libhybris-make.log 2>&1
make -C hardware -j"$(nproc)" >>/tmp/libhybris-make.log 2>&1
mkdir -p "$DEST/lib/libhybris/linker"
cp -a common/.libs/libhybris-common.so* "$DEST/lib/"
cp -a hardware/.libs/libhardware.so* "$DEST/lib/"
cp common/q/.libs/q.so "$DEST/lib/libhybris/linker/q.so"
# libtool's build-tree runpath is not portable; everything lives beside libhardware.so in the image.
patchelf --set-rpath '$ORIGIN' "$DEST/lib/libhardware.so.2.0.0"

log "building sysvk $SYSVK_REV"
cd /src/sysvk
gcc -shared -fPIC -O2 \
    sysvk.c \
    -o "$DEST/lib/libsysvk.so" \
    -I include \
    -I /src/Vulkan-Headers/include \
    -L /tmp/libhybris/hybris/hardware/.libs \
    -Wl,-rpath-link,/tmp/libhybris/hybris/common/.libs \
    -Wl,-rpath,'$ORIGIN' \
    -Wl,-z,nodelete \
    -lhardware

log "building Vulkan WSI layer $WSI_REV"
cmake -S /src/wsi -B /tmp/build-wsi -G Ninja \
    -DCMAKE_BUILD_TYPE=Release \
    -DCMAKE_INSTALL_PREFIX=/usr \
    -DVULKAN_CXX_INCLUDE=/src/Vulkan-Headers/include \
    -DBUILD_WSI_HEADLESS=1 \
    -DBUILD_WSI_WAYLAND=0 \
    -DBUILD_WSI_DISPLAY=0 \
    -DBUILD_WSI_X11=1 \
    -DSELECT_EXTERNAL_ALLOCATOR=dma_buf_heaps \
    -DWSIALLOC_MEMORY_HEAP_NAME=system-uncached >/tmp/wsi-configure.log 2>&1
cmake --build /tmp/build-wsi -j"$(nproc)" >/tmp/wsi-build.log 2>&1
mkdir -p "$DEST/share/vulkan/icd.d" "$OUT/usr/share/vulkan/implicit_layer.d"
install -m 755 /tmp/build-wsi/libVkLayer_window_system_integration.so "$OUT/usr/share/vulkan/implicit_layer.d/"
cp /scripts/manifests/sysvk_icd.json "$DEST/share/vulkan/icd.d/sysvk_icd.json"
cp /scripts/manifests/VkLayer_window_system_integration.json "$OUT/usr/share/vulkan/implicit_layer.d/VkLayer_window_system_integration.json"

# Keep only dynamically needed symbols; these are runtime libraries, not a debug package.
find "$DEST" "$OUT/usr/share/vulkan/implicit_layer.d" -type f \( -name '*.so' -o -name '*.so.*' \) -exec strip --strip-unneeded {} +

log "verifying ELF metadata"
for f in \
    "$DEST/lib/libsysvk.so" \
    "$DEST/lib/libhardware.so.2.0.0" \
    "$DEST/lib/libhybris-common.so.1.0.0" \
    "$DEST/lib/libhybris/linker/q.so" \
    "$OUT/usr/share/vulkan/implicit_layer.d/libVkLayer_window_system_integration.so"; do
    test -s "$f"
    rpath=$(patchelf --print-rpath "$f")
    case "$rpath" in ""|'$ORIGIN') ;; *) echo "bad RUNPATH in $f: $rpath" >&2; exit 1;; esac
done
readelf -d "$DEST/lib/libsysvk.so" | grep -q 'NODELETE'

cat > "$OUT/usr/lib/nixbox/vulkan/BUILD_INFO" <<EOF
component=nixbox-native-vulkan
status=experimental
device_libraries=loaded from the phone at runtime; none are redistributed
libhybris=$LIBHYBRIS_REV
sysvk=$SYSVK_REV
vulkan-wsi-layer=$WSI_REV
vulkan-headers=$VKHEADERS_REV
android-headers=$ANDROID_HEADERS_REV
patches=libhybris-0001-optional-raw-pthread-exit,libhybris-0002-isolate-android-static-tls,libhybris-0003-vendor-build-props-and-property-fallback,libhybris-0004-hook-bionic-locale-tls-functions,vulkan-wsi-layer-0001-link-x11-external-memory,vulkan-wsi-layer-0002-open-android-dma-heap-read-only
built_utc=$(date -u '+%Y-%m-%dT%H:%M:%SZ')
EOF
log "done"
