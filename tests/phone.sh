#!/bin/bash
# Checks the basic functions of the running system on the phone, over SSH.
here=$(dirname "$0")
"$here/ssh.sh" 'bash -l' <<'T'
ok() { if [ "$2" = "$3" ]; then echo "PASS $1"; else echo "FAIL $1: got '$2', want '$3'"; fi; }
has() { if grep -qE "$3" <<< "$2"; then echo "PASS $1"; else echo "FAIL $1: $2"; fi; }
ok user "$(id -un):$(id -u)" nixbox:1000
ok kernel "$(uname -r)" 7.4.0-nixbox
ok sudo "$(sudo -n id -u 2>&1)" 0
ok sudo-write "$(sudo -n sh -c 'echo x > /etc/nbtest && cat /etc/nbtest && rm /etc/nbtest' 2>&1)" x
ok storage-link "$(readlink ~/Android)" /android/storage
has storage-list "$(ls /android/storage/ 2>&1 | tr '\n' ' ')" 'Download|DCIM'
f=~/Android/Download/.nixbox-test; ok storage-write "$(echo hi > $f && cat $f; rm -f $f)" hi
cd /tmp; echo data > hl1; ln -f hl1 hl2; ok hardlink "$(cat hl2)" data; rm -f hl1 hl2
ok dotdot "$(cat /etc/../../../../etc/hostname)" nixbox
has ps "$(ps -e -o comm= | sort -u | tr '\n' ' ')" 'Xorg.*'
has dns "$(getent hosts archlinuxarm.org 2>&1)" '[0-9]'
has https "$(curl -sSI -m 15 https://archlinuxarm.org 2>&1 | head -1)" 'HTTP'
has x11 "$(xdpyinfo 2>&1 | grep dimensions)" '[0-9]{3,}x[0-9]{3,}'
has touch "$(xinput list 2>&1 | grep touch)" touch
has sound "$(pactl list short sinks 2>&1)" speaker
has mic "$(pactl list short sources 2>&1)" mic
has notice "$(bash -ic true 2>/dev/null)" 'pkg i'
has python-free "$(pacman -Q python 2>&1)" 'not found'
ok systemd "$(systemctl is-system-running 2>&1)" running
ok systemd-user "$(systemctl --user is-system-running 2>&1)" running
ok systemd-run "$(sudo -n timeout 20 systemd-run --wait --pipe -q echo hi 2>&1)" hi
has journal "$(sudo -n journalctl -b -n 3 --no-pager 2>&1)" 'nixbox'
s=$(date +%s%N); sudo -n true; ok sudo-fast "$(( ($(date +%s%N) - s) / 1000000 < 1000 ))" 1
has clipboard "$(pgrep -a clipboard)" nixbox/clipboard
T
