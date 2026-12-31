# Test record, 2026-12-27, phone with Adreno 710, Android display setting at 60 Hz

| Check | Result |
|---|---|
| tests/phone.sh | 18 of 18 |
| tests/gpu.sh | all pass, glxgears 119.7 fps at 49% of one CPU |
| Chromium: WebGL, WebGPU | ANGLE Vulkan on Turnip 118-120 fps; adapter qualcomm adreno-7xx |
| Chromium: camera, mic, sound, touch | pass; both cameras 1280x720 at about 15 fps (indoors, evening) |
| Flicker in Comet Night 7 | before: 45 of 176 recorded frames were old ones; after: 0 of 171 (standing and walking) and 0 of 245 (all scenes, fresh install). A camera swing by tests/game.py can count as a false hit |
| Fresh install of the release APK | unpacks in about 30 s, phone.sh 18 of 18, `pkg i chromium`, the game starts with the shipped flags |

Comet Night 7, window 920x699, the game's own counter: usually 75-95 fps. Lowest scene averages seen: 52 and 60, on different scenes in
different runs, single readings down to 41. So 60 is not held at every moment.

What did not help or was not the cause: TU_DEBUG=sysmem (91 against 93 fps); the panel rate (game at 90 with the panel at 60); minimum CPU
clock with uclamp (Android refuses it). The dips are probably the CPU governor: cores go down to 691 MHz during play. Not proven.

Load in the game: Chromium about 2 cores in all (105+65+33+10%), Xorg 19%, app 11%, pulseaudio 11%; 5.4 of 11.4 GB used on the whole phone.

# 2026-12-28: systemd, Aurora 0.6.7, clipboard, rotation (same phone, files put into the installed root; no fresh image built)

| Check | Result |
|---|---|
| tests/phone.sh | 24 of 24, with the new systemd, journal, sudo and clipboard checks |
| tests/gpu.sh | all pass, glxgears 120.3 fps at 42% of one CPU |
| tests/rotate.sh | 3 of 3; before, X changed its mode but kept the root window at the old size |
| systemd | start, stop, restart after kill -9, systemd-run, user manager; system start 1.06 s |
| sudo | 14-25 s with dbus-broker (its activation asks polkit, which it would have to start itself), about 35 ms with dbus-daemon |
| Clipboard | text both ways, also copied with NixBox in the background; PNG of 3 MB from Linux byte for byte; a built-in Android picture to Linux. Not tried: a picture from another app, pasting a Linux picture into one |

# 2026-12-28, evening: release 0.2.0 (driver, flags and Aurora of the release put into the installed root)

| Check | Result |
|---|---|
| tests/image.sh | full (1.2 GB) and lite (625 MB) pass |
| tests/phone.sh, gpu.sh, rotate.sh | 24 of 24; all pass, glxgears 119 fps at 41% of one CPU; 3 of 3 |
| Not tested yet | the first start of the released app: download from GitHub, unpack, desktop |

WebGL Aquarium, canvas 1024x1024, frames a second over 4 s, Chromium on Linux and Chrome Dev on Android in turn, three rounds, **battery saver on**:

| Fish | Linux | Android |
|---|---|---|
| 10000 | 32, 31, 35 | 46, 45, 52; 55 with only this tab open |
| 30000 | 13.3, 13.4, 14.8 | 8.6, 8.5, 8.7; 9.0 with only this tab open |

Final comparison, the same but charging and **battery saver off**, three rounds in turn:

| Fish | Linux | Android |
|---|---|---|
| 10000 | 35.1, 34.3, 34.2 | 60.2, 60.1, 60.0 (its limit) |
| 30000 | 14.9 to 15.0 | 11.8 to 12.1 |

Comet Night 7, page 1000x420 at 2, target 60, at most 120, one run each. **The game's own counter misleads on Linux**: it said 58 to 87, the display got 37.
Counted with `dumpsys SurfaceFlinger --timestats` over 12 s of play: Linux 443 pictures (37 fps), Android 475 (40 fps). The aquarium's counter is right: 158 pictures in 12 s, 13.2 fps, page 13.4.
Why pictures get lost between Chromium and the display in the game is not known yet.

Android's screenrecord drops pictures when Linux keeps the GPU full (51 in 16 s where the display got 13 a second); recording inside Linux with ffmpeg x11grab at 30 fps shows them.


## 2026-12-29: NixBox Beta 0.2.1 and 0.2.2

| Check | Result |
|---|---|
| "Could not start: 18446744073709551615" | reproduced: 0.2.0's libunpack.so on an emulated ARM64 6.12.122 kernel crashes with exactly this output; the new one unpacks, file identical. The test phone (kernel 6.6) does not show the fault |
| Chromium after the desktop, 0.2.1 on the phone | starts 5.1 s after Aurora, GDK_SCALE=2 as the desktop |
| Pointer, tests/pointer.sh, something drawing beneath it | old driver: 783 of 788 pictures without the pointer; new: 0 of 792. Control (drawing elsewhere): 0 for both |
| tests/image.sh | full and lite pass |
| Not tested yet | first start from the release nixbox-beta, and the new pointer, on the phone: it left the network |

The pointer was drawn into X's picture; X takes it out when something beneath changes and puts it back only before it sleeps, and the timer that shows the picture ran in between.

Beta 0.2.3: an update of Linux ended with "cannot move the home folder" on a user's phone. The app hid the reason, so **the cause is not known**. Now programs of Linux that survive are ended again before the move,
the move is tried three times, then the folder is copied, and the reason is shown and logged. tests/swap.sh: 7 of 7 (moved, refused and copied, folder made anew meanwhile, cut off in three places, no home folder). Not run on a phone yet.

Beta 0.2.4: **the cause is known.** systemd makes the root folder read-only (0555), so the app may take nothing out of it: neither move the home folder nor delete the old system. 0.2.3 copied the folder and then failed at "cannot delete".
The update code itself, run on the phone (f2fs, Android 16) as org.nixbox.dev on a small tree with these rights: the move of 0.2.2 is refused; 0.2.3 "cannot delete"; 0.2.4 passes, home kept, old system gone. tests/swap.sh now sets these rights: 7 of 7, and 0.2.3 fails it.
Not run: a whole update with the 324 MB download; the phone's link gave 23 KB/s.

## 2026-12-29: NixBox Beta 0.2.5, a faster core; Aurora v0.6.8

A caught call costs about 1.5 µs, nearly all of it the kernel's signal; so the core now catches fewer calls and asks the kernel less in each.
Asking for the signal mask and unblocking are no longer caught, clone3 is refused by the filter itself, and the owner of a file is remembered for a second instead of asking for its path each time.

Old (0.2.4) and new core in turn, median of 9 rounds, x64 port of the core in the Android 16 emulator, ms:

| Work | Old | New | |
|---|---|---|---|
| list a tree | 49 | 36 | -27% |
| pack a tar | 175 | 131 | -25% |
| start 60 programs, unpack, search, database, packages, delete, gawk, zstd | | | no change beyond the noise (6% or less) |

Single calls on the host: fstat 4.4 to 2.0 µs, relative stat 4.8 to 2.9, mask query 1.57 to 0.26. **Starting a program is not faster**, though it makes fewer calls.

| Check | Result |
|---|---|
| tests/owner.c, 2684 checks, as root and as nixbox | all pass: ARM64 (emulated, kernel 6.12.122), x64 host, Android emulator. The old core fails 18: wrong owner for some relative names |
| The lite image in the emulated ARM64 machine | systemd "running", 46 units; ssh, sudo, systemd-run work |
| tests/image.sh | full and lite pass, with Aurora v0.6.8 as released |
| Not tested | on a phone: speed, desktop, Chromium, and how Aurora v0.6.8 looks. The phone was not connected |

The first version of the memory was wrong on Android only: ext4 gives the number of a deleted file to the next one within one tick of its clock. tests/owner.c has this case.
tests/image.sh lost its FAIL lines when its output went to a file, and mixed up names of libraries; both fixed. It needs root and says so now.

## 2026-12-29: NixBox Beta 0.2.6, phones without a Snapdragon and old kernels (issues 1 and 2)

There was no MediaTek phone to test. What could be tried without one: the way pictures travel there, forced on a Xiaomi Mi 8 (Snapdragon 845, kernel 4.9, Android 15); an x64 emulator, whose graphics are no Snapdragon's; emulated ARM64 machines with older kernels.

Found and fixed:
- **Black OpenGL windows with VirGL and with the CPU, on every phone.** Mesa deletes its shared memory at once and has X attach it again for each picture. The core removed it after the first time. Now it stays until its maker lets go or ends.
- **Pictures**: the app tests at its start whether Linux can write the screen's buffers directly, as Termux:X11 does. If not, or without a Snapdragon, Linux draws into plain shared memory and the app copies it.
- **Kernel 5.4 (issue 2)**: systemd started no service, for want of close_range and the number of a mount in statx.
- **Kernel 4.9**: also no statx, no start of a program with a handle, no wait through one. The core does these itself; pidfd_open must be there.
- **Before 5.6** shareable GPU memory comes from /dev/ion, which the core hid: no window with Vulkan or OpenGL.
- **Sound**: rtkit allows its user 3 processes. All users are one for Android, so it could start no thread, and PulseAudio waited for it for ever. Seen on the Mi 8.
- The name of the GPU was wrong where the driver prints lines of its own (Mali).
- The app says when no picture comes for a minute, explains code 137, and makes a report to copy or share.

| Check | Result |
|---|---|
| Mi 8, normal: tests/phone.sh, tests/gpu.sh | 24 of 24; all pass, glxgears 60.8 fps (the screen's rate) at 21% of one CPU |
| Mi 8, pictures copied, VirGL | desktop and an OpenGL window seen on the screen |
| Mi 8, pictures copied, CPU | desktop seen; OpenGL window 138 to 162 fps by its own count, not seen on the screen after the fix |
| tests/calls.c on the Mi 8, as root and as nixbox | 16 of 16 |
| Kernels 5.4, 5.10, 5.15, 6.12, emulated | systemd "running"; tests/owner.c 2684 of 2684 for both users |
| x64 emulator, copied pictures, full and half size | 0 wrong pixels |
| tests/swap.sh | passes; it had failed by chance, comparing the times of links |

**Not known**: why Linux ends with code 137 on the Helio G99 of issue 1. It was not reproduced. 137 is a kill from outside; Android's limit on child processes is a guess. The report should tell.
Kernels without pidfd_open (an emulated 4.14) still start no service.

## 2026-12-31: NixBox Dev 0.2.7

New: the dashboard (its own repository, `../bdash`, written in Blood with BloodUI), started 2 s after the desktop; FFmpeg in the full edition, Chromium out of it; `/AGENTS.md` and `~/AGENTS.md`, which the dashboard's agents are told to read first; permissions asked when needed, with a list above Advanced; `phone location` and `phone record`; the release `nixbox-dev`; marks on the icons of Beta and Dev.

- **Camera, microphone and location are switched off inside NixBox**, not in Android: taking a permission back there kills the app, and Linux with it.
- **Ports**: Android hides /proc/net, so the core notes each listen() in /run/nixbox/listeners.
- **Aurora froze** when the top bar was clicked fast. The images here carry a fixed build made with AURORA_DIR; the release v0.6.8 does not have it.
- **The same Aurora build**: windows without focus have dark icons; Alt+Tab shows every app in the order of the top bar with only the chosen one large; a long press or right click on an icon offers Close window, Close app and Move to a workspace; the start menu shows names only.
- **Aurora for ARM64** needs a C compiler for the host too (build scripts). Check with cmp that the binary really differs from the release: the first image had the old one.
- An image has absolute links; only unpack.c puts the root in front of them. A test that copies an image has to do the same, or X finds no keyboard rules.

| Check | Result |
|---|---|
| Image on an emulated ARM64 6.12 machine (QEMU, CPU drawing) | systemd, sshd, X, Aurora and the dashboard run, no failed units; all four tabs seen |
| Dashboard at rest, same machine | 2 ticks in 10 s, 28 MB |
| Dashboard on x64, bdash/tests/ui.sh | 23 of 23 |
| App on an x64 emulator, Android 16, with a stand-in for the core | permission list, questions on demand, location, screen film |
| tests/image.sh, full and lite | pass |
| Aurora, 7 windows, 350 quick clicks on the bar, before and after | 0.35 s and 0.32 s of CPU; Alt+Tab 84 times 0.36 s and 0.38 s; at rest 0; 14 to 15 MB |
| Core on the ARM64 machine: calls, owners, as nixbox and root | 0 wrong; `phone location` with a stand-in; opening ~/Android asks for the files |

**Not tried**: a real phone; camera pictures; `phone record` from Linux; Android 13 to 15.

## 2026-12-31: NixBox Dev 0.2.8, two NixBox apps at the same time

0.2.7 stayed at "Starting the desktop" on a Motorola XT2533-4 (SM7435, Android 16, kernel 6.6) while NixBox Beta ran. X also listens on the abstract name `@/tmp/.X11-unix/X0`. Abstract names are one space for all apps of a phone, so the second X found it taken ("server already running") and ended. It could happen with any two of NixBox, Beta and Dev; 0.2.7 did not bring it. The core now ends each abstract name with "~" and the number of the app, and takes that off again where a program asks for the name.

| Check | Result |
|---|---|
| Emulated ARM64, name held by another program, old core | no X, as on the phone |
| The same, new core; and new core with the name free | desktop and dashboard run, no failed units |
| tests/names.c there, as nixbox and as root | 0 wrong |
| The phone, Beta left running | desktop and dashboard seen after about 10 s |

Two NixBox at once still share the ports: only the first gets 8022 for ssh.

### Firefox ended after a while on x.com and Google (same phone, 0.2.8 not yet with this fix)

It was killed, it did not crash: exit status 152, SIGXCPU. Once a page has sound, Firefox sets RLIMIT_RTTIME to 50 ms for all of itself and asks rtkit for a real-time thread. rtkit can give none here, but Firefox's GPU thread (`zfq0`, Mesa's zink) was seen as SCHED_FIFO 50 for moments; nothing in the guest can set that, so it is taken to be the phone's graphics driver. More than 50 ms of that and the kernel kills Firefox. The core now takes the limit without setting it, as with RLIMIT_NPROC.

| Check on the phone | Result |
|---|---|
| Firefox from the desktop's session, x.com and Google | ended with 152 after 8 s; a second time alive after 40 s |
| A page with sound and much drawing, 22 s, as it is | 152 after 14 s, 152 after 18 s, alive |
| The same, the limit kept away by a preloaded library | alive 3 of 3 |
| tests/calls.c with the new core | 0 wrong; with the old one the new check fails |

### Sandboxes: filters and namespaces (0.2.8)

This kernel has no user namespaces, no pid namespaces and no Landlock (`/proc/config.gz`). Seccomp filters work.

- `core/guest.c`: a program's filter goes to the kernel with a head that lets the core's own calls pass; the core judges the calls it does itself by the same program. Over exec the filters travel in a memfd.
- `core/ns.c`: user, mount, net, uts and ipc namespaces as bookkeeping of the core; cgroup only in name. In a pid namespace made by clone the first process is number 1 (`count()`: a filter more, only there); Chrome checks for that, and for `/proc/self/ns/*`, which Android hides. The mount table is a shared file in `/run/nixbox/ns`. `setns` is refused.
- Programs under `/usr/lib/systemd` keep the old answers (`plain()`), so units start as before.
- **No wall:** the kernel knows nothing of these namespaces, and code that jumps to the core's own syscall instruction passes the filters.
- bwrap puts the old magic 0xC0ED0000 in its mount flags and names targets by `/proc/self/fd/N`. A mount over another one hides it, also when the root moves.

| Check on the phone, new core started by adb (run-as), app not installed | Result |
|---|---|
| tests/spaces.sh (unshare, chroot, bwrap, bwrap in bwrap, 40 bwrap, 8 at once) | 0 wrong; a start with bwrap 31 ms, without 5 ms |
| tests/filters.c, calls.c, names.c | 0 wrong; a stat with 3 filters 4.7 us |
| Firefox window with its sandbox, sound and drawing, 26 s; drawing only, 17 s | alive; WebGL and canvas right, 47 fps, no bar; a second filter on its child processes |

| Chrome 159 with its sandbox: page without a window; window on the phone's GPU | page right; WebGL on Turnip Adreno 710, pixel right; 3 filters on page processes, 1 without its sandbox |

Before (core of 1220c30) and after, big cores, best of 4 runs of 7: getpid, read, mmap, socket as before; stat, open, access, create a file within 15 % either way, runs differ as much; a thread, fork, starting a program 3 to 5 % slower. Browsers: see the numbers below.

- A build that failed left the old core in place, and tests then passed on that: `core/build.sh` now deletes its output first.
- In the filter, calls that come after "These trap wherever they come from" also catch the core's own: a check for `socket` there killed Chrome (tests/calls.c has a test now).
- Chrome's GPU process crashes without a window (`--headless` with the GPU switches), also on the core before this.
- Firefox started 0.7 s later than before, with the same processor time: it makes a process with its own users that ends at once, and `ns_started` waited the full half second for it, as an ended process is there until its parent takes note. Now one without a readable environment counts as ended (test in tests/calls.c). Start to page after that, 10 each: 2.59 s before, 2.56 s now.
- Linux was in UTC whatever the phone's zone. The app now sets `/etc/localtime` (`Box.zone`) and follows changes, unless another zone was chosen in Linux. Found while X refused a Google login ("not allowed to log in at this time", said by X's own page after Google's part); whether the zone had to do with it is not known.
- Images switch the browsers' sandboxes on only when `/proc/self/ns/user` exists, so a new Linux in an old app still works.

In the installed app (untrusted_app domain, 0.2.8): bwrap, Chrome and Firefox with their sandboxes work. **Not tried**: Electron.
