# Native Vulkan (Mali, experimental)

This directory builds the arm64 glibc bridge that lets Linux Vulkan applications
use the **user's own Android Mali Vulkan driver** inside NixBox, without root,
without modifying the phone, and without redistributing proprietary libraries.

It is opt-in. `Automatic` still selects Snapdragon/Turnip, VirGL or software
exactly as before; Native Vulkan is only used when chosen manually in
**Advanced → GPU driver** and is probed once at Linux startup. If the probe
fails, Linux boots with software rendering and `/run/nixbox/gpu-status` plus the
start page say so.

Native Vulkan was verified on the target Samsung Galaxy A25 5G (Exynos 1280,
Mali-G68 MP4, unrooted Android 16); see `TESTING.md`. The same environment also
points Mesa zink at the Vulkan loader for OpenGL-over-Vulkan, but zink currently
fails to initialize on that phone; use the existing VirGL backend for OpenGL.

## Architecture

```
Linux Vulkan app (vkcube, vkmark, Chromium/Vulkan ...)
        │  Vulkan loader from the rootfs
        ▼
VK_LAYER_window_system_integration   (X11 DRI3 + Present, dma-buf swapchain)
        ▼
libsysvk.so (ICD, linked -z nodelete)
        ▼
libhardware.so → Android /system/lib64/libhardware.so → vendor Vulkan HAL
        ▼
patched libhybris (glibc → bionic loader/linker)
        ▼
user's /vendor, /system, /apex libraries + /dev/mali0 + /dev/dma_heap/* (read only access)
```

The WSI layer allocates swapchain images from Android's `system-uncached` DMA
heap (read-only open), imports them into the vendor Vulkan device, and presents
them to Xorg through NixBox's DRI3/Present driver. `WSI_X11_DRI3_COPY=1` asks
Present to copy the pixmap on the server side, which is the stable reference
path.

NixBox's `core/trap.c` exposes the device-owned Android trees (`/system`,
`/system_ext`, `/product`, `/vendor`, `/odm`, `/apex`, `/linkerconfig`) and
device nodes (`/dev/mali0`, `/dev/dma_heap/*`, `/dev/__properties__`) as
pass-through paths. They are read from the phone in place; no vendor blob is
ever copied into the rootfs or APK.

## Pinned upstream revisions

| Component | Repository | Revision | Local patches / build flags |
| --- | --- | --- | --- |
| libhybris | `libhybris/libhybris` | `7079712a42ea2754adf747e70c6cc75764c8596e` | `libhybris-0001` through `0004` |
| sysvk | `xMeM/sysvk` | `23ecd775ed6fe06bb5ac0063b5f981f70c543c67` | linked `-Wl,-z,nodelete`, `$ORIGIN` RUNPATH |
| Vulkan WSI layer | `ginkage/vulkan-wsi-layer` | `e2e9eaac5494f26d16928471e190057fb6eb18fb` | `vulkan-wsi-layer-0001`, `0002` |
| Vulkan-Headers | `KhronosGroup/Vulkan-Headers` | `e3b1eec08173d6b825cd3ac88c885a63b621504a` | none |
| Android 30 headers | `Linux-on-droid/android-headers-30` | `a6261c5cce8e945868b68318e867e382dea4bffd` | build only |
| Builder image | `debian:trixie-slim` + build deps | see `build.sh` | build only |

The build script fetches its own pinned copies under
`$NIX_WORK/dl/vulkan-src` and builds in `$NIX_WORK/build/nixbox-vulkan`; neither
is part of the repository. License texts and attribution are in
`THIRD_PARTY_NOTICES.md` and `licenses/`.

Host build environment used for the experimental artifacts (2026-12-29):
CachyOS x86_64, Clang 23.1.7 exposed to NixBox's scripts through
`clang-15`/`lld-15`/`llvm-*-15` wrappers, Android SDK platform 37 /
build-tools 37.0.0, NDK 29.0.14206865 headers and API 33 linker stubs, and
ARM64 containers under qemu-user (`debian:trixie-slim` for the bridge; Arch ARM
package headers matching rootfs Xorg 26.1.0 for `xdriver/build.sh`; Arch x86-64
container for pacman). No reference clone or build output was placed in this
repository.

## Patches and workarounds (isolated to this bridge)

- `libhybris-0001-optional-raw-pthread-exit.patch`: opt-in (`HYBRIS_PTHREAD_RAW_EXIT=1`)
  thread exit wrapper for vendor threads that corrupt glibc TLS when they
  return. Adapted from the Tensor G1 PRoot GPU experiment.
- `libhybris-0002-isolate-android-static-tls.patch`: per-host-thread sidecar for
  Android static TLS so vendor TLS stores cannot overwrite glibc's thread
  control block. Adapted from the Tensor G1 PRoot GPU experiment.
- `libhybris-0003-vendor-build-props-and-property-fallback.patch`: read
  `/vendor/build.prop` (and product/system_ext/odm) in addition to
  `/system/build.prop`; allow `HYBRIS_FORCE_LEGACY_PROPERTY_HOOKS=1` (used only
  as an automatic probe fallback) to answer property queries from that cache
  when `/dev/__properties__` cannot be mapped.
- `libhybris-0004-hook-bionic-locale-tls-functions.patch`: hook
  `__ctype_get_mb_cur_max`, `strerror_l`, glibc's locale/mb/wc conversion
  functions, and `__cxa_thread_atexit_impl`. Android 16's `libc++.so` calls
  bionic libc's `__ctype_get_mb_cur_max`, which dereferences the Bionic TLS slot
  (`TPIDR_EL0 - 8`); glibc threads do not have that slot, so loading libc++ (and
  therefore libhardware) segfaulted. The glibc equivalents keep locale objects
  consistent with the already-hooked `newlocale`/`uselocale`.
- `vulkan-wsi-layer-0001-link-x11-external-memory.patch`: compile the
  external-memory swapchain sources into the X11 WSI layer. Adapted from the
  Tensor G1 PRoot GPU experiment.
- `vulkan-wsi-layer-0002-open-android-dma-heap-read-only.patch`: open
  `/dev/dma_heap/system-uncached` with `O_RDONLY` like Android's libdmabufheap;
  apps cannot open it read-write under SELinux. Adapted from the Tensor G1 PRoot
  GPU experiment.
- sysvk is linked `-Wl,-z,nodelete` so vendor process-exit callbacks do not
  jump into an unloaded ICD; ELF RUNPATHs are `$ORIGIN` (verified by the build).

No workaround is enabled for the Snapdragon, VirGL or software backends. The
environment is set only in `rootfs/files/usr/lib/nixbox/native-env`.

## Build

The bridge build fetches the pinned revisions and creates the builder image if
needed:

```sh
sudo env NIX_WORK=$HOME/nixbox-work ./vulkan/build.sh
```

It runs the ARM64 Debian container under qemu-user and writes:

```
$NIX_WORK/out/vulkan/
  usr/lib/nixbox/vulkan/BUILD_INFO
  usr/lib/nixbox/vulkan/lib/{libsysvk.so,libhardware.so*,libhybris-common.so*,libhybris/linker/q.so}
  usr/lib/nixbox/vulkan/share/vulkan/icd.d/sysvk_icd.json
  usr/share/vulkan/implicit_layer.d/{VkLayer_window_system_integration.json,libVkLayer_window_system_integration.so}
```

Then rebuild the rootfs overlays and the APK using the existing scripts:

```sh
sudo env NIX_WORK=$HOME/nixbox-work EDITION=full VERSION=2026.12.29c ./rootfs/finish.sh
sudo env NIX_WORK=$HOME/nixbox-work EDITION=lite VERSION=2026.12.29c ./rootfs/finish.sh
cp "$HOME/nixbox-work/out/rootfs-full.tar.zst" "$HOME/nixbox-work/out/rootfs.tar.zst"
PATH="$HOME/nixbox-work/bin:$PATH" NIX_WORK=$HOME/nixbox-work DEV=1 ROOTFS=1 ./app/build.sh
```

`rootfs/finish.sh` copies `out/vulkan/` into the image when it exists and adds
`glmark2`/`vkmark` from `rootfs/packages.txt`. It also accepts an optional
`PREBUILT_ROOTFS=/path/to/unpacked-release-base` to overlay the same files and
benchmark packages on an already stripped release image.

## Runtime selection, probe and fallback

The app passes `NIXBOX_GPU=native` to `/usr/lib/nixbox/init`. Before systemd
starts, `/usr/lib/nixbox/gpu-probe` sources `native-env` and runs
`timeout 20 vulkaninfo --summary` (no display needed). If that fails it retries
once with `HYBRIS_FORCE_LEGACY_PROPERTY_HOOKS=1`. On success `/run/nixbox/env`
records `NIXBOX_GPU=native`; on failure it records `NIXBOX_GPU=cpu` and
`/run/nixbox/gpu-status` says:

```
requested=native resolved=cpu fallback=software detail=<reason>
```

The start page reads that file and displays the resolved state truthfully
(including "Native Vulkan unavailable · software rendering (CPU)"), and logs
status lines through the Android logcat tag `nixbox` (`adb logcat -s nixbox`).

`native-env` sets:

- `HYBRIS_LINKER_DIR=/usr/lib/nixbox/vulkan/lib/libhybris/linker`
- `HYBRIS_LD_LIBRARY_PATH` over `/system/lib64`, `/system_ext/lib64`,
  `/product/lib64`, `/vendor/lib64`, `/vendor/lib64/egl`, `/vendor/lib64/hw`,
  `/odm/lib64`, and the runtime APEX bionic/i18n directories
- `HYBRIS_PTHREAD_RAW_EXIT=1`, optional `HYBRIS_FORCE_LEGACY_PROPERTY_HOOKS=1`
- `VK_DRIVER_FILES=/usr/lib/nixbox/vulkan/share/vulkan/icd.d/sysvk_icd.json`
- the WSI layer is installed in the standard
  `/usr/share/vulkan/implicit_layer.d/` so it advertises `VK_KHR_surface`
  before instance creation; non-native modes set `DISABLE_WSI_LAYER=1`, which
  `native-env` unsets
- `WSI_X11_DRI3_COPY=1`, `WSI_ALLOW_NON_FIFO_PRESENT_MODE=1`,
  `MESA_LOADER_DRIVER_OVERRIDE=zink`
- `ANDROID_ROOT=/system`, `ANDROID_DATA=/data`, APEX root variables

## Diagnostics

Inside Linux (terminal/SSH), the rootfs ships:

- `vulkaninfo`, `vkcube`, `vkmark` (vulkan-tools/vkmark)
- `glxinfo` (mesa-utils), `glmark2` (OpenGL tools; see the Zink limitation below)
- `nixbox-vulkan-run COMMAND...` — runs one command with `native-env`
- `nixbox-vulkan-diag [--bench]` — status, device nodes, readable vendor HAL
  paths, device build.prop values, bridge library/manifest checks,
  `vulkaninfo --summary`, and when X11 is up `glxinfo -B` plus a short
  `vkcube --c 120`; `--bench` adds `vkmark` and `glmark2 --validate`. It writes
  `/var/log/nixbox/vulkan-diag.log` and prefixes every line with
  `nixbox-vulkan-diag:`.

Manually:

```sh
nixbox-vulkan-run vulkaninfo --summary
nixbox-vulkan-run vkcube --c 120
nixbox-vulkan-run vkmark
nixbox-vulkan-run glxinfo -B
nixbox-vulkan-run glmark2
```

## Verified device and known limitations

Verified on 2026-12-29 on a Samsung Galaxy A25 5G (SM-A256B, Exynos 1280,
Mali-G68 MP4, unrooted Android 16):

- Startup probe: `requested=native resolved=native fallback=none
  legacy_props=0 detail=deviceName = Mali-G68`.
- `vulkaninfo --summary`: `deviceName = Mali-G68`, `apiVersion = 1.1.177`,
  `driverVersion = 32.1.0`,
  `driverInfo = v1.r32p1-01bet2-mbs2v39_0.88b6e6c15e31e0e651bd1461ed67816f4`;
  `VK_KHR_surface` and `VK_KHR_xcb_surface` are advertised.
- `vkcube --c 120`: selects `Mali-G68` and the `xcb` WSI platform, exits with
  code 0.

Known limitations:

- **Mesa zink currently fails to initialize on this phone.** `glxinfo -B`
  reports `glx: failed to create drisw screen` and `failed to load driver:
  zink`; OpenGL applications should use the existing VirGL backend (or the
  software backend) instead of Native Vulkan. This is not a failure of the
  Vulkan path itself.
- Other Mali devices remain untested. Android SELinux may restrict reading some
  `/vendor` paths or `/dev/__properties__` from an untrusted app; the diagnostic
  script reports what is visible. The probe's legacy-property retry covers the
  property-area case.
- `hw_get_module("vulkan")` selects the vendor HAL from `ro.hardware.vulkan`,
  `ro.hardware`, `ro.product.board`, `ro.board.platform`, `ro.arch`, or
  `vulkan.default.so`; diagnostics list the candidate files so a vendor naming
  mismatch is visible.
- DXVK, Proton and Steam compatibility are untested.
- Venus/Vulkan-over-VirGL is not implemented here; the VirGL option remains the
  existing Android OpenGL path.
