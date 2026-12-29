#!/bin/bash
# Turns the installed packages into the root file system of the app: our files, users, no ballast, one archive.
# EDITION=full adds Chromium, which opens with the desktop; EDITION=lite is the desktop alone. Runs nothing of ARM64: pacman of x86-64
# installs the packages, and what their scripts would do is done here.
set -euo pipefail
HERE=$(cd "$(dirname "$0")" && pwd); W=${NIX_WORK:-$HOME/nixbox-work}; E=${EDITION:-full}; O=$W/image-$E; VERSION=${VERSION:-$(date +%Y.%m.%d)}; [[ $E == full || $E == lite ]]
PRE=${PREBUILT_ROOTFS:-}
sudo rm -rf "$O"
if [ -n "$PRE" ]; then
    # Overlay our files on top of an already stripped release image (for example the experimental Vulkan rebuild).
    sudo cp -a --reflink=auto "$PRE" "$O"
    # The stock release has vulkaninfo/vkcube/glxinfo but not the two benchmarks; add them through pacman (no ARM64 code runs).
    docker run --rm -v "$O:/new" -v "$W/pkgcache:/cache" ghcr.io/archlinux/archlinux:latest bash -ec '
      K=/new/etc/pacman.d/gnupg; rm -rf $K; pacman-key --gpgdir $K --init >/dev/null 2>&1; pacman-key --gpgdir $K --populate-from /new/usr/share/pacman/keyrings --populate archlinuxarm >/dev/null 2>&1
      printf "[options]\nArchitecture = aarch64\nDisableSandbox\nSigLevel = Required DatabaseOptional\n" > /tmp/p.conf; for r in core extra alarm aur; do printf "[$r]\nServer = http://mirror.archlinuxarm.org/\$arch/\$repo\n" >> /tmp/p.conf; done
      mkdir -p /tmp/hooks; for h in $(cd /new/usr/share/libalpm/hooks 2>/dev/null && ls); do ln -s /dev/null /tmp/hooks/$h; done
      P="pacman --root /new --config /tmp/p.conf --cachedir /cache --gpgdir $K --hookdir /tmp/hooks --noconfirm"
      if ! $P -Q glmark2 vkmark >/dev/null 2>&1; then
        $P -Sy --noscriptlet --needed glmark2 vkmark 2>&1 | grep -vE "chroot|call to execv|command failed|downloading|^\(|^:: |^$" || true
      fi
      $P -Q glmark2 vkmark >/dev/null'
else
    sudo cp -a --reflink=auto "$W/rootfs" "$O"
    # Aurora: the latest release. AURORA=v0.6.7 takes that one, AURORA_DIR=… an unpacked archive of your own build
    A=$(mktemp -d); trap 'rm -rf "$A"' EXIT
    if [ -n "${AURORA_DIR:-}" ]; then cp -r "$AURORA_DIR/." "$A/"; echo "Aurora: $AURORA_DIR"; else
        G=https://github.com/ecooxai/aurora-wm/releases; V=${AURORA:-$(basename "$(curl -fsSL --retry 3 -o /dev/null -w '%{url_effective}' $G/latest)")}
        [[ $V == v[0-9]* ]] || { echo "no release of Aurora found: $V" >&2; exit 1; }
        N=aurora-wm-$V-linux-aarch64.tar.gz; for f in "$N" "$N.sha256"; do curl -fsSL --retry 3 -o "$W/dl/$f" "$G/download/$V/$f"; done
        (cd "$W/dl" && [ "$(sha256sum < "$N" | cut -d' ' -f1)" = "$(cut -d' ' -f1 "$N.sha256")" ]) || { echo "$N: wrong checksum" >&2; exit 1; }; echo "Aurora: $V"; tar xzf "$W/dl/$N" -C "$A" --strip-components=1
    fi
    docker run --rm -v "$O:/new" -v "$W/pkgcache:/cache" -v "$A:/aurora" ghcr.io/archlinux/archlinux:latest bash -ec '
      pacman -Sy --noconfirm --needed glib2 shared-mime-info desktop-file-utils gtk-update-icon-cache >/dev/null 2>&1
      # Our copy of the package list and of its keys; no scripts, no hooks: they are programs of ARM64
      K=/new/etc/pacman.d/gnupg; rm -rf $K; pacman-key --gpgdir $K --init >/dev/null 2>&1; pacman-key --gpgdir $K --populate-from /new/usr/share/pacman/keyrings --populate archlinuxarm >/dev/null 2>&1
      printf "[options]\nArchitecture = aarch64\nDisableSandbox\nSigLevel = Required DatabaseOptional\n" > /tmp/p.conf; for r in core extra alarm aur; do printf "[$r]\nServer = http://mirror.archlinuxarm.org/\$arch/\$repo\n" >> /tmp/p.conf; done
      mkdir -p /tmp/hooks; for h in $(cd /new/usr/share/libalpm/hooks; ls); do ln -s /dev/null /tmp/hooks/$h; done
      P="pacman --root /new --config /tmp/p.conf --cachedir /cache --gpgdir $K --hookdir /tmp/hooks --noconfirm"
      [ "$1" = lite ] || $P -S --noscriptlet --needed chromium 2>&1 | grep -vE "chroot|call to execv|command failed|downloading|^\(|^:: |^$" || true
      [ "$1" = lite ] || $P -Q chromium
      # Taken out through pacman, so that its database stays true and pkg can bring them back. Nothing we run needs them, and LLVM only the Mesa of Arch.
      for p in python binutils llvm-libs; do $P -Q $p >/dev/null 2>&1 && $P -Rdd --noscriptlet $p >/dev/null 2>&1; done; ! $P -Q llvm-libs 2>/dev/null
      glib-compile-schemas /new/usr/share/glib-2.0/schemas; update-mime-database /new/usr/share/mime >/dev/null 2>&1; update-desktop-database /new/usr/share/applications
      for t in /new/usr/share/icons/*/index.theme; do gtk-update-icon-cache -qf "${t%/*}" || true; done
      cd /aurora; PATH=/tmp/bin:$PATH NO_RESTART=1 sh ./install.sh >/dev/null 2>&1 || true; test -x /usr/local/bin/aurora-wm; test -x /usr/bin/aurora-wm-session
      cp -a /usr/local/. /new/usr/local/; cp /usr/bin/aurora-wm-session /new/usr/bin/; cp /usr/share/applications/aurora* /new/usr/share/applications/; cp /etc/fonts/conf.d/*aurora* /new/etc/fonts/conf.d/; mkdir -p /new/usr/share/xsessions; cp /usr/share/xsessions/aurora* /new/usr/share/xsessions/' _ "$E"
fi
sudo cp -r --no-preserve=ownership "$HERE/files/." "$O/"
[ -e "$W/out/mesa/usr/lib/nixbox/mesa-ours" ] && sudo rm -f "$O"/usr/lib/libgallium-*.so && sudo cp -a --no-preserve=ownership "$W/out/mesa/." "$O/"
[ -d "$W/out/xdriver" ] && sudo cp -a --no-preserve=ownership "$W/out/xdriver/." "$O/"
[ -d "$W/out/vulkan" ] && sudo cp -a --no-preserve=ownership "$W/out/vulkan/." "$O/"
if [ -z "$PRE" ]; then
    T="--target=aarch64-linux-gnu -fuse-ld=lld -s -nostdlib -Wno-incompatible-library-redeclaration"; R=$W/rootfs
    clang-15 $T -shared -fPIC -Os -o "$W/out/libpkgroot.so" "$HERE/src/pkgroot.c"; clang-15 $T -shared -fPIC -Os -fno-builtin -fvisibility=hidden -o "$W/out/libmanager.so" "$HERE/src/manager.c"
    clang-15 $T --sysroot="$R" -O2 -fPIE -pie -Wl,-dynamic-linker,/lib/ld-linux-aarch64.so.1 -o "$W/out/clipboard" "$R"/usr/lib/{Scrt1,crti}.o "$HERE/src/clipboard.c" -L"$R/usr/lib" -lX11 -lXfixes -lc "$R/usr/lib/crtn.o"
    sudo install -m755 "$W/out/"{libpkgroot.so,libmanager.so,clipboard} "$O/usr/lib/nixbox/"
else
    # A release image already carries NixBox's helper binaries; keep those and only add our overlay.
    sudo chmod 755 "$O"/usr/lib/nixbox/{init,session,gpu-probe,clipboard,libmanager.so,libpkgroot.so} "$O"/usr/bin/nixbox-vulkan-{run,diag} 2>/dev/null || true
fi
# Normalise ownership, including images copied from a prebuilt base extracted by a normal user.
sudo chown -R -h 0:0 "$O"
sudo "$HERE/units.sh" "$O"
sudo bash -ec 'cd "$1"; E=$2
  echo "$3-$E" > usr/lib/nixbox/version; [ $E = lite ] || printf "# Opens with the desktop. Edit it, or empty it to start with the desktop alone.\nchromium --start-maximized &\n" > usr/lib/nixbox/autostart
  if ! grep -q ^nixbox: etc/passwd; then
    echo "nixbox:x:1000:1000::/home/nixbox:/bin/bash" >> etc/passwd; echo "nixbox:x:1000:" >> etc/group; echo "nixbox:!*::" >> etc/gshadow; sed -i "s/^wheel:x:\([0-9]*\):.*/wheel:x:\1:nixbox/" etc/group; sed -i "s/^\(wheel:[^:]*:[^:]*\):.*/\1:nixbox/" etc/gshadow
    echo "nixbox:$(openssl passwd -6 nixbox):20000:0:99999:7:::" >> etc/shadow
  fi
  mkdir -p home/nixbox/.config android run/user/1000 run/nixbox var/log/nixbox; cp -r etc/skel/.bash* home/nixbox/; ln -sfn /android/storage home/nixbox/Android; chmod 700 home/nixbox; chown -R -h 1000:1000 home/nixbox run/user/1000 var/log/nixbox
  chown 0:0 etc/sudoers.d/nixbox; chmod 440 etc/sudoers.d/nixbox; echo nixbox > etc/hostname; printf "127.0.0.1 localhost nixbox\n::1 localhost\n" > etc/hosts; rm -rf tmp/* etc/pacman.d/gnupg/S.* etc/ld.so.cache
  sed -i "s/^#\?DisableSandbox.*//; s/^\[options\]/[options]\nDisableSandbox\nParallelDownloads = 5/; s/^CheckSpace/#CheckSpace/" etc/pacman.conf
  sed -i "s|^#\?NoExtract.*|NoExtract = usr/share/man/* usr/share/doc/* usr/share/gtk-doc/* usr/share/info/* usr/share/locale/* !usr/share/locale/locale.alias usr/share/gir-1.0/* usr/share/i18n/locales/* !usr/share/i18n/locales/en_US|" etc/pacman.conf
  rm -rf usr/share/{man,doc,gtk-doc,info,gir-1.0,i18n/locales/[!e]*,help,zsh,fish,vim} usr/include usr/lib/*.a usr/lib/*.o usr/lib/udev/hwdb* usr/lib/systemd/{boot,catalog} usr/lib/{cmake,pkgconfig,girepository-1.0} usr/share/{pkgconfig,cmake,iso-codes,glib-2.0/codegen} var/cache/* var/log/*.log usr/lib/firmware usr/lib/libteflon.so boot/* var/lib/pacman/sync etc/ssh/ssh_host_*
  find usr/share/locale -mindepth 1 -maxdepth 1 -type d ! -name "en*" -exec rm -rf {} +
  [ ! -d usr/lib/chromium/locales ] || find usr/lib/chromium/locales -name "*.pak*" ! -name "en-*" -delete
  mkdir -p var/log/nixbox var/cache/pacman/pkg
  rm -rf dev/* 2>/dev/null || true
  # A release base may already have /proc and /sys as symlinks; never follow them into the host.
  if [ -d proc ] && [ ! -L proc ]; then rm -rf proc; else rm -f proc; fi
  if [ -d sys ] && [ ! -L sys ]; then rm -rf sys; else rm -f sys; fi
  ln -s /proc proc; ln -s /sys sys; mkdir -p dev/shm
  for n in null zero full random urandom tty ptmx pts kgsl-3d0 mali0 dma_heap; do ln -s /dev/$n dev/$n; done; ln -s /proc/self/fd dev/fd; for i in 0:stdin 1:stdout 2:stderr; do ln -s /proc/self/fd/${i%%:*} dev/${i##*:}; done
  rm -rf android/storage; ln -s /storage/emulated/0 android/storage; : > etc/machine-id; rm -f etc/resolv.conf; printf "nameserver 8.8.8.8\nnameserver 1.1.1.1\n" > etc/resolv.conf' _ "$O" "$E" "$VERSION"
echo "$E $VERSION: $(sudo du -sh "$O" | cut -f1)"
sudo tar -C "$O" --numeric-owner -cf - . | zstd -q -T0 -B32M --ultra -${LEVEL:-19} -f -o "$W/out/rootfs-$E.tar.zst"; ls -lh "$W/out/rootfs-$E.tar.zst"
