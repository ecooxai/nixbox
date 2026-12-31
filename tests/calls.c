// Calls the core fills in or keeps from the phone's kernel: starting programs with a process handle and waiting through it (kernels before 5.4),
// limits that must not count, of processes for all (rtkit) and of real-time work (Firefox), and System V shared memory that is deleted at once and attached again for each picture (Mesa).
// Build with aarch64-linux-gnu-gcc -static -pthread, run it in the guest: calls
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <pthread.h>
#include <sched.h>
#include <signal.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ipc.h>
#include <sys/resource.h>
#include <sys/shm.h>
#include <sys/socket.h>
#include <linux/netlink.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <time.h>
#include <unistd.h>
static int bad; static void ck(const char *n, int ok) { printf("%s %s\n", ok ? "PASS" : "FAIL", n); bad += !ok; }

static int wrong; static int kid(void *a) { _exit((long)a); }
static void *starts(void *t) {
    for (long i = 0; i < 200; i++) {
        int fd = -1, c; long want = (i + (long)t) % 100; siginfo_t s = { 0 };
        if (i & 1) { c = syscall(SYS_clone, 0x1000 | SIGCHLD, 0, &fd, 0, 0); if (!c) _exit(want); }
        else { char *st = malloc(65536); c = clone(kid, st + 65536, CLONE_VM | CLONE_VFORK | 0x1000 | SIGCHLD, (void *)want, &fd); free(st); }
        if (c < 0 || fd < 0 || waitid(3 /* P_PIDFD */, fd, &s, WEXITED) || s.si_status != want || s.si_code != CLD_EXITED) __sync_fetch_and_add(&wrong, 1);
        if (fd >= 0) close(fd);
    }
    return 0;
}
static void *nothing(void *a) { return a; }

static int other(int id, int times) {      // another program, as X is
    int c = fork(), s; if (!c) { char a[12], b[12]; sprintf(a, "%d", id); sprintf(b, "%d", times); execl("/proc/self/exe", "calls", a, b, (char *)0); _exit(9); }
    waitpid(c, &s, 0); return WEXITSTATUS(s);
}
int main(int n, char **v) {
    if (n > 2) { for (int i = atoi(v[2]); i--;) { char *p = shmat(atoi(v[1]), 0, 0); if (p == (void *)-1) return 1; if (p[5] != 77) return 2; shmdt(p); } return 0; }
    pthread_t t[4]; for (long i = 0; i < 4; i++) pthread_create(t + i, 0, starts, (void *)i); for (int i = 0; i < 4; i++) pthread_join(t[i], 0);
    ck("800 programs started with a handle, and waited for through it", !wrong); ck("waiting for a handle that is none", waitid(3, -1, 0, WEXITED) == -1 && (errno == EBADF || errno == EINVAL));
    struct statx x; struct stat y; ck("statx as stat", !syscall(SYS_statx, AT_FDCWD, "/", 0, 0x7ff, &x) && !stat("/", &y) && x.stx_ino == y.st_ino && x.stx_mode == y.st_mode && x.stx_mtime.tv_sec == y.st_mtime && x.stx_nlink == y.st_nlink);
    struct rlimit r = { 3, 3 }, o = { 0 }; ck("a limit of 3 processes", !setrlimit(RLIMIT_NPROC, &r) && !prlimit(0, RLIMIT_NPROC, &r, &o) && o.rlim_cur); ck("stops no thread", !pthread_create(t, 0, nothing, 0)); pthread_join(t[0], 0);
    r = (struct rlimit){ 50000, 200000 }; ck("a limit of real-time work is taken and does not count", !setrlimit(RLIMIT_RTTIME, &r) && !prlimit(0, RLIMIT_RTTIME, &r, 0) && !getrlimit(RLIMIT_RTTIME, &o) && o.rlim_cur == RLIM_INFINITY);
    getrlimit(RLIMIT_NOFILE, &r); r.rlim_cur = 99; ck("other limits count", !setrlimit(RLIMIT_NOFILE, &r) && !getrlimit(RLIMIT_NOFILE, &o) && o.rlim_cur == 99);

    int so = fork(); if (!so) { int n = socket(AF_NETLINK, SOCK_RAW, 0), b = socket(AF_NETLINK, SOCK_RAW, 9), w = errno, u = socket(AF_UNIX, SOCK_STREAM, 0), t = socket(AF_INET, SOCK_STREAM, 0); _exit(!(n >= 0 && b < 0 && w == EPROTONOSUPPORT && u >= 0 && t >= 0)); }
    int sw; waitpid(so, &sw, 0); ck("sockets: netlink, none for audit, the usual ones", !sw);

    long most = 0; int made = 0; for (int i = 0; i < 10; i++) { struct timespec t, u; clock_gettime(CLOCK_MONOTONIC, &t); long c = syscall(SYS_clone, 0x10000000 | SIGCHLD, 0, 0, 0, 0); if (!c) _exit(0); clock_gettime(CLOCK_MONOTONIC, &u); if (c > 0) { made++; waitpid(c, 0, 0); }
        long d = (u.tv_sec - t.tv_sec) * 1000 + (u.tv_nsec - t.tv_nsec) / 1000000; if (d > most) most = d; }
    ck("a process with its own users that ends at once is not waited for", made == 10 && most < 300); if (most >= 300 || made < 10) printf("  %d made, the slowest %ld ms\n", made, most);

    int id = shmget(IPC_PRIVATE, 40000, IPC_CREAT | 0600); char *p = shmat(id, 0, 0), *q; p[5] = 77; ck("shared memory: another program attaches it", !other(id, 1));
    shmctl(id, IPC_RMID, 0); ck("deleted, attached 20 times by another", !other(id, 20)); ck("and once more", !other(id, 3));
    q = shmat(id, 0, 0); ck("its maker attaches it twice", q != (void *)-1 && q[5] == 77); shmdt(p); ck("there after one of the two", !other(id, 1)); shmdt(q); ck("gone after the last", other(id, 1) == 1);
    int a[2], i; pipe(a); int c = fork(); if (!c) { i = shmget(IPC_PRIVATE, 9000, IPC_CREAT | 0600); p = shmat(i, 0, 0); p[5] = 77; shmctl(i, IPC_RMID, 0); write(a[1], &i, sizeof i); pause(); }
    read(a[0], &i, sizeof i); ck("deleted by a program that still runs", !other(i, 2)); kill(c, 9); waitpid(c, 0, 0);
    for (int k = 0; k < 17; k++) shmctl(shmget(IPC_PRIVATE, 100, IPC_CREAT | 0600), IPC_RMID, 0); ck("cleared away after that was killed", other(i, 1) == 1);
    id = shmget(4242, 8192, IPC_CREAT | 0600); ck("found by its key", shmget(4242, 8192, 0) == id); shmctl(id, IPC_RMID, 0); ck("the key is free again", shmget(4242, 8192, 0) < 0);
    printf("%s, %d wrong\n", bad ? "FAIL" : "PASS", bad); return !!bad;
}
