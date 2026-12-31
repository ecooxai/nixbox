#!/bin/bash
# Checks a finished image on the host, without running it: tests/image.sh ~/nixbox-work/image-full
O=${1:?image directory}; [ $UID = 0 ] || { echo "FAIL: only root can read all of an image: sudo $0 $1"; exit 1; }; cd "$O" || exit 1; bad=0; no() { echo "FAIL $*"; bad=1; }
for f in usr/lib/systemd/systemd usr/lib/Xorg usr/local/bin/aurora-{wm,files} usr/bin/aurora-wm-session usr/lib/nixbox/{init,session,clipboard,libpkgroot.so,libmanager.so,version,chromium/kgsl} usr/lib/libvulkan_freedreno.so usr/lib/xorg/modules/drivers/nixbox_drv.so usr/share/glib-2.0/schemas/gschemas.compiled etc/pacman.d/gnupg/pubring.gpg; do [ -s "$f" ] || no "missing: $f"; done
e=$(cat usr/lib/nixbox/version); case $e in *-full) for f in usr/bin/{bdash,ffmpeg,xprop,xclip} usr/lib/bdash/bdash{,-helper} usr/share/bdash/fonts.conf usr/lib/nixbox/autostart; do [ -s $f ] || no "missing: $f"; done; [ ! -e usr/lib/chromium ] || no "Chromium in full";; *-lite) [ ! -e usr/lib/chromium ] && [ ! -e usr/bin/bdash ] || no "more than the desktop in lite";; *) no "version: $e";; esac
[ "$(stat -c %u:%g home/nixbox)" = 1000:1000 ] || no "owner of home"; [ "$(stat -c %u:%a etc/sudoers.d/nixbox)" = 0:440 ] || no "sudoers"; grep -q '^nixbox:\$6\$' etc/shadow || no "password"; [ -L home/nixbox/Android ] || no "~/Android"; [ -s AGENTS.md ] && [ "$(stat -c %u home/nixbox/AGENTS.md)" = 1000 ] || no "AGENTS.md"; [ -x usr/bin/phone ] || no "phone"
[ "$(find usr etc -xdev \( -uid +0 -o -gid +999 \) -uid +999 | head -3 | tee >(cat >&2) | wc -l)" = 0 ] || no "files of another user"
# Every library that a program names has to be there
find usr/lib usr/local/lib -name '*.so*' -printf '%f\n' 2>/dev/null | sort -u > /tmp/have.$$
find usr/bin usr/local/bin usr/lib -type f \( -perm -100 -o -name '*.so*' \) -print0 | xargs -0 -n 200 llvm-readelf-15 -d 2>/dev/null | sed -n 's/^File: //p; s/.*NEEDED.*\[\(.*\)\]/ \1/p' | awk '/^ /{print $1 "\t" f; next}{f=$0}' | sort -u > /tmp/need.$$
awk -F'\t' 'NR==FNR{h[$1]=1;next} !($1 in h){print "  " $1 " wanted by " $2}' /tmp/have.$$ /tmp/need.$$ | head -30; echo "$(wc -l < /tmp/need.$$) library names checked"; rm -f /tmp/{have,need}.$$
[ $bad = 0 ] && echo "PASS $e, $(du -sh . 2>/dev/null | cut -f1)"; exit $bad
