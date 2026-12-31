// Seccomp filters of a program, as the sandboxes of browsers set them: refused calls, calls handed to the program's own handler, threads, children, the next program.
// Build with aarch64-linux-gnu-gcc -static -pthread, run it in the guest: filters
#define _GNU_SOURCE
#include <errno.h>
#include <fcntl.h>
#include <linux/audit.h>
#include <linux/filter.h>
#include <linux/seccomp.h>
#include <pthread.h>
#include <signal.h>
#include <stddef.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/prctl.h>
#include <sys/resource.h>
#include <sys/stat.h>
#include <sys/syscall.h>
#include <sys/wait.h>
#include <time.h>
#include <ucontext.h>
#include <unistd.h>
static int bad; static void ck(const char *n, int ok) { printf("%s %s\n", ok ? "PASS" : "FAIL", n); fflush(stdout); bad += !ok; }
#define S(c, k) BPF_STMT(c, k)
#define J(k, t, f) BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, k, t, f)
static long add(int nr, unsigned verdict, int flags) {
    struct sock_filter f[] = { S(BPF_LD | BPF_W | BPF_ABS, 0), J(nr, 0, 1), S(BPF_RET | BPF_K, verdict), S(BPF_RET | BPF_K, SECCOMP_RET_ALLOW) }; struct sock_fprog p = { 4, f };
    return syscall(SYS_seccomp, SECCOMP_SET_MODE_FILTER, flags, &p);
}
static volatile int seen_nr, seen_data, seen_blocked; static volatile long seen_arg;
static void on(int s, siginfo_t *i, void *u) {
    ucontext_t *c = u; seen_nr = i->si_syscall; seen_data = i->si_errno; seen_arg = c->uc_mcontext.regs[1]; sigset_t m; sigprocmask(SIG_BLOCK, 0, &m); seen_blocked = sigismember(&m, SIGUSR1);
    struct stat st; if (stat("/etc", &st)) seen_data = -1;      // the handler makes calls that the core answers
    c->uc_mcontext.regs[0] = 4242;
}
static volatile int go; static void *thread(void *a) { while (!go) usleep(1000); return (void *)(long)(mkdirat(AT_FDCWD, "/tmp/nix-no", 0700) == -1 && errno == EXDEV); }
static int kid(int (*f)(void)) { int c = fork(), s; if (!c) _exit(f()); waitpid(c, &s, 0); return WIFSIGNALED(s) ? 1000 + WTERMSIG(s) : WEXITSTATUS(s); }
static int killed(void) { add(SYS_getpriority, SECCOMP_RET_KILL_PROCESS, 0); getpriority(0, 0); return 0; }
static int killed_core(void) { add(SYS_mkdirat, SECCOMP_RET_KILL_PROCESS, 0); mkdir("/tmp/nix-no", 0700); return 0; }
static int nohandler(void) { signal(SIGSYS, SIG_DFL); add(SYS_mkdirat, SECCOMP_RET_TRAP, 0); mkdir("/tmp/nix-no", 0700); return 0; }
static int many(void) { for (int i = 0; i < 20; i++) if (add(SYS_getpgid, SECCOMP_RET_ERRNO | (i + 1), 0)) return 1; return getpgid(0) == -1 && errno == 20 ? 0 : 2; }
static int inner(void) { if (add(SYS_symlinkat, SECCOMP_RET_ERRNO | EXDEV, 0)) return 1; execl("/proc/self/exe", "filters", "after", (char *)0); return 9; }
int main(int n, char **v) {
    struct stat st;
    if (n > 1 && !strcmp(v[1], "after")) return !(mkdir("/tmp/nix-no", 0700) == -1 && errno == EXDEV) | !(symlink("a", "/tmp/nix-no") == -1 && errno == EXDEV) << 1 | !!stat("/etc/passwd", &st) << 2;
    ck("asked for filters: they are there", prctl(PR_SET_SECCOMP, 2, 0) == -1 && errno == EFAULT && syscall(SYS_seccomp, 1, 1, 0) == -1 && errno == EFAULT && prctl(PR_GET_SECCOMP) == 0);
    unsigned act = SECCOMP_RET_TRAP; ck("and what they can answer", !syscall(SYS_seccomp, 2, 0, &act));
    ck("a filter that ends the program", kid(killed) == 1000 + SIGSYS); ck("for a call of the core too", kid(killed_core) == 1000 + SIGSYS); ck("handing over without a handler ends it", kid(nohandler) == 1000 + SIGSYS);
    pthread_t t; pthread_create(&t, 0, thread, 0); prctl(PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0);
    ck("a filter for all threads", !add(SYS_mkdirat, SECCOMP_RET_ERRNO | EXDEV, 1)); go = 1; void *ok; pthread_join(t, &ok); ck("holds in the other thread", !!ok);
    ck("a call of the core is refused", mkdir("/tmp/nix-no", 0700) == -1 && errno == EXDEV); ck("others go on", !stat("/etc/passwd", &st) && getuid() == geteuid()); ck("filters are on", prctl(PR_GET_SECCOMP) == 2);
    struct sigaction a = { 0 }; a.sa_sigaction = on; a.sa_flags = SA_SIGINFO; sigaddset(&a.sa_mask, SIGUSR1); sigaction(SIGSYS, &a, 0);
    add(SYS_getpriority, SECCOMP_RET_TRAP | 77, 0); ck("a call of the kernel comes to the handler", syscall(SYS_getpriority, 0, 5) == 4242 && seen_nr == SYS_getpriority && seen_data == 77 && seen_arg == 5 && seen_blocked == 1);
    add(SYS_statfs, SECCOMP_RET_TRAP | 78, 0); ck("a call of the core comes to the handler", syscall(SYS_statfs, "/", 99) == 4242 && seen_nr == SYS_statfs && seen_data == 78 && seen_arg == 99);
    sigset_t m; sigprocmask(SIG_BLOCK, 0, &m); ck("the signal mask is as before", !sigismember(&m, SIGUSR1));
    ck("20 filters, the newest counts", kid(many) == 0); int r = kid(inner); ck("the next program has them all", r == 0); if (r) printf("  %d\n", r);
    struct timespec x, y; clock_gettime(CLOCK_MONOTONIC, &x); for (int i = 0; i < 20000; i++) stat("/etc", &st); clock_gettime(CLOCK_MONOTONIC, &y); printf("a stat with 3 filters: %.1f us\n", ((y.tv_sec - x.tv_sec) * 1e6 + (y.tv_nsec - x.tv_nsec) / 1e3) / 20000);
    printf("%s, %d wrong\n", bad ? "FAIL" : "PASS", bad); return !!bad;
}
