#!/bin/bash
# Does the desktop survive fast taps on its top bar? tests/taps.sh AURORA-WM [seconds] [runs]: X with our driver, built for this computer, in containers. No phone needed.
set -euo pipefail; export XS=${XS-74,108,150,188,226,264,302} ICONS=${ICONS-150,188,226,264,302}   # where the workspaces and the five windows are in the bar
here=$(cd "$(dirname "$0")" && pwd); wm=$(realpath "${1:?the program aurora-wm for this computer}"); O=${OUT:-$(mktemp -d)}; mkdir -p "$O"; O=$(realpath "$O")
docker image inspect nixbox-touch >/dev/null 2>&1 || printf 'FROM ghcr.io/archlinux/archlinux:latest\nRUN pacman -Syu --noconfirm --needed base-devel xorg-server xorg-server-devel xorg-xprop xorg-xrdb xterm imagemagick python ttf-dejavu >/dev/null\n' | docker build -q -t nixbox-touch - >/dev/null
mkdir -p "$O/m/drivers"; sed '/arm_neon.h/d; /const uint8x16_t t = vld1q_u8/,/^    }$/d' "$here/../xdriver/nixbox_drv.c" > "$O/drv.c"; cp "$here/../xdriver/proto.h" "$O/"
docker run --rm -v "$O:/o" nixbox-touch sh -c 'gcc -w -O2 -fPIC -shared $(pkg-config --cflags xorg-server) -o /o/m/drivers/nixbox_drv.so /o/drv.c'
r=0; p=(); for s in $(seq "${3:-3}"); do docker run --rm -e XS -e ICONS -v "$wm:/aurora-wm:ro" -v "$O/m:/m:ro" -v "$O:/out" -v "$here:/t:ro" -v "$here/../rootfs/files/etc/X11/nixbox.conf:/etc/X11/nixbox.conf:ro" nixbox-touch timeout 100 python3 /t/taps.py "${2:-30}" $s & p+=($!); done
for i in "${p[@]}"; do wait "$i" || r=1; done; [ $r = 0 ] && echo "PASS taps" || echo "FAIL taps"; echo "pictures: $O"; exit $r
