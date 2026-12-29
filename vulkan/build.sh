#!/bin/bash
# Builds the experimental native Vulkan bridge for Mali phones:
#   libhybris (patched) + sysvk ICD + Vulkan WSI layer (X11 DRI3 / DMA-BUF).
# Result: $NIX_WORK/out/vulkan/ (usr/lib/nixbox/vulkan/...), copied into the image by rootfs/finish.sh.
# No Android or vendor .so is downloaded or packaged: the bridge opens the phone's own libraries at run time.
# Needs Docker with qemu-user binfmt for linux/arm64. Run with sudo if your user is not in the docker group.
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd)
W=${NIX_WORK:-$HOME/nixbox-work}
B=$W/build/nixbox-vulkan; S=$B/src; D=$W/dl/vulkan-src; STAGE=$B/stage
O=$W/out/vulkan
LIBHYBRIS_REV=7079712a42ea2754adf747e70c6cc75764c8596e
SYSVK_REV=23ecd775ed6fe06bb5ac0063b5f981f70c543c67
WSI_REV=e2e9eaac5494f26d16928471e190057fb6eb18fb
VKHEADERS_REV=e3b1eec08173d6b825cd3ac88c885a63b621504a
ANDROID_HEADERS_REV=a6261c5cce8e945868b68318e867e382dea4bffd
IMAGE=nixbox-vulkan-builder
mkdir -p "$B" "$S" "$D" "$W/out"

fetch() {
    local name=$1 url=$2 rev=$3
    local dir=$D/$name
    if [ ! -d "$dir/.git" ]; then
        mkdir -p "$dir"; git -C "$dir" init -q; git -C "$dir" remote add origin "$url" 2>/dev/null || true
    fi
    if ! git -C "$dir" cat-file -e "$rev^{commit}" 2>/dev/null; then
        git -C "$dir" fetch -q --depth 1 origin "$rev"
    fi
    git -C "$dir" cat-file -e "$rev^{commit}"
}
fetch libhybris https://github.com/libhybris/libhybris.git "$LIBHYBRIS_REV"
fetch sysvk https://github.com/xMeM/sysvk.git "$SYSVK_REV"
fetch wsi https://github.com/ginkage/vulkan-wsi-layer.git "$WSI_REV"
fetch Vulkan-Headers https://github.com/KhronosGroup/Vulkan-Headers.git "$VKHEADERS_REV"
fetch android-headers-30 https://github.com/Linux-on-droid/android-headers-30.git "$ANDROID_HEADERS_REV"

extract() {
    local name=$1 rev=$2 dest=$S/$1
    rm -rf "$dest"; mkdir -p "$dest"
    git -C "$D/$name" archive "$rev" | tar -x -C "$dest"
}
extract libhybris "$LIBHYBRIS_REV"
extract sysvk "$SYSVK_REV"
extract wsi "$WSI_REV"
extract Vulkan-Headers "$VKHEADERS_REV"

for p in "$HERE"/patches/libhybris-*.patch; do
    (cd "$S/libhybris" && git apply "$p")
done
for p in "$HERE"/patches/vulkan-wsi-layer-*.patch; do
    (cd "$S/wsi" && git apply "$p")
done

if ! docker image inspect "$IMAGE" >/dev/null 2>&1; then
    echo "creating $IMAGE (ARM64 Debian trixie build dependencies)"
    docker rm -f nixbox-vulkan-builder-tmp >/dev/null 2>&1 || true
    docker run --platform linux/arm64 --name nixbox-vulkan-builder-tmp debian:trixie-slim bash -ec '
        export DEBIAN_FRONTEND=noninteractive
        apt-get update >/dev/null
        apt-get install -y --no-install-recommends build-essential autoconf automake libtool pkg-config cmake ninja-build git ca-certificates file patchelf libdrm-dev libx11-dev libx11-xcb-dev libxcb1-dev libxcb-dri3-dev libxcb-present-dev libxcb-shm0-dev libxcb-sync-dev libxcb-xfixes0-dev libxrandr-dev libxshmfence-dev libwayland-dev wayland-protocols python3 >/dev/null
        rm -rf /var/lib/apt/lists/*
    '
    docker commit nixbox-vulkan-builder-tmp "$IMAGE" >/dev/null
    docker rm nixbox-vulkan-builder-tmp >/dev/null
fi

rm -rf "$STAGE"; mkdir -p "$STAGE"
docker run --rm --platform linux/arm64 \
    -v "$S:/src:ro" \
    -v "$D/android-headers-30:/android-headers:ro" \
    -v "$HERE:/scripts:ro" \
    -v "$STAGE:/out" \
    -e LIBHYBRIS_REV="$LIBHYBRIS_REV" \
    -e SYSVK_REV="$SYSVK_REV" \
    -e WSI_REV="$WSI_REV" \
    -e VKHEADERS_REV="$VKHEADERS_REV" \
    -e ANDROID_HEADERS_REV="$ANDROID_HEADERS_REV" \
    "$IMAGE" bash /scripts/build-in-container.sh
rm -rf "$O"; mkdir -p "$O"; cp -a "$STAGE/." "$O/"
if [ -n "${SUDO_UID:-}" ]; then chown -R "$SUDO_UID:$SUDO_GID" "$O" "$B" "$S" 2>/dev/null || true; fi
echo "built $O:"
find "$O/usr/lib/nixbox/vulkan" "$O/usr/share/vulkan/implicit_layer.d" -maxdepth 4 -printf '  %y %p\n' | sort
