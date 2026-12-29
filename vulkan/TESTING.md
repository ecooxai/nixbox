# Device test and build notes: Samsung Galaxy A25 5G

Status: **verified on the device** on 2026-12-29. This branch adds experimental,
manual native Mali Vulkan support; it does not change automatic GPU selection.

## Verified device

| Item | Value |
| --- | --- |
| Phone | Samsung Galaxy A25 5G (`SM-A256B`) |
| SoC | Samsung Exynos 1280 |
| GPU | Mali-G68 MP4 |
| Android | Android 16, unrooted, SELinux unchanged |
| Kernel driver | `/dev/mali0`; vendor Vulkan HAL `vulkan.mali.so` from the phone, not redistributed |
| Linux bridge | patched libhybris + `sysvk` ICD + Vulkan WSI layer (`VK_LAYER_window_system_integration`) |

### Verified results

- Startup probe in `/var/log/nixbox/vulkan-probe.log` and logcat tag `nixbox`:

  ```text
  gpu: requested=native resolved=native fallback=none legacy_props=0 detail=deviceName = Mali-G68
  ```

- `nixbox-vulkan-run vulkaninfo --summary`:

  ```text
  deviceName = Mali-G68
  apiVersion = 1.1.177
  driverVersion = 32.1.0
  driverInfo = v1.r32p1-01bet2-mbs2v39_0.88b6e6c15e31e0e651bd1461ed67816f4
  ```

  The instance extensions list includes `VK_KHR_surface` and
  `VK_KHR_xcb_surface`.

- `nixbox-vulkan-run vkcube --c 120`:

  ```text
  Selected WSI platform: xcb
  Selected GPU 0: Mali-G68, type: IntegratedGpu, apiVersion: 4198577 (1.1.177), driverVersion: 134221824 (32.1.0)
  ```

  Exit code `0`; no fallback to software was selected.

- `nixbox-vulkan-run glxinfo -B` currently fails with:

  ```text
  glx: failed to create drisw screen
  failed to load driver: zink
  ```

  This is the documented Mesa zink limitation of the tested Mali r32p1 driver;
  see Known limitations below. It does not affect Vulkan applications.

## Artifacts (outside the repository)

Built on 2026-12-29 from branch `feature/mali-vulkan`:

| Artifact | Path | Notes |
| --- | --- | --- |
| Test APK | `~/nixbox-work/out/NixBox-dev.apk` | Signed v3 debug build, package `org.nixbox.dev`, embeds the modified **full** rootfs (`2026.12.29c-full`) |
| Full rootfs | `~/nixbox-work/out/rootfs-full.tar.zst` | Modified full image; also copied to `out/rootfs.tar.zst` for the embedded APK asset |
| Lite rootfs | `~/nixbox-work/out/rootfs-lite.tar.zst` | Modified lite image with the same bridge/diagnostics |
| Checksums | `~/nixbox-work/out/SHA256SUMS` | SHA-256 of the three files above, matching the release assets |

```text
sha256(NixBox-dev.apk)       = 5b6c92f77b306b87f16e91ce999fa0aabda1cc34451baeeca3fa0e1b26f17038
sha256(assets/rootfs.tar.zst)= c9cc2e99303eb3cb95a2dc6186988eb27a42bebf5d4d722de8984494538dddb9
sha256(rootfs-full.tar.zst)  = c9cc2e99303eb3cb95a2dc6186988eb27a42bebf5d4d722de8984494538dddb9
sha256(rootfs-lite.tar.zst)  = 5f7f3bdd8c35575af62db16eee71e038428bd04c26cc49683ee2755875a42817
```

The APK contains no proprietary Android libraries. The bridge opens the phone's
own `/system`, `/vendor`, `/product`, `/system_ext`, `/odm`, `/apex`,
`/linkerconfig`, `/dev/mali0`, `/dev/dma_heap/*` and `/dev/__properties__`
files at runtime. The DEV build does not download or offer a stock rootfs update
(Linux updates are disabled for `org.nixbox.dev`).

The APK **is signed with the local debug keystore**
(`~/nixbox-work/debug.keystore`), not a release key. The release is an
experimental pre-release, not a stable build.

## Build from source

The bridge needs Docker with `linux/arm64` support (qemu-user binfmt). On the
host used for the artifacts:

```sh
cd nixbox
sudo env NIX_WORK=$HOME/nixbox-work ./vulkan/build.sh
sudo env NIX_WORK=$HOME/nixbox-work EDITION=full VERSION=2026.12.29c ./rootfs/finish.sh
sudo env NIX_WORK=$HOME/nixbox-work EDITION=lite VERSION=2026.12.29c ./rootfs/finish.sh
cp "$HOME/nixbox-work/out/rootfs-full.tar.zst" "$HOME/nixbox-work/out/rootfs.tar.zst"
PATH="$HOME/nixbox-work/bin:$PATH" NIX_WORK=$HOME/nixbox-work DEV=1 ROOTFS=1 ./app/build.sh
```

The rootfs scripts copy `$NIX_WORK/out/vulkan/` into the image when present.
`PREBUILT_ROOTFS=/path/to/unpacked-release-base` can be passed to
`rootfs/finish.sh` to overlay the same files and benchmark packages on an
already stripped release base. Verify the APK afterwards:

```sh
BUILD_TOOLS=$HOME/Android/Sdk/build-tools/37.0.0
"$BUILD_TOOLS/zipalign" -c 16384 out/NixBox-dev.apk
"$BUILD_TOOLS/apksigner" verify out/NixBox-dev.apk
unzip -p out/NixBox-dev.apk assets/rootfs.tar.zst | sha256sum
sha256sum out/rootfs-full.tar.zst
```

The two rootfs SHA-256 values must match.

## Install on the unrooted phone

No root, no bootloader unlock, no custom kernel, no disabled SELinux. The phone
must allow installing unknown apps for the file manager/adb.

1. Uninstall any earlier `org.nixbox.dev` so a previous data directory cannot
   keep an older unpacked rootfs:

   ```sh
   adb uninstall org.nixbox.dev
   ```

   This leaves normal NixBox (`org.nixbox`) and NixBox Beta (`org.nixbox.beta`)
   alone.
2. Install the embedded-rootfs test APK:

   ```sh
   adb install ~/nixbox-work/out/NixBox-dev.apk
   ```

   Or copy `NixBox-dev.apk` to the phone and open it in the file manager.
3. Open **NixBox Dev**. Keep the edition on **Full** (the embedded asset is the
   modified full image). The first start unpacks the embedded rootfs; there is
   no GitHub rootfs download.
4. Open **Advanced → GPU driver**. The available choices are:
   - **Automatic** — still selects Snapdragon/Turnip, VirGL or software only.
     Native Vulkan is not auto-selected.
   - **Snapdragon (Turnip)** — disabled on this phone (no kgsl).
   - **VirGL** — existing Android OpenGL path; should still work as before.
   - **Native Vulkan (Mali, experimental)** — the new path (requires
     `/dev/mali0`).
   - **Software rendering (CPU)** — llvmpipe/softpipe fallback.
   Venus/Vulkan-over-VirGL is not implemented and is not shown.
5. Select **Native Vulkan (Mali, experimental)**, then start Linux. The setting
   takes effect on the next start: if Linux is already running, shut it down in
   its notification first.

## What to look for

### Start page and logcat

Logcat uses one tag, `nixbox`:

```sh
adb logcat -s nixbox
```

At Linux startup `/usr/lib/nixbox/init` probes the real stack once with
`timeout 20 vulkaninfo --summary` before systemd starts, and logs one line:

```text
gpu: requested=native resolved=native fallback=none legacy_props=0 detail=deviceName = Mali-G68
```

or, if the driver stack cannot start:

```text
gpu: requested=native resolved=cpu fallback=software legacy_props=0 detail=<last error>
```

The start page's GPU line reads `/run/nixbox/gpu-status` and must agree:

- Success: `Driver for Linux: Native Vulkan on Mali · deviceName = ...`
- Failure: `Driver for Linux: Native Vulkan unavailable · software rendering (CPU) · <detail>`

### Inside Linux (terminal or SSH)

Run the packaged diagnostic harness from the desktop session (or over SSH with
`DISPLAY=:0`):

```sh
nixbox-vulkan-diag
nixbox-vulkan-diag --bench
```

It writes `/var/log/nixbox/vulkan-diag.log` and prefixes every line with
`nixbox-vulkan-diag:`. It reports status, device nodes, readable vendor files,
bridge libraries/manifests, `vulkaninfo --summary`, and when X11 is up
`glxinfo -B` plus a short `vkcube --c 120`. `--bench` also runs `vkmark` and
`glmark2 --validate`; the OpenGL benchmark is expected to fail while zink does
not initialize.

Direct commands, all using the isolated native environment:

```sh
nixbox-vulkan-run vulkaninfo --summary
nixbox-vulkan-run vkcube --c 120
nixbox-vulkan-run vkmark
nixbox-vulkan-run glxinfo -B
nixbox-vulkan-run glmark2
```

Then check that existing backends still work: switch back to **VirGL** and
confirm the desktop / `glxinfo` still works as before; switch to **Automatic**
on this phone and confirm it still selects VirGL (or software), never Native
Vulkan by itself.

## If it fails: collect this before changing anything

1. `adb logcat -d -s nixbox > nixbox-logcat.txt`
2. From the Linux terminal:

   ```sh
   nixbox-vulkan-diag > /tmp/vulkan-diag.txt 2>&1
   cat /run/nixbox/gpu-status
   cat /var/log/nixbox/vulkan-probe.log
   ```

3. The settings choice and whether the failure was at startup (fell back to
   software), at `vulkaninfo`, or at window presentation (`vkcube`).

Likely device-specific failure modes and what the report shows:

- **`vulkaninfo` fails at startup.** `/var/log/nixbox/vulkan-probe.log` and
  `nixbox-vulkan-diag` show whether `/dev/mali0`, `/vendor/lib64/hw/vulkan*.so`,
  `libGLES_mali.so`, `/vendor/build.prop` properties, or `/dev/__properties__`
  are visible. `hw_get_module("vulkan")` chooses the vendor HAL from
  `ro.hardware.vulkan`, `ro.hardware`, `ro.product.board`, `ro.board.platform`,
  `ro.arch`, or `vulkan.default.so`. If properties are missing from the Android
  property area, the probe retries with `HYBRIS_FORCE_LEGACY_PROPERTY_HOOKS=1`
  (`legacy_props=1` means that retry succeeded). To test manually:
  `NIXBOX_VK_LEGACY_PROPS=1 nixbox-vulkan-run vulkaninfo --summary`.
- **`vulkaninfo` works but `vkcube` fails or shows artifacts.** Capture
  `vulkaninfo --summary` and `vkcube --c 120` output. The default WSI path is
  DRI3 DMA-BUF with server-side copy (`WSI_X11_DRI3_COPY=1`); try
  `WSI_X11_FORCE_SHM=1 nixbox-vulkan-run vkcube --c 120`.
- **Fallback message after boot.** `/run/nixbox/gpu-status` and logcat contain
  the exact reason. In that state the desktop uses Mesa softpipe as truthfully
  reported; switching to VirGL and restarting restores the existing OpenGL path.

## Known limitations and scope not claimed

- **Zink currently fails to initialize on the tested Exynos 1280.** OpenGL
  should continue using the existing VirGL backend where appropriate.
- Other Mali devices remain untested.
- DXVK, Proton and Steam compatibility remain untested.
- No Venus/Vulkan-over-VirGL implementation.
- No proprietary driver redistribution or modification.
- Automatic/default GPU selection is intentionally unchanged; Native Vulkan is
  manual only.
