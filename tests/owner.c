// Owners and signal masks as programs of the guest see them, asked in every way there is, before and after renames. Prints what differs
// from the rule; run it in the guest as root and as the user 1000: owner
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/stat.h>
#include <sys/wait.h>
#include <unistd.h>
static int bad, n; static unsigned me;
static void is(const char *how, const char *p, unsigned got, unsigned want) { n++; if (got != want) { bad++; printf("FAIL %s %s: %u, not %u\n", how, p, got, want); } }
static void all(const char *dir, const char *name, unsigned want) {      // twice: found, and remembered
    char p[600]; struct stat s; struct statx x; snprintf(p, sizeof p, "%s/%s", strcmp(dir, "/") ? dir : "", name);
    for (int i = 0; i < 2; i++) {
        int d = open(dir, O_RDONLY | O_DIRECTORY), f; if (d < 0) { printf("FAIL open %s: %s\n", dir, strerror(errno)); bad++; return; }
        if (!lstat(p, &s)) is("lstat", p, s.st_uid, want); else is("lstat fails", p, 1, 0);
        if (!fstatat(d, name, &s, AT_SYMLINK_NOFOLLOW)) is("fstatat", p, s.st_uid, want);
        if (!statx(d, name, AT_SYMLINK_NOFOLLOW, STATX_BASIC_STATS, &x)) is("statx", p, x.stx_uid, want);
        if ((f = openat(d, name, O_RDONLY)) >= 0) { fstat(f, &s); is("fstat", p, s.st_uid, want); fstatat(f, "", &s, AT_EMPTY_PATH); is("fstatat empty", p, s.st_uid, want);
            if (S_ISDIR(s.st_mode)) { fstatat(f, ".", &s, 0); is("fstatat .", p, s.st_uid, want); } int g = dup(f); fstat(g, &s); is("fstat of a copy", p, s.st_uid, want); close(g); close(f); }
        if (!chdir(dir)) { lstat(name, &s); is("lstat from there", p, s.st_uid, want); chdir("/"); }
        close(d);
    }
}
static void make(const char *p) { int f = open(p, O_CREAT | O_WRONLY | O_TRUNC, 0644); write(f, "x", 1); close(f); }
static int hits; static void on(int s) { hits++; }
static void *thread(void *a) { struct stat s; for (int i = 0; i < 20000; i++) { int d = i & 1; fstat(((int *)a)[d], &s); if (s.st_uid != (d ? me : 0)) return (void *)1; } return 0; }
int main(void) {
    me = geteuid(); const char *H = "/home/nixbox"; mkdir(H, 0700); mkdir("/home/nixbox/ot", 0755); mkdir("/tmp/ot", 0755); mkdir("/var/ot", 0755); mkdir("/var/ot/deep", 0755);
    make("/home/nixbox/ot/f"); make("/tmp/ot/f"); make("/var/ot/f"); make("/var/ot/deep/f"); make("/tmp/f1");
    all("/", "home", 0); all("/", "tmp", 0); all("/", "etc", 0); all("/home", "nixbox", 1000); all("/home/nixbox", "ot", 1000); all("/home/nixbox/ot", "f", 1000); all("/tmp", "ot", me); all("/tmp/ot", "f", me);
    all("/tmp", "f1", me); all("/var", "tmp", 0); all("/var", "ot", 0); all("/var/ot", "deep", 0); all("/var/ot/deep", "f", 0); all("/etc", "passwd", 0); all("/usr", "bin", 0); all("/run", "user", 0);
    // A file and a folder that move to where another owner is, with the file open meanwhile
    struct stat s; int f = open("/var/ot/f", O_RDONLY), g = open("/var/ot/deep/f", O_RDONLY), d = open("/var/ot/deep", O_RDONLY); fstat(f, &s); fstat(g, &s); is("before", "g", s.st_uid, 0);
    rename("/var/ot/f", "/home/nixbox/ot/g"); fstat(f, &s); is("fstat after rename", "f", s.st_uid, 1000); all("/home/nixbox/ot", "g", 1000);
    rename("/var/ot/deep", "/home/nixbox/ot/deep"); fstat(g, &s); is("fstat below a renamed folder", "g", s.st_uid, 1000); fstatat(d, "f", &s, AT_SYMLINK_NOFOLLOW); is("fstatat below a renamed folder", "f", s.st_uid, 1000);
    // Another process moves the folder back: known for a second at most
    pid_t c = fork(); if (!c) _exit(!!rename("/home/nixbox/ot/deep", "/var/ot/deep")); int cw; waitpid(c, &cw, 0); is("rename by another", "", cw, 0); usleep(1500000);
    fstat(g, &s); is("fstat after another process' rename", "g", s.st_uid, 0); fstatat(d, "f", &s, AT_SYMLINK_NOFOLLOW); is("fstatat after another process' rename", "f", s.st_uid, 0);
    // The number of a deleted file goes to a new one elsewhere
    for (int i = 0; i < 300; i++) { make("/home/nixbox/ot/r"); int a = open("/home/nixbox/ot/r", O_RDONLY); fstat(a, &s); if (s.st_uid != 1000) is("reused, first", "r", s.st_uid, 1000); close(a); unlink("/home/nixbox/ot/r");
        make("/var/ot/r"); a = open("/var/ot/r", O_RDONLY); fstat(a, &s); if (s.st_uid) is("reused, second", "r", s.st_uid, 0); close(a); unlink("/var/ot/r"); } n += 600;
    for (int i = 0; i < 300; i++) for (int v = 0; v < 2; v++) { const char *p = v ? "/var/ot/rd" : "/home/nixbox/ot/rd"; mkdir(p, 0755); int a = open(p, O_RDONLY); fstat(a, &s); is("folder reused", p, s.st_uid, v ? 0 : 1000);
        close(openat(a, "x", O_CREAT | O_WRONLY, 0644)); fstatat(a, "x", &s, AT_SYMLINK_NOFOLLOW); is("file in a folder reused", p, s.st_uid, v ? 0 : 1000); unlinkat(a, "x", 0); close(a); rmdir(p); }
    // A file that is deleted while it is open gives its number away when it is closed
    for (int i = 0; i < 300; i++) { make("/home/nixbox/ot/o"); int a = open("/home/nixbox/ot/o", O_RDONLY); unlink("/home/nixbox/ot/o"); fstat(a, &s); is("deleted, open", "o", s.st_uid, 1000); close(a);
        make("/var/ot/o"); a = open("/var/ot/o", O_RDONLY); fstat(a, &s); is("reused after closing", "o", s.st_uid, 0); close(a); unlink("/var/ot/o"); }
    int two[2] = { open("/etc/passwd", O_RDONLY), open("/tmp/ot/f", O_RDONLY) }; pthread_t t[8]; for (int i = 0; i < 8; i++) pthread_create(t + i, 0, thread, two); for (int i = 0; i < 8; i++) { void *r; pthread_join(t[i], &r); is("threads", "", (long)r, 0); }
    // Signal masks: with everything blocked, caught calls still have to work
    sigset_t m, o, q; sigfillset(&m); signal(SIGUSR1, on); sigprocmask(SIG_SETMASK, &m, &o); is("a call with all blocked", "", open("/etc/passwd", O_RDONLY) < 0, 0); raise(SIGUSR1); is("blocked", "", hits, 0);
    sigprocmask(SIG_BLOCK, 0, &q); is("asked: USR1 blocked", "", sigismember(&q, SIGUSR1), 1); sigemptyset(&q); sigaddset(&q, SIGUSR1); sigprocmask(SIG_UNBLOCK, &q, 0); is("arrives when unblocked", "", hits, 1);
    sigprocmask(SIG_BLOCK, 0, &q); is("asked: USR1 free", "", sigismember(&q, SIGUSR1), 0); is("asked: USR2 blocked", "", sigismember(&q, SIGUSR2), 1); sigprocmask(SIG_UNBLOCK, &m, 0); sigprocmask(SIG_BLOCK, &m, 0); is("a call with all blocked", "", access("/etc/passwd", 0), 0); sigprocmask(SIG_SETMASK, &o, 0);
    is("wrong way to change a mask", "", sigprocmask(77, &m, 0) == -1 && errno == EINVAL, 1);
    pid_t p = fork(); if (!p) { execl("/bin/sh", "sh", "-c", "test -r /etc/passwd && kill -l >/dev/null", (char *)0); _exit(9); } int w; waitpid(p, &w, 0); is("sh", "", w, 0);
    system("rm -rf /home/nixbox/ot /tmp/ot /tmp/f1 /var/ot"); printf("%s: %d checks as %u, %d wrong\n", bad ? "FAIL" : "PASS", n, me, bad); return !!bad;
}
