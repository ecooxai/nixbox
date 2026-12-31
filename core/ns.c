// Namespaces. The kernels of phones have none for apps, so the core keeps them itself, for each process: who a program is (user), what it sees where
// (mount), its host name (uts), its keys of shared memory (ipc), and that it has no network (net). Of process namespaces there is this: the first process of one
// is number 1 for itself and the others in it. All processes stay visible, under their usual numbers. Of cgroup namespaces there is only the name.
// This is what containers and sandboxes need to work, and it is no wall: the kernel knows nothing of it, all is still one app.
#include "nixbox.h"
#define MOUNTS 160
#define TEXT 40000
#define NOBODY 65534
#define NEWUSER 0x10000000
#define NEWNS 0x20000
#define NEWUTS 0x4000000
#define NEWIPC 0x8000000
#define NEWNET 0x40000000
#define NEWPID 0x20000000
extern char text_start[], text_end[];
static struct ns {
    u32 on, ouid, puid, pgid, iuid, mapped, caps, net, uts, ipc, mnt, tab, init, counts; char host[65];
} N;
// What is seen at a path, by its usual path; the newest that fits counts. All programs of a namespace share the file of it. Who changes it writes the
// next of four copies and then says that this one counts, so those that read need no lock
struct table { u32 n, used; struct mount { u32 at, to, ro; } m[MOUNTS]; char text[TEXT]; };
static struct shared { u32 now, lock; struct table t[4]; } *M;
#define AT(i) (T->text + T->m[i].at)
#define TO(i) (T->text + T->m[i].to)

static u32 number(void) { u32 v; SC(__NR_getrandom, &v, 4, 0); return (v & 0x1fffffff) + 1; }
int ns_root(void) { return !S.id[EUID] || N.caps; }
static struct table *table(void) { return &M->t[__atomic_load_n(&M->now, __ATOMIC_ACQUIRE) & 3]; }
int ns_mounts(void) { if (!M) return 0; struct table *T = table(); return T->n > 1 || TO(0)[1] || T->m[0].ro; }
u32 ns_net(void) { return N.net; }
u32 ns_ipc(void) { return N.ipc; }
const char *ns_host(void) { return N.uts ? N.host : 0; }
int ns_sethost(const char *s, u64 n) { if (n > 64) return -EINVAL; if (N.uts) { memcpy(N.host, s, n); N.host[n] = 0; } return 0; }
void ns_dropcaps(void) { if (S.id[EUID]) N.caps = 0; }
u32 ns_seen(u32 uid) { return !S.id[UNS] ? uid : uid == N.ouid && N.mapped & 1 ? N.iuid : NOBODY; }

// ---- Users ----

static char *map_file(char *b, u32 k, const char *name) { char *e = put(put(b, S.root), "/run/nixbox/ns"); SC(__NR_mkdirat, AT_FDCWD, b, 0700); *e++ = '/'; e = putnum(e, k); *e++ = '.'; put(e, name); return b; }
static int look_up(const char *name, u32 id, u32 *in) {
    char b[1024]; long f = SC(__NR_openat, AT_FDCWD, map_file(b, S.id[UNS], name), O_RDONLY | O_CLOEXEC, 0); if (f < 0) return 0;
    long n = SC(__NR_read, f, b, sizeof b - 1); SC(__NR_close, f); if (n <= 0) return 0; b[n] = 0;
    for (const char *p = b; *p;) { u64 v[3]; for (int i = 0; i < 3; i++) { while (*p == ' ' || *p == '\t') p++; v[i] = getnum(&p); } if (id >= v[1] && id - v[1] < v[2]) { *in = v[0] + id - v[1]; return 1; } while (*p && *p != '\n') p++; if (*p) p++; }
    return 0;
}
void ns_ids(void) {      // the map is written after the namespace is made, often by another process
    if (!S.id[UNS] || N.mapped == 3) return; u32 v; int was = N.mapped;
    if (!(was & 1) && look_up("uid_map", N.puid, &v)) { S.id[RUID] = S.id[EUID] = S.id[SUID] = N.iuid = v; N.mapped |= 1; }
    if (!(was & 2) && look_up("gid_map", N.pgid, &v)) { S.id[RGID] = S.id[EGID] = S.id[SGID] = v; N.mapped |= 2; }
    if (was != N.mapped) write_ids();
}
// Maps the table with this number, or makes it: a copy of the one there was
static long open_table(u32 k, int new) {
    char f[300]; long d = SC(__NR_openat, AT_FDCWD, map_file(f, k, "mounts"), O_RDWR | O_CLOEXEC | (new ? O_CREAT | O_EXCL : 0), 0600); if (d < 0) return d; if (new) { long r = SC(__NR_ftruncate, d, sizeof *M); if (r) { SC(__NR_close, d); return r; } }
    long p = SC(__NR_mmap, 0, sizeof *M, PROT_READ | PROT_WRITE, MAP_SHARED, d, 0); SC(__NR_close, d); if (p < 0 && p > -4096) return p; struct shared *m = (struct shared *)p, *was = M;
    if (new) { if (was) memcpy(&m->t[0], table(), sizeof m->t[0]); else { m->t[0].n = 1; m->t[0].used = 2; m->t[0].text[0] = '/'; } }
    M = m; N.tab = k; if (was) SC(__NR_munmap, was, sizeof *was); return 0;
}
static long fresh(void) { return open_table(number(), 1); }

// ---- Processes ----

// Only in such a namespace do these calls come to the core: a filter more, for this process and all it starts
static const u16 by_first[] = { __NR_kill, __NR_tgkill, __NR_tkill, __NR_getpgid, __NR_getsid, __NR_setpgid, __NR_prlimit64, __NR_pidfd_open, __NR_sched_setparam, __NR_sched_getparam, __NR_sched_setscheduler, __NR_sched_getscheduler,
    __NR_sched_setaffinity, __NR_sched_getaffinity, __NR_sched_setattr, __NR_sched_getattr, __NR_sched_rr_get_interval };
#define FIRSTS (int)(sizeof by_first / sizeof *by_first)
static long count(void) {
    if (N.counts) return 0; struct sock_filter f[24 + FIRSTS]; int n = 0; u64 s = (u64)text_start, e = (u64)text_end;
#define JMP_(op, k, t, e) f[n++] = (struct sock_filter)BPF_JUMP(BPF_JMP | op | BPF_K, k, t, e)
#define LOAD_(at) f[n++] = (struct sock_filter)BPF_STMT(BPF_LD | BPF_W | BPF_ABS, at)
#define RET_(v) f[n++] = (struct sock_filter)BPF_STMT(BPF_RET | BPF_K, v)
    LOAD_(12); JMP_(BPF_JEQ, s >> 32, 0, 4); LOAD_(8); JMP_(BPF_JGE, (u32)s, 0, 2); JMP_(BPF_JGE, (u32)e, 1, 0); RET_(SECCOMP_RET_ALLOW);
    LOAD_(0); JMP_(BPF_JEQ, __NR_getpid, 2, 0); JMP_(BPF_JEQ, __NR_gettid, 1, 0); JMP_(BPF_JEQ, __NR_getppid, 0, 1); RET_(SECCOMP_RET_TRAP);
    for (int i = 0; i < FIRSTS; i++) JMP_(BPF_JEQ, by_first[i], FIRSTS - i + 4, 0);      // to the first argument
    JMP_(BPF_JEQ, __NR_setpriority, 2, 0); JMP_(BPF_JEQ, __NR_getpriority, 1, 0); RET_(SECCOMP_RET_ALLOW);
    LOAD_(24); JMP_(BPF_JA, 1, 0, 0); LOAD_(16); JMP_(BPF_JEQ, 1, 0, 1); RET_(SECCOMP_RET_TRAP); RET_(SECCOMP_RET_ALLOW);
    struct sock_fprog p = { n, f }; long r = SC(__NR_seccomp, SECCOMP_SET_MODE_FILTER, 0, &p); if (!r) N.counts = 1; return r;
}
u32 ns_init(void) { return N.init; }
// The number 1 in a call, and in its answer. 0 if the call has to go on
int ns_count(int nr, long *a, long *r) {
    int me; if (nr == __NR_getpid || nr == __NR_gettid) { me = SC(nr); *r = me == N.init ? 1 : me; return 1; } if (nr == __NR_getppid) { me = SC(nr); *r = SC(__NR_getpid) == N.init ? 0 : me == N.init ? 1 : me; return 1; }
    int mine = nr == __NR_setpriority || nr == __NR_getpriority; for (int i = 0; i < FIRSTS; i++) mine |= nr == by_first[i]; if (!mine) return 0;
    int one = nr == __NR_setpriority || nr == __NR_getpriority; if ((int)a[one] != 1) return 0; a[one] = N.init; if ((nr == __NR_tgkill) && (int)a[1] == 1) a[1] = N.init;
    if (nr == __NR_prlimit64 && a[2]) return 0; *r = SC(nr, a[0], a[1], a[2], a[3], a[4], a[5]); return 1;
}
static long enter(u32 flags, u32 k) {
    N.on = 1; long r;
    if (flags & NEWUSER) {
        if (!S.id[UNS]) N.ouid = S.id[EUID]; N.puid = S.id[EUID]; N.pgid = S.id[EGID]; N.mapped = 0; N.caps = 1;
        for (int i = RUID; i <= SGID; i++) S.id[i] = NOBODY; S.id[UNS] = k; write_ids();
    }
    if (flags & NEWNS) { if ((r = fresh())) return r; N.mnt = N.tab; } if (flags & NEWNET) N.net = number(); if (flags & NEWIPC) N.ipc = number();
    if (flags & NEWPID && !(r = count())) N.init = SC(__NR_getpid); if (flags & NEWUTS) { put(N.host, N.uts ? N.host : "nixbox"); N.uts = number(); } return 0;
}
static long may(u32 flags) { return flags & NEWUSER || ns_root() ? 0 : -EPERM; }
long ns_unshare(u32 flags) { long r = 0; if (flags & ~(NS_FLAGS | 0x50f00u)) return -EINVAL; if (flags & NS_FLAGS && !(r = may(flags))) r = enter(flags & ~NEWPID, number()); return r; }      // of processes it would be the next one that is started

// A new process with namespaces of its own is started without asking the kernel for them; the child then notes them before it goes on, and the parent waits for that
long ns_clone(u32 flags, u64 *x16) { if (flags & 0x100 /* CLONE_VM: it would share these notes with its parent */) return flags & 0x10000 ? -EINVAL : -EPERM; long r = may(flags); *x16 = (u64)number() << 32 | (flags & NS_FLAGS); return r; }
static int gone;      // the process asked for last has ended: it is there until its parent takes note, but has no memory any more
static u32 of_process(int pid) {
    char p[40], b[7 + 10 * IDS]; put(putnum(put(p, "/proc/"), pid), "/environ"); long f = SC(__NR_openat, AT_FDCWD, p, O_RDONLY | O_CLOEXEC, 0); gone = f < 0; if (f < 0) return 0;
    long n = SC(__NR_read, f, b, sizeof b); SC(__NR_close, f); gone = n <= 0; if (n < (long)sizeof b || !after(b, "NIXBOX=")) return 0; b[n - 1] = 0; const char *q = b + 7 + 10 * UNS; return getnum(&q);
}
__attribute__((used)) static void ns_started(long pid, u64 what) {
    if (!pid) { enter(what, what >> 32); return; } if (pid < 0 || !(what & NEWUSER)) return;
    for (int i = 0; i < 500 && of_process(pid) != what >> 32; i++) { if (gone) return; struct __kernel_timespec t = { 0, 1000000 }; SC(__NR_nanosleep, &t, 0); }
}
// All registers but x0 are as before, as after any system call; x16 and x17 are ours. It works on a stack of the core, the child's own may be small
asm(".globl clone_ns\nclone_ns: mov x8, #220\n svc #0\n sub sp, sp, #560\n stp x0, x1, [sp]\n stp x2, x3, [sp, #16]\n stp x4, x5, [sp, #32]\n stp x6, x7, [sp, #48]\n stp x9, x10, [sp, #64]\n stp x11, x12, [sp, #80]\n stp x13, x14, [sp, #96]\n"
    " stp x15, x18, [sp, #112]\n stp x16, x17, [sp, #128]\n stp x29, x30, [sp, #144]\n stp x19, x20, [sp, #160]\n stp q0, q1, [sp, #176]\n stp q2, q3, [sp, #208]\n stp q4, q5, [sp, #240]\n stp q6, q7, [sp, #272]\n"
    " stp q16, q17, [sp, #304]\n stp q18, q19, [sp, #336]\n stp q20, q21, [sp, #368]\n stp q22, q23, [sp, #400]\n stp q24, q25, [sp, #432]\n stp q26, q27, [sp, #464]\n stp q28, q29, [sp, #496]\n stp q30, q31, [sp, #528]\n"
    " mov x19, sp\n mov x0, sp\n bl take\n mov x20, x0\n cbz x0, 1f\n mov sp, x0\n1: ldr x0, [x19]\n ldr x1, [x19, #128]\n bl ns_started\n mov sp, x19\n cbz x20, 2f\n mov x0, x20\n bl give\n"
    "2: ldp q0, q1, [sp, #176]\n ldp q2, q3, [sp, #208]\n ldp q4, q5, [sp, #240]\n ldp q6, q7, [sp, #272]\n ldp q16, q17, [sp, #304]\n ldp q18, q19, [sp, #336]\n ldp q20, q21, [sp, #368]\n ldp q22, q23, [sp, #400]\n"
    " ldp q24, q25, [sp, #432]\n ldp q26, q27, [sp, #464]\n ldp q28, q29, [sp, #496]\n ldp q30, q31, [sp, #528]\n ldp x2, x3, [sp, #16]\n ldp x4, x5, [sp, #32]\n ldp x6, x7, [sp, #48]\n ldp x9, x10, [sp, #64]\n ldp x11, x12, [sp, #80]\n"
    " ldp x13, x14, [sp, #96]\n ldp x15, x18, [sp, #112]\n ldp x16, x17, [sp, #128]\n ldp x29, x30, [sp, #144]\n ldp x19, x20, [sp, #160]\n ldp x0, x1, [sp]\n add sp, sp, #560\n mov x8, #220\n br x17\n");

// ---- Mounts ----

static int base(struct table *T, char *out, const char *g) {      // the usual path of what is seen at g, a path without links and dots; the number of the mount
    for (int i = T->n; i--;) { const char *r = streq(AT(i), "/") ? g : inside(g, AT(i)); if (!r) continue; if (*r == '/' && !r[1]) r = ""; char *e = put(out, TO(i)); if (e == out + 1 && *r) e--; put(e, r); return i; }
    put(out, g); return 0;
}
static int seen_at(struct table *T, char *out, const char *p) {       // the other way round; 0 if it is nowhere to be seen
    char t[PATHLEN]; int best = -1;
    for (int i = T->n; i--;) { const char *r = streq(TO(i), "/") ? p : inside(p, TO(i)); if (!r || best >= (int)strlen(TO(i))) continue; if (*r == '/' && !r[1]) r = "";
        char c[PATHLEN]; char *e = put(c, AT(i)); if (e == c + 1 && *r) e--; if (e - c + strlen(r) >= PATHLEN) continue; put(e, r); base(T, t, c); if (streq(t, p)) { best = strlen(TO(i)); put(out, c); } }
    return best >= 0;
}
int ns_out(char *p, int len) { char t[PATHLEN]; if (!ns_mounts() || *p != '/') return len; struct table *T = table(); if (!seen_at(T, t, p)) return len; return put(p, t) - p; }
// Follows path from the root as it is seen. at: the path without links, out: the usual path of it
// low: what of at is there already; links and dots stay below it
static long walk(struct table *T, char *out, char *at, const char *path, int follow, int low) {
    char rest[PATHLEN], link[PATHLEN + 8], h[PATHLEN]; const char *r; int links = 0; if ((r = inside(path, S.root)) || (r = inside(path, S.real))) path = *r ? r : "/";
    if (strlen(path) >= PATHLEN - 300) return -ENAMETOOLONG; put(rest, path); const char *p = rest; char *e = at + low; *e = 0;
    for (;;) {
        while (*p == '/') p++; if (!*p) break; const char *s = p; while (*p && *p != '/') p++; int n = p - s, last = !*p;
        if (n == 1 && *s == '.') continue; if (n == 2 && s[0] == '.' && s[1] == '.') { while (e > at + low && *--e != '/'); *e = 0; continue; }
        if (e - at + n > PATHLEN - 300) return -ENAMETOOLONG; char *before = e; *e++ = '/'; memcpy(e, s, n); e += n; *e = 0; if (last && !follow) break;
        base(T, out, at); if ((r = root_of(out)) && !*r) { e = at + low; *e = 0; continue; } 
        if ((r = after(out, "/proc/self/fd/")) || (r = after(out, "/proc/")) && getnum(&r) == SC(__NR_getpid) && (r = after(r, "/fd/"))) {      // a folder by its descriptor
            getnum(&r); if (*r || last && !(follow & 4)) continue; long k = SC(__NR_readlinkat, AT_FDCWD, out, link, PATHLEN - 1); if (k <= 0 || *link != '/') continue; link[k] = 0; strip_root(link, k); if (seen_at(T, h, link)) e = streq(h, "/") ? at : put(at, h); *e = 0; continue; }
        if (inside(out, "/proc") || inside(out, "/sys")) continue;
        int d = AT_FDCWD; const char *g = host_path(h, &d, out); if (!g) return -ENAMETOOLONG; long k = SC(__NR_readlinkat, d, g, link, PATHLEN - 1);
        if (k == -ENOENT) { char c[PATHLEN]; if (behind(c, g)) k = SC(__NR_readlinkat, AT_FDCWD, c, link, PATHLEN - 1); } if (k <= 0) continue;
        if (++links > 40) return -ELOOP; link[k] = 0; k = strip_root(link, k); int left = strlen(p); if (k + left >= PATHLEN - 300) return -ENAMETOOLONG;
        memmove(link + k, p, left + 1); put(rest, link); p = rest; e = *rest == '/' ? at + low : before; *e = 0;
    }
    if (e == at) put(at, "/"); return base(T, out, at);
}
// The same from a directory. The number of the mount, a mistake, or -EOPNOTSUPP: out of sight, take it as it is. follow: 1 the last link too, 2 the directory is the root, 4 also what a descriptor stands for
static long from(struct table *T, char *out, char *at, int d, const char *path, int follow) {
    char b[PATHLEN], t[PATHLEN]; if (!path || !*path) return -EOPNOTSUPP; int in = follow & 2; follow &= 5; if (*path == '/' && !in) return walk(T, out, at, path, follow, 0);
    int n = fd_path(d, b, PATHLEN - 8); if (n < 0 || *b != '/') return -EOPNOTSUPP; strip_root(b, n); if (!seen_at(T, t, b)) return -EOPNOTSUPP;
    n = strlen(t); if (n + strlen(path) + 2 > PATHLEN) return -ENAMETOOLONG; if (in) { put(at, t); return walk(T, out, at, path, follow, n > 1 ? n : 0); } t[n] = '/'; put(t + n + 1, path); return walk(T, out, at, t, follow, 0);
}
long ns_path(char *out, int d, const char *path, int follow) { char at[PATHLEN]; return from(table(), out, at, d, path, follow); }
static int there(const char *usual) { char h[PATHLEN]; int d = AT_FDCWD; const char *g = host_path(h, &d, usual); if (!g) return 0; if (!SC(__NR_faccessat, d, g, 0)) return 1; char c[PATHLEN]; return behind(c, g) && !SC(__NR_faccessat, AT_FDCWD, c, 0); }

// The paths of a call, as they are usually called, so that the core need not know of mounts
long ns_args(int nr, long *a, char *b, char *c) {
    int d = 0, p = 1, d2 = -1, p2 = 0, follow = 1, follow2 = 0, w = 0; if (!ns_mounts()) return 0; struct table *T = table();
    switch (nr) {
    case __NR_openat: case __NR_openat2: { long f = nr == __NR_openat ? a[2] : a[2] ? *(long *)a[2] : 0; follow = !(f & O_NOFOLLOW) && (f & (O_CREAT | O_EXCL)) != (O_CREAT | O_EXCL); if (nr == __NR_openat2 && a[2] && ((long *)a[2])[2] & 0x10 /* RESOLVE_IN_ROOT */) follow |= 2; w = f & O_PATH ? 0 : !!(f & (O_ACCMODE | O_CREAT | O_TRUNC)); break; }
    case __NR_newfstatat: case __NR_faccessat2: follow = !(a[3] & AT_SYMLINK_NOFOLLOW); break; case __NR_statx: follow = !(a[2] & AT_SYMLINK_NOFOLLOW); break; case __NR_faccessat: w = !!(a[2] & 2); break;
    case __NR_readlinkat: follow = 0; break; case __NR_mkdirat: case __NR_mknodat: case __NR_unlinkat: follow = 0; w = 1; break; case __NR_symlinkat: d = 1; p = 2; follow = 0; w = 1; break;
    case __NR_renameat: case __NR_renameat2: d2 = 2; p2 = 3; follow = 0; w = 1; break; case __NR_linkat: d2 = 2; p2 = 3; follow = !!(a[4] & AT_SYMLINK_FOLLOW); w = 1; break;
    case __NR_fchmodat: w = 1; break; case __NR_fchmodat2: case __NR_utimensat: follow = !(a[3] & AT_SYMLINK_NOFOLLOW); w = 1; break; case __NR_fchownat: follow = !(a[4] & AT_SYMLINK_NOFOLLOW); w = 1; break;
    case __NR_inotify_add_watch: d = -1; break; case __NR_setxattr: case __NR_removexattr: case __NR_truncate: w = 1; d = -1; p = 0; break; case __NR_lsetxattr: case __NR_lremovexattr: w = 1; follow = 0; d = -1; p = 0; break;
    case __NR_statfs: case __NR_chdir: case __NR_getxattr: case __NR_listxattr: d = -1; p = 0; break; case __NR_lgetxattr: case __NR_llistxattr: follow = 0; d = -1; p = 0; break;
    default: return 0;
    }
    for (int i = 0; i < 2; i++) {
        long r = ns_path(b, d < 0 ? AT_FDCWD : (int)a[d], (char *)a[p], follow);
        if (r >= 0) { if (w && T->m[r].ro && !inside(b, "/dev") && !inside(b, "/proc")) return nr == __NR_mkdirat && there(b) ? -EEXIST : -EROFS; a[p] = (long)b; if (d >= 0) a[d] = AT_FDCWD; } else if (r != -EOPNOTSUPP) return r;
        if (d2 < 0) break; d = d2; p = p2; d2 = -1; follow = follow2; b = c;
    }
    return 0;
}
static int text(struct table *T, const char *s) { int n = strlen(s) + 1, at = T->used; if (at + n > TEXT) return -1; memcpy(T->text + at, s, n); T->used += n; return at; }
// Changing the table: a copy, without the text that no mount uses any more; done says that it counts from now on
static struct table *change(void) {
    int me = SC(__NR_getpid);
    for (;;) { u32 v = 0; if (__atomic_compare_exchange_n(&M->lock, &v, me, 0, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) break; if (SC(__NR_kill, v, 0) == -ESRCH && __atomic_compare_exchange_n(&M->lock, &v, me, 0, __ATOMIC_ACQUIRE, __ATOMIC_RELAXED)) break; struct __kernel_timespec t = { 0, 200000 }; SC(__NR_nanosleep, &t, 0); }
    struct table *o = table(), *T = &M->t[(M->now + 1) & 3]; T->n = o->n; T->used = 0; for (u32 i = 0; i < o->n; i++) { T->m[i].at = text(T, o->text + o->m[i].at); T->m[i].to = text(T, o->text + o->m[i].to); T->m[i].ro = o->m[i].ro; } return T;
}
static long done(long r) { if (!r) __atomic_fetch_add(&M->now, 1, __ATOMIC_RELEASE); __atomic_store_n(&M->lock, 0, __ATOMIC_RELEASE); return r; }
static long add(struct table *T, const char *at, const char *to, int ro) {
    if (T->n >= MOUNTS) return -ENOSPC; int x = text(T, at), y = text(T, to); if (x < 0 || y < 0) return -ENOSPC; T->m[T->n].at = x; T->m[T->n].to = y; T->m[T->n].ro = ro; T->n++; return 0;
}
static int top_at(struct table *T, const char *at) { for (int i = T->n; i--;) if (streq(AT(i), at)) return i; return -1; }
static long do_umount(struct table *T, const char *target, int flags);
static long do_mount(struct table *T, const char *src, const char *target, const char *type, u64 flags, const char *data) {
    char to[PATHLEN], at[PATHLEN], s[PATHLEN], sat[PATHLEN]; long r = from(T, to, at, AT_FDCWD, target, 5), q; if (r == -EOPNOTSUPP) return -ENOENT; if (r < 0) return r; if (!there(to)) return -ENOENT;
    if (flags & (1 << 17 | 1 << 18 | 1 << 19 | 1 << 20)) return 0;      // private, shared: nothing is ever shared
    if (flags & 32 /* REMOUNT */) { int i = top_at(T, at); if (i < 0) return -EINVAL; T->m[i].ro = flags & 1; return 0; }
    if (flags & (4096 | 8192) /* BIND, MOVE */) {
        q = from(T, s, sat, AT_FDCWD, src, 5); if (q < 0) return q == -EOPNOTSUPP ? -ENOENT : q; if (!there(s)) return -ENOENT; int n = T->n, ro = T->m[q].ro;
        if (flags & 8192 && (q = top_at(T, sat)) < 0) return -EINVAL; if ((r = add(T, at, s, ro))) return r;
        for (int i = q + 1; i < n; i++) { const char *rest = streq(sat, "/") ? AT(i) : inside(AT(i), sat); if (!rest || !*rest || streq(rest, "/") || !(flags & (8192 | 16384))) continue; char c[PATHLEN]; char *e = put(c, at); if (e == c + 1) e--; if (e - c + strlen(rest) >= PATHLEN) continue; put(e, rest); put(s, TO(i)); if ((r = add(T, c, s, T->m[i].ro))) return r; }
        return flags & 8192 ? do_umount(T, sat, 2) : 0;
    }
    if (!type) return -EINVAL; const char *t = streq(type, "proc") ? "/proc" : streq(type, "sysfs") ? "/sys" : streq(type, "devpts") ? "/dev/pts" : streq(type, "devtmpfs") ? "/dev" : after(type, "cgroup") ? "/sys/fs/cgroup" : 0;
    if (!t) {
        if (!streq(type, "tmpfs") && !streq(type, "ramfs") && !streq(type, "mqueue")) return -ENODEV; u32 mode = 01777; char h[PATHLEN]; map_file(h, number(), "tmp");
        for (const char *m = data; m && *m; m++) { const char *v = after(m, "mode="); if (v) { mode = 0; while (*v >= '0' && *v <= '7') mode = mode * 8 + *v++ - '0'; break; } }
        if ((r = SC(__NR_mkdirat, AT_FDCWD, h, 0700))) return r; SC(__NR_fchmodat, AT_FDCWD, h, mode & 07777 | 0700); put(s, h + S.rootlen); t = s;
    }
    return add(T, at, t, flags & 1);
}
static long do_umount(struct table *T, const char *target, int flags) {
    char to[PATHLEN], at[PATHLEN]; long r = from(T, to, at, AT_FDCWD, target, flags & 8 ? 0 : 5); if (r < 0) return r == -EOPNOTSUPP ? -EINVAL : r;
    int i = top_at(T, at), k = i; if (i < 0 || T->n == 1) return -EINVAL;
    if (!(flags & 2 /* DETACH */)) for (u32 j = i + 1; j < T->n; j++) if (inside(AT(j), at)) return -EBUSY;
    for (u32 j = i; j < T->n; j++) if (j != i && !(streq(at, "/") || inside(AT(j), at))) T->m[k++] = T->m[j]; T->n = k; return 0;
}
// What is below top moves to the root; the rest goes below old, or away when there is no old, and so does what the mount at top, the number first, hides
static long turn(struct table *T, const char *top, int first, const char *old) {
    int n = T->n; if (n * 2 > MOUNTS) return -ENOSPC;
    for (int pass = 0; pass < 2; pass++) for (int i = 0; i < n; i++) {
        const char *r = streq(top, "/") ? AT(i) : inside(AT(i), top); if (i < first) r = 0; if (!!r == pass || pass && !old) continue; char c[PATHLEN], to[PATHLEN]; char *e = c; *e = 0;
        if (pass) { e = put(c, old); if (e == c + 1) e--; r = AT(i); if (streq(r, "/") && e > c) r = ""; } if (e - c + strlen(r) >= PATHLEN) return -ENAMETOOLONG; put(e, r); if (!*c) put(c, "/"); put(to, TO(i)); long x = add(T, c, to, T->m[i].ro); if (x) { T->n = n; return x; }
    }
    T->n -= n; memmove(T->m, T->m + n, T->n * sizeof T->m[0]); return 0;
}
static long do_pivot(struct table *T, const char *top, const char *old) {
    char to[PATHLEN], at[PATHLEN], at2[PATHLEN]; long r = from(T, to, at, AT_FDCWD, top, 5); if (r < 0) return r == -EOPNOTSUPP ? -EINVAL : r;
    if ((r = from(T, to, at2, AT_FDCWD, old, 5)) < 0) return r == -EOPNOTSUPP ? -EINVAL : r; const char *o = streq(at, "/") ? at2 : inside(at2, at); if (!o || top_at(T, at) < 0 || streq(at, "/")) return -EINVAL; return turn(T, at, top_at(T, at), *o ? o : "/");
}
long ns_chroot(const char *path) {      // it gets a table of its own, as the others keep their root
    if (!ns_root()) return -EPERM; N.on = 1; long r = fresh(); if (r) return r; struct table *T = change(); char to[PATHLEN], at[PATHLEN]; r = from(T, to, at, AT_FDCWD, path, 5); if (r < 0) return done(r == -EOPNOTSUPP ? -ENOENT : r); if (!there(to)) return done(-ENOENT);
    if (streq(at, "/")) return done(0); int ro = T->m[r].ro; long r2;
    if (!streq(AT(r), at)) { int n = T->n; if ((r2 = add(T, at, to, ro))) return done(r2); struct mount x = T->m[n]; r++; memmove(T->m + r + 1, T->m + r, (n - r) * sizeof x); T->m[r] = x; }      // below what is mounted in it
    return done(turn(T, at, r, 0));
}
#define MAY if (!N.mnt || !ns_root()) return -EPERM
long ns_mount(const char *src, const char *target, const char *type, u64 flags, const char *data) { MAY; if ((flags & 0xffff0000) == 0xc0ed0000) flags &= 0xffff;      // an old custom
    return done(do_mount(change(), src, target, type, flags, data)); }
long ns_umount(const char *target, int flags) { MAY; return done(do_umount(change(), target, flags)); }
long ns_pivot(const char *top, const char *old) { MAY; return done(do_pivot(change(), top, old)); }
long ns_setattr(int d, const char *path, u32 flags, const u64 *attr) {      // set, clear, ...
    MAY; if (!attr) return -EFAULT; struct table *T = change(); char to[PATHLEN], at[PATHLEN]; long r = from(T, to, at, d, flags & AT_EMPTY_PATH && !*path ? "." : path, flags & AT_SYMLINK_NOFOLLOW ? 0 : 5); if (r < 0) return done(r == -EOPNOTSUPP ? -EINVAL : r); int i = top_at(T, at); if (i < 0) return done(-EINVAL);
    for (int k = i; k < (int)T->n; k++) if (k == i || flags & 0x8000 /* RECURSIVE */ && (streq(at, "/") || inside(AT(k), at))) { if (attr[1] & 1) T->m[k].ro = 0; if (attr[0] & 1) T->m[k].ro = 1; } return done(0);
}

// ---- Files of /proc ----

static long text_file(const char *s, long n) { long f = SC(__NR_memfd_create, "proc", 1); if (f >= 0) { SC(__NR_write, f, s, n); SC(__NR_lseek, f, 0, 0); } return f; }
static const char *of_proc(char *b, int d, const char *h, int *pid) {      // what follows /proc/<pid>/
    if (*h != '/') { int n = fd_path(d, b, PATHLEN - 300); if (n < 0 || !inside(b, "/proc") || strlen(h) > 200) return 0; b[n] = '/'; put(b + n + 1, h); h = b; }
    const char *q = after(h, "/proc/"), *z; if (!q) return 0; *pid = 0; if ((z = after(q, "self/")) || (z = after(q, "thread-self/"))) return z; if (*q < '0' || *q > '9') return q; *pid = getnum(&q); return *q == '/' ? q + 1 : 0;
}
static char *escaped(char *e, const char *s) { for (; *s; s++) if (*s == ' ' || *s == '\t' || *s == '\n' || *s == '\\') { *e++ = '\\'; *e++ = '0' + (*s >> 6); *e++ = '0' + (*s >> 3 & 7); *e++ = '0' + (*s & 7); } else *e++ = *s; *e = 0; return e; }
static long mounts(int info) {
    struct table *T = table();
    long p = SC(__NR_mmap, 0, 1 << 20, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0); if (p < 0 && p > -4096) return p; char *e = (char *)p, t[PATHLEN];
    for (int i = 0; i < (int)T->n; i++) {
        int up = 0; put(t, AT(i)); char *z = t + strlen(t); while (z > t && *--z != '/'); *(z == t ? z + 1 : z) = 0; for (int j = i; j--;) if (streq(AT(j), "/") || inside(t, AT(j))) { up = j + 1; break; }
        const char *type = streq(TO(i), "/proc") ? "proc" : streq(TO(i), "/sys") ? "sysfs" : inside(TO(i), "/run/nixbox/ns") ? "tmpfs" : "f2fs";
        if (info) { e = putnum(e, 1000 + i + 1); *e++ = ' '; e = putnum(e, 1000 + up); e = put(e, " 0:"); e = putnum(e, 50 + i); e = put(e, " / "); e = escaped(e, AT(i)); e = put(e, T->m[i].ro ? " ro,relatime - " : " rw,relatime - "); e = put(e, type); *e++ = ' '; e = put(put(e, type), " rw\n"); }
        else { e = put(put(e, type), " "); e = escaped(e, AT(i)); *e++ = ' '; e = put(e, type); e = put(e, T->m[i].ro ? " ro,relatime 0 0\n" : " rw,relatime 0 0\n"); }
        if (e - (char *)p > (1 << 20) - 20000) break;
    }
    long r = text_file((char *)p, e - (char *)p); SC(__NR_munmap, p, 1 << 20); return r;
}
long ns_open(int d, const char *h, long fl) {
    int n = strlen(h); if (n < 6 || !(streq(h + n - 4, "_map") || streq(h + n - 4, "oups") || ns_mounts() && (streq(h + n - 6, "mounts") || streq(h + n - 4, "info")))) return -EOPNOTSUPP;
    char b[PATHLEN]; int pid; const char *q = of_proc(b, d, h, &pid); if (!q) return -EOPNOTSUPP; if (ns_mounts() && (streq(q, "mountinfo") || streq(q, "mounts"))) return mounts(*(q + 5) == 'i');
    int group = streq(q, "setgroups"); if (!group && !streq(q, "uid_map") && !streq(q, "gid_map")) return -EOPNOTSUPP;
    u32 k = !pid || pid == SC(__NR_getpid) ? S.id[UNS] : of_process(pid); char f[300];
    if (!k) return fl & O_ACCMODE ? -EPERM : group ? text_file("allow\n", 6) : text_file("         0          0 4294967295\n", 33);
    map_file(f, k, q); long r = SC(__NR_openat, AT_FDCWD, f, fl & O_ACCMODE ? fl | O_CREAT : fl, 0600); return r == -ENOENT ? text_file("allow\n", group ? 6 : 0) : r;
}
// Android's kernels have no such links for users, processes and shared memory. The length of its text, or -EOPNOTSUPP
long ns_link(int d, const char *h, char *out) {
    char b[PATHLEN]; int pid; int n = strlen(h); if (n < 3 || h[n - 1] > 't' ) return -EOPNOTSUPP; const char *q = of_proc(b, d, h, &pid); if (!q || !(q = after(q, "ns/"))) return -EOPNOTSUPP; int own = !pid || pid == SC(__NR_getpid); u64 v;
    if (streq(q, "user")) v = own ? S.id[UNS] : of_process(pid); else if (streq(q, "pid")) v = own ? N.init : 0; else if (streq(q, "ipc")) v = own ? ns_ipc() : 0; else if (own && N.net && streq(q, "net")) v = N.net; else if (own && N.mnt && streq(q, "mnt")) v = N.mnt; else if (own && N.uts && streq(q, "uts")) v = N.uts; else return -EOPNOTSUPP;
    if (!v) { long r = SC(__NR_readlinkat, d, h, out, 100); if (r > 0) return r; }      // a kernel that has them, and none of ours: its own number, as stat gives
    return put(putnum(put(put(out, q), ":["), v ? 4026532000ul + v : 4026531837ul), "]") - out;
}
// The number of a namespace file, or 0. Some are not in this kernel, and Android lets no app open the others: what is asked of the file is asked of another one.
u64 ns_file(int d, const char *h) {
    const char *p = h; while (*p && !(p[0] == 'n' && p[1] == 's' && p[2] == '/')) p++; if (!*p) return 0; char t[PATHLEN], b[PATHLEN]; int pid; long n = ns_link(d, h, t);
    if (n < 0) { if (!(p = of_proc(b, d, h, &pid)) || !after(p, "ns/") || (n = SC(__NR_readlinkat, d, h, t, 100)) < 0) return 0; }
    t[n] = 0; for (p = t; *p && *p != '['; p++); return *p ? p++, getnum(&p) : 0;
}

// ---- Network ----

// Without a network there is no one to ask for addresses. A socket for that is one that is connected to itself, and each question is answered with "done": bwrap switches its loopback on that way
long ns_netlink(long type) {
    long f = SC(__NR_socket, AF_UNIX, 2 /* DGRAM */ | type & ~15l, 0); if (f < 0) return f; struct sockaddr_un u; u.sun_family = AF_UNIX; int n = 2; long r = SC(__NR_bind, f, &u, 2); n = sizeof u; if (!r) r = SC(__NR_getsockname, f, &u, &n); if (!r) r = SC(__NR_connect, f, &u, n); if (r) { SC(__NR_close, f); return r; } return f;
}
long ns_answer(int f, const void *question, long n) {
    const u32 *q = question; if (n < 16) return -EINVAL; u32 a[9] = { 36, 2 /* NLMSG_ERROR */ | 0x100 << 16, q[2], SC(__NR_getpid) == N.init ? 1 : SC(__NR_getpid), 0, q[0], q[1], q[2], q[3] }; long r = SC(__NR_write, f, a, 36); return r < 0 ? r : n;
}
long ns_reach(const void *addr, int len) {      // may this address be talked to?
    if (!N.net || !addr || len < 2) return 0; u16 f = *(const u16 *)addr; return f == 2 || f == 10 ? -ENETUNREACH : f == 16 ? 1 : 0;
}

// ---- The next program ----

int ns_pack(int f) { return SC(__NR_write, f, &N, sizeof N) == sizeof N; }
void ns_unpack(int f) { SC(__NR_read, f, &N, sizeof N); if (S.id[EUID]) N.caps = 0; if (N.tab) { long r = open_table(N.tab, 0); if (r) die("no table of mounts", r); } }
int ns_any(void) { return N.on; }
