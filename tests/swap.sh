#!/bin/bash
# Replacing Linux keeps the home folder: app/src/org/nixbox/Swap.java on this computer, no phone. Needs /tmp and /dev/shm to be different file systems.
set -euo pipefail
here=$(cd "$(dirname "$0")" && pwd); T=$(mktemp -d); S=$(mktemp -d -p /dev/shm); trap 'chmod -R u+rwx "$T" "$S"; rm -rf "$T" "$S"' EXIT; mkdir -p "$T/src/org/nixbox"; cp "$here/../app/src/org/nixbox/Swap.java" "$T/src/org/nixbox/"
cat > "$T/src/org/nixbox/T.java" <<'J'
package org.nixbox; import java.io.File;
class T { public static void main(String[] a) throws Exception { File r = new File(a[1]), old = new File(r + ".old");
    if (a[0].equals("settle")) { Swap.settle(r); return; }
    Swap.home(old, r, m -> System.err.println("  log: " + m)); if (a[0].equals("home")) return; new File(r, ".complete").createNewFile(); if (a[0].equals("swap")) Swap.settle(r); } }
J
javac -d "$T/c" "$T"/src/org/nixbox/*.java; J="java -cp $T/c org.nixbox.T"
list() { (cd "$1/home"; find . -type l -printf '%p %y %l\n' -o ! -type p -printf '%p %y %m %TY%Tm%Td%TH%TM%.2TS\n' | sort; find . -type f -perm -400 -exec md5sum {} + | sort); }
make() { # NAME [other file system]
    r=$T/$1; o=$r.old; mkdir -p "$r/home/nixbox"; echo new > "$r/v"; echo fresh > "$r/home/nixbox/.bashrc"; if [ -n "${2:-}" ]; then mkdir "$S/$1"; ln -s "$S/$1" "$o"; else mkdir "$o"; fi
    mkdir -p "$o/home/nixbox/.config/a b" "$o/home/nixbox/ro"; echo old > "$o/v"; touch "$o/.complete"; ( cd "$o/home/nixbox"; echo mine > .bashrc; head -c 3000000 /dev/urandom > big; echo x > "a b"; echo s > ro/f; echo k > shut; chmod 755 "a b"; chmod 000 shut; chmod 500 ro; ln -s /nowhere link; mkfifo pipe; touch -d 2020-01-02 big; chmod 700 . )
    mkdir -p "$o/usr/ro"; touch "$o/usr/ro/f"; chmod 500 "$o/usr/ro"; chmod 555 "$o/."        # as systemd leaves it on the phone
    want=$(list "$o"); }
end() { [ "$(cat "$r/v")" = "$2" ] && [ "$(list "$r")" = "$want" ] && [ ! -e "$o" ] && [ -e "$r/.complete" ] && echo "PASS $1" || { echo "FAIL $1"; diff <(echo "$want") <(list "$r") || true; bad=1; }; }
bad=0
make plain; $J swap "$r"; end "moved" new
make other x; $J swap "$r"; end "cannot be moved: copied" new
make busy; (for i in {1..300}; do mkdir -p "$r/home/nixbox/.cache" 2>/dev/null || true; sleep .002; done) & $J swap "$r"; wait; rmdir "$r/home/nixbox/.cache" 2>/dev/null || true; touch -r "$T/plain/home/nixbox" "$r/home/nixbox"; want=$(sed 's/^\. .*//;s/^\.\/nixbox d .*//' <<< "$want"); got=$(list "$r" | sed 's/^\. .*//;s/^\.\/nixbox d .*//'); [ "$got" = "$want" ] && [ "$(cat "$r/v")" = new ] && echo "PASS something makes the folder anew meanwhile" || { echo "FAIL busy"; bad=1; }
make early; $J settle "$r"; end "cut off before the home folder: the old one is back" old
make moved; $J home "$r"; $J settle "$r"; end "cut off after the move" new
make copied x; $J nosettle "$r"; $J settle "$r"; end "cut off after the copy" new
make gone; chmod -R u+rwx "$o/home"; chmod u+w "$o"; rm -rf "$o/home" "$r/home"; $J settle "$r" 2>/dev/null && { echo "FAIL lost home"; bad=1; } || { [ -e "$o/v" ] && echo "PASS no home folder anywhere: nothing deleted"; }
exit $bad
