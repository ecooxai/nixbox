# NixBox

**A real Linux desktop on your Android phone, at the speed of the phone. No root, no virtual machine, no emulation.**

NixBox is an ordinary Android app with Arch Linux ARM64 inside: a full X11 desktop, systemd, and Chromium with hardware WebGL and WebGPU.
Linux programs run directly on the processor as Android processes. The few system calls that Android forbids are caught (seccomp) and answered
inside the process, so there is no layer in between that costs speed.

## Download and install

1. Open the **[release page](https://github.com/ecooxai/nixbox/releases)** and download the newest APK, the one at the top (now `NixBox-beta.apk`, 0.2.4).
2. Open the file on an ARM64 phone with Android 13 or later, and let Android install it.
3. The first start downloads Linux: about 300 MB for the full edition, 150 MB for the lite one. Keep about 2.5 GB free (1.6 GB for lite).
4. The desktop opens by itself after 6 seconds, or press **Linux desktop** at the top right.

**"Could not start: 18446744073709551615"?** That is a fault of 0.2.0 on phones with a newer kernel, fixed in 0.2.1. NixBox Beta installs beside NixBox, with its own Linux and home folder.

| Edition | Contains |
|---|---|
| Full (default) | the desktop and Chromium, which opens with it |
| Lite | the desktop only |

The start page shows the phone's model, processor, GPU, memory and battery, and looks for updates of the app and of Linux; nothing is updated without asking.
Under **Advanced**: edition, GPU driver, screen size (1× is every pixel of the phone; 0.5× draws a quarter of the pixels and doubles each one exactly) and frame rate.

The user is `nixbox`, the password `nixbox`, and `sudo` asks for none. SSH listens inside the phone only. **Change the password (`passwd`) before you open SSH to a network.**

## Thanks to

NixBox stands on the work of others:

- [PocketNT](https://github.com/everettjf/PocketNT) runs Windows programs on Android without a virtual machine. NixBox began as "the same, for Linux".
- [iDroid](https://github.com/tiann/iDroid) runs iOS on Android, and gave PocketNT its idea.
- [Arch Linux ARM](https://archlinuxarm.org) and [Arch Linux](https://archlinux.org): the system inside, and every program `pkg` installs.
- [Mesa](https://mesa3d.org), with Turnip and zink: the GPU driver, with [our changes](rootfs/mesa.patch). [virglrenderer](https://gitlab.freedesktop.org/virgl/virglrenderer) and [libepoxy](https://github.com/anholt/libepoxy): the GPU on other phones.
- [libhybris](https://github.com/libhybris/libhybris), [sysvk](https://github.com/xMeM/sysvk), and the [Vulkan WSI layer](https://github.com/ginkage/vulkan-wsi-layer) / [Vulkan-Headers](https://github.com/KhronosGroup/Vulkan-Headers): the experimental rootless Mali Vulkan bridge. See [vulkan/THIRD_PARTY_NOTICES.md](vulkan/THIRD_PARTY_NOTICES.md).
- [Tensor G1 PRoot GPU experiment](https://github.com/RandomCoderOrg/mesa-gfxstream/tree/tensor-g1): several of the libhybris and Vulkan WSI workarounds reused for Mali.
- [X.Org](https://www.x.org), [systemd](https://systemd.io), [PulseAudio](https://www.freedesktop.org/wiki/Software/PulseAudio/), [OpenSSH](https://www.openssh.com) and [Chromium](https://www.chromium.org): the desktop, services, sound, SSH and browser.
- [Zstandard](https://github.com/facebook/zstd) unpacks Linux on the phone, and [Aurora](https://github.com/ecooxai/aurora-wm) is the desktop.

Each has its own license.

## Why

- **Fast.** Programs run natively, and on Snapdragon phones Linux talks to the GPU directly: Vulkan by Mesa Turnip, OpenGL by zink on top of it. The desktop runs at up to 120 frames a second.
- **A complete Linux.** systemd is the real service manager (`systemctl`, `journalctl`, user services), programs come from Arch's own packages, and there are `sudo` and an SSH server.
- **Part of the phone.** One clipboard for text and pictures, sound, microphone, both cameras, touch, a touch keyboard, battery, processor and GPU load. The desktop turns with the phone, and the phone's storage is at `~/Android`.
- **Easy.** Install the app and open it: it downloads Linux from this page's releases, picks the GPU driver for your phone and starts the desktop.

## GPU

| Phone | Driver | What works |
|---|---|---|
| Snapdragon (Adreno) | Turnip | everything: Vulkan, OpenGL, WebGL, WebGPU, directly on the GPU |
| Others (Mali, Xclipse, PowerVR …) | VirGL, through Android's own OpenGL driver | OpenGL and WebGL; no Vulkan, no WebGPU |
| Mali (experimental, manual choice) | Native Vulkan, through `sysvk` + libhybris + WSI layer | Vulkan only in the tested setup; OpenGL via zink currently fails on Exynos 1280, so use VirGL for OpenGL |
| GPU not usable | processor only | OpenGL and WebGL drawn by the processor, slow |

NixBox chooses by itself and falls back when a driver does not start; Advanced lets you choose. **Only Snapdragon is really supported today.** VirGL has been
tested only by forcing it on a Snapdragon phone, not on a phone of another maker. Reports are welcome.

## Speed

[Video, one minute](https://github.com/ecooxai/nixbox/releases/download/v0.2.0/nixbox.mp4): opening the app (a drawn animation), then recordings of the desktop, Blender and the two comparisons below.

Measured on one phone (Snapdragon SM7435, Adreno 710, charging), Chromium in NixBox against Chrome Dev on Android, pictures a second:

| Test | Linux in NixBox | Android Chrome |
|---|---|---|
| [WebGL Aquarium](https://webglsamples.org/aquarium/aquarium.html), 1024x1024, 30,000 fish | **15** | 12 |
| The same, 10,000 fish | 34 | **60** (its upper limit) |
| [Comet Night 7](https://www.spawn.co/@ecoo/comet-night-7), a WebGPU game, counted on the display | 37 | 40 |

So: about equal in this game, ahead with very many objects, behind with fewer. The aquarium was run three times, the game's display count once for 12 seconds.
Very big WebGPU games still stutter: [Orrow](https://www.spawn.co/@j/orrow) ran at 11 to 24 while it was preparing its shaders.

## Programs

    pkg i firefox      install (also: pkg a)
    pkg f editor       find
    pkg rm firefox     remove

They are Arch's own packages, put into `~/.local/pkg`.

## Limits

- Full speed only on Snapdragon; tested on one phone (Adreno 710, Android 16).
- Android allows no sandbox inside an app: **Chromium and Firefox run without theirs.** Think of that before opening pages you do not trust.
- An update of Linux keeps your home folder, with everything `pkg` installed, but not changes to the system itself (`pacman`, `/etc`).
- Services are tracked and stopped as groups, but limits (MemoryMax, CPUQuota) and unit sandboxing do nothing. logind, udev, homed and polkit do not run.
- The GPU load shown is that of the Linux programs; Android tells an app nothing about the others.
- Android shows its clipboard only to the app in front: what is copied elsewhere arrives in Linux when you come back to NixBox.
- It runs on the phone's kernel; `uname` says 7.4.0 so that programs expect a new one. Docker, kernel modules and other things that need a kernel of their own do not work.
- Android's display setting limits what is seen: at "60 Hz" a game may draw 90 frames, but 60 are shown.

## How it works

| Folder | |
|---|---|
| `core/` | loads Linux programs and answers the system calls Android forbids; cgroups, System V memory, hardware information |
| `xdriver/`, `app/` | the X driver and the Android side: screen, touch, sound, cameras, clipboard, start page, updates |
| `gpu/` | the VirGL server for phones without Adreno |
| `vulkan/` | the experimental native Mali Vulkan bridge (`sysvk` + libhybris + WSI layer) |
| `rootfs/` | the Linux image and our changes to Mesa (`mesa.patch`) |

The desktop is [Aurora](https://github.com/ecooxai/aurora-wm).

## Build

    ./core/build.sh                 the loader and system call layer
    ./gpu/build.sh                  the VirGL server
    ./vulkan/build.sh               patched libhybris + sysvk + Vulkan WSI layer (Mali experimental)
    ./rootfs/mesa.sh                Mesa with our changes
    ./xdriver/build.sh              the X driver
    ./rootfs/build.sh               packages (rootfs/packages.txt)
    EDITION=full ./rootfs/finish.sh the image, with the latest release of Aurora (AURORA=v0.6.7 takes that one); EDITION=lite; LEVEL=22 for a release
    ./app/build.sh                  ~/nixbox-work/out/NixBox.apk; BETA=1: NixBox-beta.apk, an app of its own that takes Linux from the release nixbox-beta; DEV=1: NixBox-dev.apk, another one

It needs Docker, clang 15, Android's public headers (AOSP) and a few system libraries copied from a phone; there is no Gradle and no NDK. A release holds `NixBox.apk`, `rootfs-full.tar.zst`, `rootfs-lite.tar.zst` and `latest.json`, which the app reads.

## Test, on a phone

    sudo ./tests/image.sh ~/nixbox-work/image-full      the image, before it goes to a phone
    ./tests/pointer.sh                                  no phone needed: the pointer stays visible while something draws beneath it
    ./tests/swap.sh                                     no phone needed: an update of Linux keeps the home folder, also when it is cut off
    export ADB="adb -s SERIAL"
    ./tests/start.sh /tmp; ./tests/phone.sh; ./tests/ssh.sh 'bash -l' < tests/gpu.sh; ./tests/rotate.sh
    TARGET=60 python3 tests/game.py URL-PART 6          a game in Chromium, player moving (Chromium with --remote-debugging-port=9333; PORT= for Chrome of Android)

Results are in [agent/record.md](agent/record.md).
