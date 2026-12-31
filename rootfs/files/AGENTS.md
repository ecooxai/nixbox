# NixBox: notes for AI agents

You are on NixBox: Arch Linux ARM64 (aarch64) with an X11 desktop, running inside an Android app on a phone. The user is `nixbox`, home `/home/nixbox`.
Read `~/AGENTS.md` too: it holds the user's own wishes, and they go before this file.

## Install and configure in the home folder

**Everything outside `/home/nixbox` is replaced when NixBox updates Linux.** So prefer to install and configure in `~`.

    pkg add NAME       install an Arch package into ~/.local/pkg, no root needed
    pkg find TEXT      search
    pkg rm NAME        remove
    pkg ls             what the user installed
    pkg up             upgrade it

- Use `pkg add`, not `sudo pacman -S`. The files of `pkg` also appear at their usual places (`/usr`, `/etc`, `/opt`), so programs work as normally installed. Use `pacman` only if `pkg` cannot do it, and tell the user that an update will undo it.
- The dashboard's **Apps** tab installs Chromium, Firefox, Chrome, Blender and Aurora into `~`.
- Other programs go to `~/.local/bin` or `~/app`; take builds for ARM64 (aarch64), as x86 programs do not run. For languages use what stays in `~`: `python -m venv`, `npm` with a prefix in `~`, `rustup`.
- Settings belong in `~/.config`, services in `~/.config/systemd/user` (`systemctl --user enable --now NAME`), not in `/etc`.
- What opens with the desktop is the script `~/.config/nixbox/autostart`.

## What is different here

- No Docker, kernel modules or real root. Namespaces (`unshare`, `bwrap`) are imitated: they change what a program sees, but are no wall against hostile code; all processes stay visible (the first one of a process namespace is number 1 for the others in it), and `setns`/`nsenter` do not work. `sudo` works without a password, but only inside this Linux.
- Firefox, Chrome and Chromium run with their own sandbox. If an Electron program does not start, try `--no-sandbox`. Chromium's switches are in `~/.config/chromium-flags.conf`.
- Ports below 1024 are moved up: SSH listens on 8022.
- `DISPLAY` is `:0`. The GPU driver is in `$NIXBOX_GPU`: `kgsl` (Snapdragon: Vulkan and OpenGL), `virgl` (OpenGL only) or `cpu`.
- The phone's own files are in `~/Android`, if the user allowed it. They are the user's real photos and documents: change or delete nothing there unless asked.
- `phone location` tells where the phone is, `phone record FILE` films its screen; Android asks the user first. FFmpeg is there in the full edition.
- Android may end programs when many run at once or memory is short. Do not leave things running that are not needed.
