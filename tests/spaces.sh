#!/usr/bin/bash
# Namespaces as the core keeps them, with the programs that use them: unshare and bwrap. Run it in the guest, as the user nixbox
bad=0; ck() { local n=$1 want=$2 got; shift 2; got=$("$@" 2>&1); if [ "$got" = "$want" ]; then echo "PASS $n"; else echo "FAIL $n: wanted '$want', got '${got:0:300}'"; bad=$((bad + 1)); fi; }
T=$(mktemp -d /tmp/spaces.XXXX); cd $T; echo outside > file; mkdir dir empty; echo inner > dir/in; ln -s $T/dir/in link; I="$(id -u) $(id -g)"
ck "user: nobody before the map" "65534 65534" unshare -U sh -c 'echo $(id -u) $(id -g)'
ck "user: root by a map" "0 0 0" unshare -Ur sh -c 'echo $(id -u) $(id -g) $(stat -c %u file)'
ck "user: the map" "0 $(id -u) 1" unshare -Ur sh -c 'set -- $(cat /proc/self/uid_map); echo $*'
ck "user: outside nothing changed" "$I 0" sh -c 'echo $(id -u) $(id -g) $(stat -c %u /etc)'
ck "user: files of others are nobody's" 65534 unshare -Ur stat -c %u /etc
ck "user: one in another" "1000" unshare -Ur unshare -U --map-user=1000 id -u
ck "user: another number" differs sh -c '[ "$(readlink /proc/self/ns/user)" = "$(unshare -U readlink /proc/self/ns/user)" ] || echo differs'
ck "uts: a host name of its own" "box $(uname -n)" sh -c 'echo $(unshare -Uru sh -c "echo box > /dev/null; exec setpriv --reuid 0 bwrap --bind / / --unshare-uts --hostname box uname -n") $(uname -n)'
ck "mount: not without rights" 1 sh -c 'mount --bind dir empty 2>/dev/null; [ -e empty/in ]; echo $?'
ck "mount: bind" "inner no" sh -c 'echo $(unshare -Urm sh -c "mount --bind dir empty; cat empty/in") $([ -e empty/in ] || echo no)'
ck "mount: ls, cd and pwd in it" "in $T/empty" unshare -Urm sh -c 'mount --bind dir empty; cd empty; echo $(ls) $(/usr/bin/pwd)'
ck "mount: tmpfs is empty, and gone after" "0 outside" sh -c 'echo $(unshare -Urm sh -c "mount -t tmpfs none $PWD; ls $PWD | wc -l") $(cat file)'
ck "mount: umount" "0 1" unshare -Urm sh -c 'mount -t tmpfs none dir; a=$(ls dir | wc -l); umount dir; echo $a $(ls dir | wc -l)'
ck "mount: read-only" "no inner" unshare -Urm sh -c 'mount --bind dir empty; mount -o remount,bind,ro empty; (echo x > empty/in) 2>/dev/null || echo no $(cat empty/in)'
ck "mount: a link leads to what is mounted" "outside" unshare -Urm sh -c 'mount --bind file dir/in; cat link'
ck "mount: listed" "$T/empty" unshare -Urm sh -c 'mount --bind dir empty; grep -o "[^ ]*/empty" /proc/self/mountinfo'
ck "chroot" "inner" unshare -Urm sh -c 'mkdir -p dir/usr dir/proc; ln -s usr/lib dir/lib; mount --bind /usr dir/usr; chroot dir /usr/bin/cat /in'
ck "net: nobody is reached" "Network is unreachable" unshare -Urn bash -c '(echo > /dev/tcp/127.0.0.1/9) 2>&1 | head -1 | sed "s/.*: //"'
B="bwrap --ro-bind /usr /usr --symlink usr/lib /lib --symlink usr/bin /bin --symlink usr/lib /lib64 --proc /proc --dev /dev --tmpfs /tmp"
ck "bwrap: a program runs" hello $B echo hello
ck "bwrap: it sees only what it was given" "bin dev lib lib64 proc tmp usr" $B sh -c 'echo $(ls /)'
ck "bwrap: /tmp is its own" 0 $B sh -c 'ls /tmp | wc -l'
ck "bwrap: and can be written" ok $B sh -c 'echo ok > /tmp/a; cat /tmp/a'
ck "bwrap: /usr cannot" "Read-only file system" $B sh -c 'touch /usr/x 2>&1 | sed "s/.*: //"'
ck "bwrap: the home folder is not there" 2 $B sh -c 'ls /home /etc 2>&1 | grep -c "No such"'
ck "bwrap: devices" "ok 3" $B sh -c 'echo x > /dev/null; head -c 3 /dev/zero | wc -c | sed "s/^/ok /"'
ck "bwrap: all namespaces" "0 box /" $B --unshare-all --uid 0 --gid 0 --hostname box sh -c 'echo $(id -u) $(uname -n) $PWD'
ck "bwrap: a folder under another name" inner $B --bind $T/dir /data --chdir /data sh -c 'cat in; echo new > made'
ck "bwrap: written there, seen outside" new cat dir/made
ck "bwrap: bwrap in it" deep $B --bind / /all bwrap --bind /all / echo deep
ck "bwrap: in it, with what it sees" five $B bwrap --bind / / echo five
ck "bwrap: in it, twice deeper" "six 0" bwrap --bind / / bwrap --bind / / --tmpfs /tmp bwrap --bind / / sh -c 'echo six $(ls /tmp | wc -l)'
ck "/proc/self/ns has files" "user pid ipc net mnt uts" sh -c 'for i in user pid ipc net mnt uts; do [ -e /proc/self/ns/$i ] && [ "$(stat -Lc %i /proc/self/ns/$i)" = "$(readlink /proc/self/ns/$i | tr -dc 0-9)" ] && : < /proc/self/ns/$i && echo $i; done | xargs'
ck "bwrap: number 1 in its own processes" "1 1 bwrap" $B --unshare-pid --as-pid-1 bash -c 'echo $(sh -c "echo \$PPID") $$ bwrap' 
ck "bwrap: signals to number 1" "got it, gone" $B --unshare-pid --as-pid-1 bash -c 'trap "echo -n got it," USR1; (kill -USR1 1); sleep .1; kill -0 1 && echo " gone"'
ck "bwrap: a script" "script /data/s" sh -c 'printf "#!/usr/bin/sh\necho script \$0\n" > dir/s; chmod 755 dir/s; exec "$@"' x $B --bind $T/dir /data /data/s
ck "chroot in a folder that is no mount" "in usr / 0" unshare -Ur sh -c 'mkdir -p c/usr/bin c/usr/lib; cp /usr/bin/busybox c/usr/bin/ 2>/dev/null || cp /usr/bin/bash c/usr/bin/; cp -L /usr/lib/ld-linux-aarch64.so.1 /usr/lib/lib{readline,ncursesw,c}.so* c/usr/lib/ 2>/dev/null; ln -s usr/lib c/lib; echo > c/in; chroot c /usr/bin/bash -c "echo in usr \$PWD \$UID"'
n=0; for i in 1 2 3 4 5 6 7 8; do (for k in 1 2 3 4 5; do [ "$($B sh -c 'echo $$ > /tmp/a; [ "$(cat /tmp/a)" = $$ ] && echo ok')" = ok ] || echo x >> many; done) & done; wait; ck "bwrap: 40 of them, 8 at once" "" sh -c '[ ! -e many ] || cat many'
S=$(date +%s%N); for i in 1 2 3 4 5 6 7 8 9 10; do $B true; done; echo "a start with bwrap: $((($(date +%s%N) - S) / 10000000)) ms"; S=$(date +%s%N); for i in 1 2 3 4 5 6 7 8 9 10; do /usr/bin/true; done; echo "without: $((($(date +%s%N) - S) / 10000000)) ms"
cd /; rm -rf $T; [ $bad = 0 ] && echo "PASS, 0 wrong" || { echo "FAIL, $bad wrong"; exit 1; }
