# Third-party notices and attribution

The experimental native Vulkan stack is built from the pinned upstream revisions
listed in `README.md`. The phone's Android and vendor libraries (`libhardware.so`,
`vulkan.mali.so`, `libGLES_mali.so`, etc.) are not included in this repository or
in the build artifacts; the bridge opens them from the user's device at run time.

## libhybris

- Upstream: <https://github.com/libhybris/libhybris>
- Revision: `7079712a42ea2754adf747e70c6cc75764c8596e`
- Copyright: libhybris contributors, including Carsten Munk, Canonical Ltd,
  Jolla Ltd, The Android Open Source Project and other contributors.
- Licensing: the project ships separate Apache-2.0, BSD-2-Clause,
  BSD-3-Clause, BSD-4-Clause, GPL-3.0, ISC, LGPL-2.1 and MIT license files.
  Copies are in `licenses/libhybris/`.
- Local changes: `patches/libhybris-0001` through
  `patches/libhybris-0004`. Patches 0001 and 0002 are adapted from the Tensor G1
  PRoot GPU experiment (below); patches 0003 and 0004 were written for NixBox.
  The patched source is not committed here; `build.sh` fetches the pinned
  revision and applies the patches.

## sysvk

- Upstream: <https://github.com/xMeM/sysvk>
- Revision: `23ecd775ed6fe06bb5ac0063b5f981f70c543c67`
- Copyright: xMeM and sysvk contributors.
- The pinned upstream revision contains no standalone license file. NixBox
  attributes sysvk to its author and links it unmodified with
  `-Wl,-z,nodelete` and an `$ORIGIN` RUNPATH.

## Vulkan WSI layer

- Upstream fork: <https://github.com/ginkage/vulkan-wsi-layer>
- Revision: `e2e9eaac5494f26d16928471e190057fb6eb18fb`
- Copyright (c) 2019 Arm Limited and contributors.
- License: MIT. A copy is in `licenses/vulkan-wsi-layer/LICENSE`.
- Local changes: `patches/vulkan-wsi-layer-0001` and
  `patches/vulkan-wsi-layer-0002`. Both are adapted from the Tensor G1 PRoot
  GPU experiment (below).

## Vulkan-Headers

- Upstream: <https://github.com/KhronosGroup/Vulkan-Headers>
- Revision: `e3b1eec08173d6b825cd3ac88c885a63b621504a`
- Copyright 2015-2026 The Khronos Group Inc.
- License: Apache-2.0 or MIT. Used only at build time to compile the ICD and
  WSI layer; copies are in `licenses/Vulkan-Headers/`.

## Android headers 30

- Upstream: <https://github.com/Linux-on-droid/android-headers-30>
- Revision: `a6261c5cce8e945868b68318e867e382dea4bffd`
- Copyright 2010-2021 The Android Open Source Project.
- License: Apache-2.0 (packaging files GPL-2+). Used only at build time to
  provide Android headers to libhybris; a copy of the Debian copyright notice
  is in `licenses/android-headers-30/copyright`.

## Tensor G1 PRoot GPU experiment

- Upstream: <https://github.com/RandomCoderOrg/mesa-gfxstream>, branch
  `tensor-g1`, revision `4a03b179a986578d2c6685299ea9e7ae8fa387ec`
- The rootless libhybris Vulkan design and the following patches were adapted
  from `tensor-g1/hybris-vulkan/patches/`:
  `libhybris-0001-optional-raw-pthread-exit.patch`,
  `libhybris-0002-isolate-android-static-tls.patch`,
  `vulkan-wsi-layer-0001-link-x11-external-memory.patch`, and
  `vulkan-wsi-layer-0002-open-android-dma-heap-read-only.patch`.
- The repository is a Mesa fork; Mesa's core is distributed under the MIT
  license (see its `docs/license.rst`).

## Other references

The rootless DRI3 `open_client` device-fd handling in NixBox's X driver follows
the approach used by [Termux:X11](https://github.com/termux/termux-x11), where
DRI3 is used for presentation on a device without a conventional DRM render
node.
