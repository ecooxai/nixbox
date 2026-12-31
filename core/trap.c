// The kernel interface. A seccomp filter lets nearly all system calls go straight to the phone's kernel, at full
// speed, and raises SIGSYS for the few that must be different here. The handler answers those in the
// same process: no VM, no tracer. Android's own filter for apps raises the same signal for what it forbids.
#include "nixbox.h"
#include <asm/sigcontext.h>
#include <asm/siginfo.h>
#include <linux/utsname.h>
#include <linux/openat2.h>
#include <linux/signal.h>
#include <linux/socket.h>
#include <linux/capability.h>
#include <asm/ucontext.h>
#define SIGMASK_SYS (1ul << (SIGSYS - 1))
#define NIX_RELEASE "7.4.0-nixbox"
#define SO_PEERCRED_ 17
#define SOL_SOCKET_ 1
struct ksigaction { u64 handler, flags, restorer, mask; };
struct ucred_ { int pid; u32 uid, gid; };
struct msghdr_ { void *name; int namelen; struct iovec *iov; u64 iovlen; void *control; u64 controllen; u32 flags; };
struct cmsg_ { u64 len; int level, type; };
extern char text_start[], text_end[];

// ---- Paths ----

// The first look at the phone's files: the app then asks the user, if they are not allowed yet
static char told_files;
static void want_files(void) {
    if (told_files) return; told_files = 1; char p[PATHLEN]; put(put(p, S.root), "/run/nixbox/phone-wanted");
    long f = SC(__NR_openat, AT_FDCWD, p, O_WRONLY | O_NONBLOCK | O_CLOEXEC, 0); if (f >= 0) { SC(__NR_write, f, "files\n", 6); SC(__NR_close, f); }
}

// What follows /proc/<pid>/root, which is our root for all our processes
const char *root_of(const char *p) {
    if (!(p = after(p, "/proc/"))) return 0; const char *q = after(p, "self"); if (!q) { q = p; while (*q >= '0' && *q <= '9') q++; if (q == p) return 0; } return inside(q, "/root");
}
#define USER_PKG "/home/nixbox/.local/pkg"
int strip_root(char *p, int len) {
    int n = 0; const char *r;
    p[len] = 0;
    if ((r = inside(p, S.real))) n = S.reallen; else if ((r = inside(p, S.root))) n = S.rootlen;
    else if ((r = inside(p, "/storage/emulated/0"))) { // seen as /android/storage
        int rest = len - 19; memmove(p + 16, p + 19, rest + 1); memcpy(p, "/android/storage", 16); return 16 + rest; }
    else return len;
    const char *u = inside(p + n, USER_PKG); if (u && *u) n = u - p;
    if (!u && (u = inside(p + n, CGROUPS))) { int k = len - (u - p); memmove(p + 14, u, k + 1); memcpy(p, "/sys/fs/cgroup", 14); return 14 + k; }
    len -= n; if (!len) { p[0] = '/'; p[1] = 0; return 1; }
    memmove(p, p + n, len + 1); return len;
}
int fd_path(int fd, char *out, int size) {   // host path of a directory descriptor or of the current directory
    long n;
    if (fd == AT_FDCWD) { n = SC(__NR_getcwd, out, size); return n > 0 ? n - 1 : n; }
    char l[40]; putnum(put(l, "/proc/self/fd/"), fd);
    n = SC(__NR_readlinkat, AT_FDCWD, l, out, size - 1); if (n >= 0) out[n] = 0; return n;
}
// Whether a path climbs above the place it starts from, depth directories below the root
static int climbs(const char *p, int depth) {
    while (*p) {
        while (*p == '/') p++;
        const char *s = p; while (*p && *p != '/') p++;
        int n = p - s; if (!n || (n == 1 && s[0] == '.')) continue;
        if (n == 2 && s[0] == '.' && s[1] == '.') { if (--depth < 0) return 1; } else depth++;
    }
    return 0;
}
static char *normal(char *d, char *from, const char *p) {  // appends p to the text at d, resolving . and .., not above from
    while (*p) {
        while (*p == '/') p++;
        const char *s = p; while (*p && *p != '/') p++;
        int n = p - s; if (!n || (n == 1 && s[0] == '.')) continue;
        if (n == 2 && s[0] == '.' && s[1] == '.') { while (d > from && *--d != '/'); continue; }
        *d++ = '/'; memcpy(d, s, n); d += n;
    }
    *d = 0; return d;
}
static const char *const host_dev[] = { "null", "zero", "full", "random", "urandom", "tty", "ptmx", "pts", "kgsl-3d0", "dma_heap", "ion", "ashmem", 0 };
const char *host_path(char *out, int *dirfd, const char *path) {
    const char *r; if (!path || !*path) return path;
    if (strlen(path) >= PATHLEN - 200) return 0;
    if (path[0] != '/') {
        if (path[0] == 'c' && (r = inside(path, "cgroup")) && fd_path(*dirfd, out, PATHLEN) == 7 && streq(out, "/sys/fs")) { char *e = put(put(out, S.root), CGROUPS); normal(e, e, r); return out; }
        if (path[0] != '.' || path[1] != '.') { if (!climbs(path, 0)) return path; }
        char *b = out; int n = fd_path(*dirfd, b, PATHLEN - 8); if (n < 0) return path;
        const char *in = inside(b, S.real); if (!in) in = inside(b, S.root); if (!in) return path;
        int depth = 0; for (const char *q = in; *q; q++) depth += *q == '/';
        if (!climbs(path, depth)) return path;
        if (n + strlen(path) + 2 >= PATHLEN) return 0;
        normal(b + n, b + (in - b), path); if (!b[in - b]) put(b + (in - b), "/");
        return out;
    }
    while (path[1] == '/') path++;
    if (path[1] == 'p' && ns_init() && (r = inside(path, "/proc/1"))) { char t[PATHLEN]; put(putnum(put(t, "/proc/"), ns_init()), r); r = host_path(out, dirfd, t); if (r && r != out) put(out, r); return r ? out : 0; }
    if (inside(path, S.root) || inside(path, S.real)) return path;
    if ((r = inside(path, "/proc"))) {
        const char *q = after(r, "/self/exe"); if (!q) q = after(r, "/thread-self/exe");
        if (!q && r[0] == '/') { const char *t = r + 1; if ((s64)getnum(&t) == SC(__NR_getpid)) q = after(t, "/exe"); }
        if (q && !*q) { int d = AT_FDCWD; char *e = put(out, S.root); put(e, S.exe); (void)d; return out; }
        if ((q = root_of(path)) && !climbs(q, 0)) { put(put(out, S.root), *q ? q : "/"); return out; }
        if ((q = inside(r, "/1")) && !climbs(r, 0) && init_pid()) { put(putnum(put(out, "/proc/"), init_pid()), q); return out; }
        return climbs(r, 0) ? (normal(put(out, S.root), out + S.rootlen, path), out) : path;
    }
    if ((r = inside(path, "/sys/fs/cgroup"))) { char *e = put(put(out, S.root), CGROUPS); normal(e, e, r); return out; }
    if (inside(path, "/sys") && !climbs(path, 0)) return path;
    if ((r = after(path, "/dev/"))) {
        for (int i = 0; host_dev[i]; i++) if (inside(r, host_dev[i])) return path;
        if (after(r, "fd/") || streq(r, "fd")) { put(put(out, "/proc/self/fd"), r + 2); return out; }
    }
    if ((r = inside(path, "/android/storage")) && !climbs(r, 0)) { want_files(); put(put(out, "/storage/emulated/0"), r); return out; }
    char *e = put(out, S.root);
    if (climbs(path, 0)) normal(e, e, path); else put(e, path);
    return out;
}

// ~/Android is a link that the kernel follows itself, so host_path never sees /android/storage there. Asked for directories entered and for what was refused
static void maybe_files(int d, const char *h) {
    if (told_files) return; const char *p = h, *r; while (*p && !(p[0] == 'A' && (p == h || p[-1] == '/') && inside(p, "Android"))) p++; if (!*p) return;
    if ((r = inside(h, S.root)) && inside(r, "/home/nixbox/Android")) { want_files(); return; }
    char t[PATHLEN]; long f = SC(__NR_openat, d, h, O_PATH | O_CLOEXEC, 0); if (f < 0) return; int n = fd_path(f, t, PATHLEN); SC(__NR_close, f); if (n > 0 && inside(t, "/storage/emulated")) want_files();
}

// What the user installed with pkg is in ~/.local/pkg and appears at its usual place, behind the system's own files.
// Called when host was not found; the path to try instead, or null.
const char *behind(char *out, const char *host) {
    const char *r = inside(host, S.root); if (!r) r = inside(host, S.real); if (!r) return 0;
    if (after(r, "/lib/") || after(r, "/bin/")) { if (strlen(r) > PATHLEN - 300) return 0; put(put(put(put(out, S.root), USER_PKG), "/usr"), r); return out; }
    if (!after(r, "/usr/") && !after(r, "/etc/") && !after(r, "/opt/")) return 0;
    if (strlen(r) > PATHLEN - 300) return 0; put(put(put(out, S.root), USER_PKG), r); return out;
}

// Lists of directories that are in both places: after the last name of the system's comes what only the user's has.
// Remembers for each descriptor how far it got; a list that starts again always has names of the system first, and that resets it.
static s64 list_at[4096];
static long list_dir(int fd, char *to, u64 size) {
    long r = SC(__NR_getdents64, fd, to, size);
    if (r < 0 || fd < 0 || fd >= 4096) return r;
    if (r > 0) { if (list_at[fd]) list_at[fd] = 0; return r; }
    char h[PATHLEN], c[PATHLEN]; int n = fd_path(fd, h, sizeof h);
    if (n < 0 || !behind(c, h)) return 0;
    long d = SC(__NR_openat, AT_FDCWD, c, O_RDONLY | O_DIRECTORY | O_CLOEXEC); if (d < 0) return 0;
    if (list_at[fd]) SC(__NR_lseek, d, list_at[fd], 0);
    while ((r = SC(__NR_getdents64, d, to, size)) > 0) {
        long k = 0;
        for (long o = 0; o < r;) {
            u16 len = *(u16 *)(to + o + 16); const char *name = to + o + 19; list_at[fd] = *(s64 *)(to + o + 8);
            if (!streq(name, ".") && !streq(name, "..") && SC(__NR_faccessat, fd, name, 0) == -ENOENT) { if (k != o) memmove(to + k, to + o, len); k += len; }
            o += len;
        }
        if (k) { r = k; break; }
    }
    SC(__NR_close, d); return r < 0 ? 0 : r;
}

// ---- Who owns what ----

// Everything belongs to the app's user. Programs are told an owner that fits the place.
enum { NOT_KNOWN, ROOTS, USERS, OURS /* of who asks */ };
static u32 uid_of(int o) { return o == ROOTS ? ns_seen(0) : o == USERS ? ns_seen(ID_USER) : S.id[EUID]; }
static const char *in_root(const char *p) { const char *r = inside(p, S.real); return r ? r : inside(p, S.root); }
static int place(const char *p) {
    const char *r = in_root(p);
    if (!r) { if (*p != '/') return OURS; r = p; }
    if (inside(r, "/home/nixbox") || inside(r, "/run/user/1000") || inside(r, "/storage") || inside(r, "/android")) return USERS;
    if (inside(r, "/tmp") || inside(r, "/dev") || inside(r, "/proc") || inside(r, "/var/tmp")) return *r && !streq(r, "/tmp") && !streq(r, "/var/tmp") ? OURS : ROOTS;
    return ROOTS;
}
static u32 owner(const char *p) { return uid_of(place(p)); }
// Asking for the path of a descriptor is slow, and programs that walk through a tree ask for the owner of every file. So this remembers what was
// found, by the file itself: device, inode and time of change, which a rename or a new file with the old number changes (its clock ticks
// slowly, so what is removed here counts too). Four bits of an entry are
// the answer: the place of the file, and the one of all that is below it when that is the same for all. An entry is one word, so threads need no lock.
// Another process can rename a folder, which changes nothing in the files below it: so an entry is good for a second.
#define KNOWN 512      // one page
#ifdef __aarch64__
static u64 second(void) { u64 t, f; asm volatile("mrs %0, cntvct_el0\n mrs %1, cntfrq_el0" : "=r"(t), "=r"(f)); return f ? t / f : 0; }
#else
static u64 second(void) { return __builtin_ia32_rdtsc() >> 31; }      // tests only
#endif
static u64 known[KNOWN]; static u32 moved, gone;      // counts of folders that moved or went, and of files that went
static u64 identity(const struct stat *st) {
    u64 k = st->st_dev * 0x9e3779b97f4a7c15ul ^ st->st_ino; k = (k ^ k >> 32) * 0xd6e8feb86659fd93ul; if ((st->st_mode & S_IFMT) != S_IFDIR) k ^= ((u64)st->st_ctime << 30 ^ st->st_ctime_nsec) + (u64)gone * 0xa0761d6478bd642ful;     // a folder's time changes with every file in it
    k ^= (u64)moved << 50;
    k ^= second() * 0x9e3779b97f4a7c15ul;
    k = (k ^ k >> 32) * 0xd6e8feb86659fd93ul; return (k ^ k >> 29) & ~15ul;
}
static void remember(const struct stat *st, u64 k, int self, int below) { if (st->st_nlink) __atomic_store_n(&known[k >> 55], k | below << 2 | self, __ATOMIC_RELAXED); }
static int recall(u64 k) { u64 v = __atomic_load_n(&known[k >> 55], __ATOMIC_RELAXED); return (v ^ k) < 16 ? v & 15 : 0; }
// The place of all that is in the directory p
static int places_below(const char *p) {
    const char *r = in_root(p); if (!r) r = p; static const char *const mixed[] = { "", "/", "/home", "/run", "/run/user", "/var", 0 };
    for (int i = 0; mixed[i]; i++) if (streq(r, mixed[i])) return NOT_KNOWN;
    int o = place(p); return streq(r, "/tmp") || streq(r, "/var/tmp") ? OURS : o;
}
// The owner of host, a path as host_path gives it, from dirfd. st: what the kernel said about the file, or null. nofollow: it is no link to elsewhere.
static u32 owner_at(int dirfd, const char *host, const struct stat *st, int nofollow) {
    char b[PATHLEN]; int n, self = !host || !*host || streq(host, "."), v, o; struct stat dir; u64 k = 0;
    if (!self && host[0] == '/') return owner(host);
    if (dirfd != AT_FDCWD) {
        if (!self || !st) { if (SC(__NR_fstat, dirfd, &dir)) return S.id[EUID]; k = identity(&dir); } else k = identity(st);
        v = recall(k); o = self ? v & 3 : v >> 2;
        if (!o) {
            n = fd_path(dirfd, b, sizeof b); if (n < 0) return S.id[EUID];
            int below = *b == '/' ? places_below(b) : NOT_KNOWN; remember(self && st ? st : &dir, k, place(b), below); o = self ? place(b) : below;
            if (!o) { if (n + strlen(host) + 2 > PATHLEN) return S.id[EUID]; normal(b + n, b, host); return owner(b); }
        }
        if (!self && st && nofollow) { int one = 1; for (const char *q = host; *q; q++) if (*q == '/') one = 0; if (one) remember(st, identity(st), o, o); }
        return uid_of(o);
    }
    n = fd_path(dirfd, b, sizeof b); if (n < 0) return S.id[EUID]; if (self) return owner(b);
    if (n + strlen(host) + 2 > PATHLEN) return S.id[EUID]; normal(b + n, b, host); return owner(b);
}
static int foreign(u32 uid) { return uid == S.appuid || uid >= 10000; }

static void put_state(char *b, const char *guest_exe, const char *host, const u32 *id, u64 mask, int bag) {
    char *p = put(b, "NIXBOX=");
    for (int i = 0; i < IDS; i++) { u32 v = id[i]; for (int k = 9; k--;) { p[k] = '0' + v % 10; v /= 10; } p += 9; *p++ = ':'; }
    p = putnum(p, S.appuid); p = put(p, ":1:"); *p++ = S.debug ? '1' : '0'; *p++ = ':'; p = putnum(p, mask >> 32); *p++ = ':'; p = putnum(p, mask & 0xffffffff); *p++ = ':'; p = putnum(p, bag + 1); *p++ = ':';
    p = put(p, S.root); *p++ = '\n'; p = put(p, guest_exe); *p++ = '\n'; p = put(p, host); *p++ = '\n'; put(p, S.real);
}

// ---- Starting programs ----

static u32 *my_slot(void);
static char *strcpy_(char *d, const char *s) { put(d, s); return d; }
long do_exec(int dirfd, const char *path, char **argv, char **envp, int flags, u64 mask) {
    int first = S.exe[0] == 1;
    char buf[PATHLEN], over[PATHLEN]; char head[256]; char interp[256], arg[128]; const char *host; long fd; u32 id[IDS]; struct stat st;
    int argc = 0, envc = 0; if (argv) while (argv[argc]) argc++; if (envp) while (envp[envc]) envc++;
    // at most two more arguments for each script on the way to an interpreter
    long bytes = (argc + 12 + envc + 3) * 8, big = 0; char **av;
    if (bytes > 8192) { av = (char **)SC(__NR_mmap, 0, bytes, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0); if ((long)av < 0 && (long)av > -4096) return (long)av; big = bytes; }
    else av = __builtin_alloca(bytes);
    char **ev = av + argc + 12; long r;
    char **a = av + 8; for (int i = 0; i < argc; i++) a[i] = argv[i]; a[argc] = 0;
    if (!argc) { a[0] = (char *)path; a[1] = 0; }
    memcpy(id, S.id, sizeof id);
    const char *cur = path; int script = 0;
    for (;;) {
        int d = dirfd; const char *is = cur; if (ns_mounts()) { r = ns_path(over, dirfd, cur, 1); if (r >= 0) is = strcpy_(__builtin_alloca(strlen(over) + 1), over); else if (r != -EOPNOTSUPP) goto fail; }
        host = host_path(buf, &d, is); r = -ENAMETOOLONG; if (!host) goto fail;
        if ((flags & AT_EMPTY_PATH) && !*cur) { putnum(put(buf, "/proc/self/fd/"), dirfd); host = buf; d = AT_FDCWD; }
        fd = SC(__NR_openat, d, host, O_RDONLY | O_CLOEXEC);
        if (fd == -ENOENT && behind(over, host)) fd = SC(__NR_openat, AT_FDCWD, over, O_RDONLY | O_CLOEXEC);
        if (fd < 0) { r = fd; goto fail; }
        r = SC(__NR_fstat, fd, &st); long n = SC(__NR_pread64, fd, head, sizeof head - 1, 0);
        r = -EACCES; if ((st.st_mode & S_IFMT) != S_IFREG || !(st.st_mode & 0111)) { SC(__NR_close, fd); goto fail; }
        if (n > 4 && head[0] == '#' && head[1] == '!' && script < 3) {
            SC(__NR_close, fd); head[n] = 0; char *p = head + 2, *q, *z = interp;
            while (*p == ' ' || *p == '\t') p++;
            while (*p && *p != ' ' && *p != '\t' && *p != '\n' && *p != '\r') *z++ = *p++; *z = 0;
            while (*p == ' ' || *p == '\t') p++;
            q = p; while (*q && *q != '\n') q++; while (q > p && (q[-1] == ' ' || q[-1] == '\t' || q[-1] == '\r')) q--; *q = 0;
            char *self = (char *)cur; if (script) self = __builtin_memcpy(__builtin_alloca(strlen(cur) + 1), cur, strlen(cur) + 1);
            a[0] = self; 
            if (*p) *--a = put(arg, p) ? __builtin_memcpy(__builtin_alloca(strlen(arg) + 1), arg, strlen(arg) + 1) : 0;
            char *iname = __builtin_memcpy(__builtin_alloca(strlen(interp) + 1), interp, strlen(interp) + 1);
            *--a = iname; cur = iname; dirfd = AT_FDCWD; flags = 0; script++; r = -ENOENT; if (!*cur) goto fail; continue;
        }
        r = -ENOEXEC;
        if (n < 64 || memcmp(head, "\177ELF", 4) || head[18] != (char)EM_AARCH64) { SC(__NR_close, fd); goto fail; }
        break;
    }
    // the file's real name, for /proc/self/exe
    int n = fd_path(fd, buf, PATHLEN); SC(__NR_close, fd); if (n < 0) { r = n; goto fail; }
    char *guest = __builtin_alloca(n + 24); memcpy(guest, buf, n + 1); strip_root(guest, n);
    if ((st.st_mode & S_ISUID) && !S.id[UNS] && owner(buf) == 0) id[EUID] = id[SUID] = 0;
    if ((st.st_mode & S_ISGID) && !S.id[UNS] && owner(buf) == 0) id[EGID] = id[SGID] = 0;
    char *state = __builtin_alloca(2 * n + S.rootlen + S.reallen + 360); int bag = guest_pack(); if (bag == -2) { r = -EMFILE; goto fail; } put_state(state, guest, buf, id, mask, bag);
    if (first) state[7 + 10 * IDS + 0] = state[7 + 10 * IDS];
    if (first) { char *f = state + 7 + 10 * IDS; while (*f != ':') f++; f[1] = '0'; }
    int k = 0; ev[k++] = state; for (int i = 0; i < envc; i++) if (!after(envp[i], "NIXBOX=")) ev[k++] = envp[i];
    if (after(guest, "/usr/lib/systemd/systemd")) ev[k++] = "LD_PRELOAD=/usr/lib/nixbox/libmanager.so"; ev[k] = 0;
    if (S.debug) logline("exec", guest, 0);
    // A child of vfork shares our memory and cannot give its stack back once it is another program: the kernel clears this word then
    u32 *slot = my_slot(); long old = 0; if (slot) { if (SC(__NR_prctl, 40 /* PR_GET_TID_ADDRESS */, &old)) old = 0; SC(__NR_set_tid_address, slot); }
    r = SC(__NR_execve, S.loader, a, ev);
    if (slot) SC(__NR_set_tid_address, old); if (bag >= 0) SC(__NR_close, bag);
fail:
    if (big) SC(__NR_munmap, av, big);
    return r;
}

// ---- Calls ----

static struct ksigaction sys;      // what the program wants to do about SIGSYS
// These know what to do where there are no filters and no namespaces, and have been tried so
static int plain(void) { return !!after(S.exe, "/usr/lib/systemd/"); }

static long copy_file(int fd, const char *hsrc, int nd, const char *hdst, int follow) {  // for hard links, which Android refuses
    struct stat st; long r = SC(__NR_newfstatat, fd, hsrc, &st, follow ? 0 : AT_SYMLINK_NOFOLLOW); if (r) return r;
    if ((st.st_mode & S_IFMT) == S_IFLNK) {
        char t[PATHLEN]; r = SC(__NR_readlinkat, fd, hsrc, t, PATHLEN - 1); if (r < 0) return r; t[r] = 0; return SC(__NR_symlinkat, t, nd, hdst);
    }
    if ((st.st_mode & S_IFMT) != S_IFREG) return -EPERM;
    long in = SC(__NR_openat, fd, hsrc, O_RDONLY | O_CLOEXEC); if (in < 0) return in;
    long out = SC(__NR_openat, nd, hdst, O_WRONLY | O_CREAT | O_EXCL | O_CLOEXEC, st.st_mode & 0777 | 0200);
    if (out < 0) { SC(__NR_close, in); return out; }
    while ((r = SC(__NR_sendfile, out, in, 0, 1 << 24)) > 0);
    SC(__NR_fchmod, out, st.st_mode & 07777);
    struct __kernel_timespec ts[2] = { { st.st_atime, st.st_atime_nsec }, { st.st_mtime, st.st_mtime_nsec } };
    SC(__NR_utimensat, out, 0, ts, 0);
    SC(__NR_close, in); SC(__NR_close, out); if (r < 0) SC(__NR_unlinkat, nd, hdst, 0); return r;
}
// Abstract names are one space for all apps of the phone: the X server of a second NixBox would find ":0" taken and not start. Ours end in "~" and the number of the app.
// Returns how many bytes of the name (with its leading zero) are left without that ending, or 0 if it is not there.
static char *ending(char *d) { d = putnum(put(d, "~"), S.appuid); return ns_net() ? putnum(put(d, "."), ns_net()) : d; }      // names belong to the network
static int own_name(const char *p, int n) { char t[32]; int l = ending(t) - t; if (n <= l + 1) return 0; for (int i = 0; i < l; i++) if (p[n - l + i] != t[i]) return 0; return n - l; }
static int abstract_addr(struct sockaddr_un *out, const struct sockaddr_un *g, int len) {
    int n = len - 2, hex = n == 6; if (n < 2 || n > 108 - (ns_net() ? 24 : 12) || own_name(g->sun_path, n)) return 0;
    for (int i = 1; i < n && hex; i++) { char c = g->sun_path[i]; hex = c >= '0' && c <= '9' || c >= 'a' && c <= 'f'; } if (hex) return 0;   // a name the kernel gave, which nobody else has
    out->sun_family = AF_UNIX; memcpy(out->sun_path, g->sun_path, n); return ending(out->sun_path + n) - (char *)out;
}
// Unix socket addresses contain paths. Returns the length for the kernel; a long path goes through a descriptor.
static int sock_addr(struct sockaddr_un *out, const void *ga, int len, int *tmpfd) {
    const struct sockaddr_un *g = ga; *tmpfd = -1;
    if (!g || len < 3 || g->sun_family != AF_UNIX) return 0; if (!g->sun_path[0]) return abstract_addr(out, g, len);
    char p[PATHLEN], gp[112]; int n = len - 2; if (n > 108) n = 108; memcpy(gp, g->sun_path, n); gp[n] = 0;
    int d = AT_FDCWD; char m[PATHLEN]; const char *h = host_path(p, &d, ns_mounts() && ns_path(m, AT_FDCWD, gp, 1) >= 0 ? m : gp); int l = strlen(h);
    out->sun_family = AF_UNIX;
    if (l >= 107) {
        const char *base = h; for (const char *q = h; *q; q++) if (*q == '/') base = q + 1;
        char dir[PATHLEN]; memcpy(dir, h, base - h); dir[base - h] = 0;
        long fd = SC(__NR_openat, AT_FDCWD, dir, O_PATH | O_DIRECTORY | O_CLOEXEC); if (fd < 0) return fd;
        *tmpfd = fd; char *e = putnum(put(out->sun_path, "/proc/self/fd/"), fd); *e++ = '/'; if (strlen(base) > 80) return -ENAMETOOLONG; l = put(e, base) - out->sun_path;
    } else memcpy(out->sun_path, h, l + 1);
    return l + 3;
}
static long low_port(int fd, const u8 *g, int len, long r) {   // apps cannot have ports below 1024: 22 becomes 8022
    if (r != -EACCES || len < 16 || len > 28) return r;
    int fam = *(const u16 *)g, port = g[2] << 8 | g[3]; if ((fam != 2 && fam != 10) || port >= 1024) return r;
    u8 b[28]; memcpy(b, g, len); port += 8000; b[2] = port >> 8; b[3] = port;
    return SC(__NR_bind, fd, b, len);
}
// Android hides /proc/net from apps. Which ports are listened on is noted here, "port inode" a line; the dashboard looks up who has the socket
static void note_listener(int fd) {
    u8 b[28]; int n = sizeof b; struct stat st; if (SC(__NR_getsockname, fd, b, &n) || (*(u16 *)b != 2 && *(u16 *)b != 10) || SC(__NR_fstat, fd, &st)) return;
    char p[PATHLEN], t[48]; put(put(p, S.root), "/run/nixbox/listeners"); char *e = putnum(t, b[2] << 8 | b[3]); *e++ = ' '; e = putnum(e, st.st_ino); *e++ = '\n';
    long f = SC(__NR_openat, AT_FDCWD, p, O_WRONLY | O_CREAT | O_APPEND | O_CLOEXEC, 0644); if (f >= 0) { SC(__NR_write, f, t, e - t); SC(__NR_close, f); }
}
static int keepcaps;   // set by a root process that will give up its user but not yet its rights (setpriv, capsh)
static long setids(int r, int e, int s, long a, long b, long c) {
    u32 *id = S.id; int root = ns_root() || keepcaps; long v[3] = { a, b, c }; int at[3] = { r, e, s };
    for (int i = 0; i < 3; i++) if ((int)v[i] != -1 && !root && v[i] != id[r] && v[i] != id[e] && v[i] != id[s]) return -EPERM;
    for (int i = 0; i < 3; i++) if ((int)v[i] != -1) id[at[i]] = v[i];
    write_ids(); return 0;
}
static u32 peer_uid(int pid) {   // what a process believes to be
    char p[40], b[70]; put(putnum(put(p, "/proc/"), pid), "/environ");
    long fd = SC(__NR_openat, AT_FDCWD, p, O_RDONLY | O_CLOEXEC); if (fd < 0) return S.id[EUID];
    long n = SC(__NR_read, fd, b, 69); SC(__NR_close, fd); if (n < 27) return S.id[EUID]; b[n] = 0;
    const char *q = after(b, "NIXBOX="); if (!q) return S.id[EUID]; q += 10; return getnum(&q);
}

// A call during which signals may arrive. It is prepared on a stack of ours but made on the program's own, which may be a small
// signal stack: so little is kept there.
struct later { long nr, a[6]; int open, close; u64 mask, set[2]; struct msghdr_ m; struct sockaddr_un u; char c[512]; };
#define LATER 880
_Static_assert(sizeof(struct later) <= LATER && LATER % 16 == 0, "LATER");
// mmap with an address past 512 GB, where most phones have no user space; the filter sends only these here. V8 (Chromium, Electron, Node) reserves its
// sandbox and asks for shared memory that way, and refuses shared memory that lies below the sandbox. The kernel ignores such an address and puts both
// where it likes: without this, WebGPU ends in one of three starts of the browser, with no call that fails.
static long far_mmap(long *a) {
    const u64 G = 1ul << 30, top = 512 * G, size = a[1]; long r = SC(__NR_mmap, a[0], size, a[2], a[3], a[4], a[5]);
#define BAD(x) ((x) < 0 && (x) > -4096)
#define AT(at) SC(__NR_mmap, at, size, a[2], a[3] | MAP_FIXED_NOREPLACE, a[4], a[5])
    if (BAD(r) || r == a[0] || (a[3] & (MAP_FIXED | MAP_FIXED_NOREPLACE))) return r;
    if (size >= 64 * G && (int)a[4] < 0 && a[2] == PROT_NONE) {     // a sandbox: as low as it fits, to have space above it
        if ((u64)r > 128 * G) for (u64 at = 4 * G; at + size <= 384 * G; at += 4 * G) { long x = AT(at); if (!BAD(x)) { SC(__NR_munmap, r, size); return x; } }
    } else if ((int)a[4] >= 0 && (a[3] & MAP_SHARED) && size < 8 * G) {     // shared memory: near the top
        u64 s = (u64)a[0] >> 12;
        for (u64 room = 32 * G; room >= G && room > size; room >>= 1) for (int i = 0; i < 2; i++) {
            s = s * 6364136223846793005ul + 1442695040888963407ul; long x = AT((top - room + (s >> 8) % (room - size)) & ~0xfffful);
            if (!BAD(x)) { SC(__NR_munmap, r, size); return x; }
        }
    }
    return r;
#undef AT
#undef BAD
}
static long later(struct later *l, int open, int nr, long a, long b, long c, long d, long e, long f) { l->nr = nr; l->open = open; l->a[0] = a; l->a[1] = b; l->a[2] = c; l->a[3] = d; l->a[4] = e; l->a[5] = f; return 0; }
// Android forbids opening a memory file again through /proc/self/fd, which programs do to hand out a read-only one: this gives the same
// file, though writable. Without it they fall back to files on the disk, or fail.
static long memory_file(const char *h, long fl) {
    const char *r = after(h, "/proc/"), *q; if (!r) return -EACCES; if ((q = after(r, "self"))) r = q; else { long n = 0; while (*r >= '0' && *r <= '9') n = n * 10 + *r++ - '0'; if (n != SC(__NR_getpid)) return -EACCES; }
    if (!(r = after(r, "/fd/")) || !*r) return -EACCES; int fd = 0; for (; *r; r++) { if (*r < '0' || *r > '9' || fd > 1 << 20) return -EACCES; fd = fd * 10 + *r - '0'; }
    char c[64]; long n = SC(__NR_readlinkat, AT_FDCWD, h, c, sizeof c - 1); if (n < 0) return -EACCES; c[n] = 0;
    if (after(c, "/memfd:shared-memory-region")) return -EACCES;    // Chromium: checks that it is read-only, and has another way when refused
    return after(c, "/memfd:") ? SC(__NR_fcntl, fd, fl & O_CLOEXEC ? F_DUPFD_CLOEXEC : F_DUPFD, 0) : -EACCES;
}
// Kernels before 5.8 do not tell which mount a file is on (STATX_MNT_ID) nor whether it is the top of one (STATX_ATTR_MOUNT_ROOT). systemd cannot
// load a single unit without, so the desktop never started on phones with 5.4 or older. /proc/self/fdinfo knows the mount there too.
static long fdinfo(int fd, const char *name) {
    char p[40], b[256], *e = put(p, "/proc/self/fdinfo/"), t[12]; int n = 0; do t[n++] = '0' + fd % 10; while (fd /= 10); while (n) *e++ = t[--n]; *e = 0;
    long f = SC(__NR_openat, AT_FDCWD, p, O_RDONLY | O_CLOEXEC, 0); if (f < 0) return f; long r = SC(__NR_read, f, b, sizeof b - 1); SC(__NR_close, f); if (r < 0) return r; b[r] = 0;
    for (const char *q = b; *q; q++) { const char *v = after(q, name); if (!v) continue; while (*v == ' ' || *v == '\t') v++; long id = 0; while (*v >= '0' && *v <= '9') id = id * 10 + *v++ - '0'; return id; }
    return -ENOENT;
}
static long mount_of(int fd) { return fdinfo(fd, "mnt_id:"); }
// Before 4.11 there is no statx at all
static long old_statx(int d, const char *h, long fl, struct statx *x) {
    struct stat s; long r = SC(__NR_newfstatat, d, h, &s, fl & (AT_SYMLINK_NOFOLLOW | AT_NO_AUTOMOUNT | AT_EMPTY_PATH)); if (r) return r;
#define MAJOR(v) ((v) >> 8 & 0xfff)
#define MINOR(v) ((v) & 0xff | (v) >> 12 & 0xfff00)
    memset(x, 0, sizeof *x); x->stx_mask = 0x7ff; x->stx_blksize = s.st_blksize; x->stx_nlink = s.st_nlink; x->stx_uid = s.st_uid; x->stx_gid = s.st_gid; x->stx_mode = s.st_mode; x->stx_ino = s.st_ino; x->stx_size = s.st_size; x->stx_blocks = s.st_blocks;
    x->stx_atime.tv_sec = s.st_atime; x->stx_atime.tv_nsec = s.st_atime_nsec; x->stx_mtime.tv_sec = s.st_mtime; x->stx_mtime.tv_nsec = s.st_mtime_nsec; x->stx_ctime.tv_sec = s.st_ctime; x->stx_ctime.tv_nsec = s.st_ctime_nsec;
    x->stx_rdev_major = MAJOR(s.st_rdev); x->stx_rdev_minor = MINOR(s.st_rdev); x->stx_dev_major = MAJOR(s.st_dev); x->stx_dev_minor = MINOR(s.st_dev); return 0;
}
// Before 5.4 the phones' kernels have pidfds, which Android itself needs, but cannot wait for one or make one with a new process: systemd starts
// every service that way. The start is done again from here without the flag, and the parent opens the pidfd before it goes on where it was (x17).
void clone_pidfd(void);
asm("clone_pidfd: mov x8, #220\n svc #0\n cmp x0, #0\n b.le 1f\n stp x0, x1, [sp, #-16]!\n mov x1, #0\n mov x8, #434\n svc #0\n str w0, [x2]\n ldp x0, x1, [sp], #16\n mov x8, #220\n1: br x17\n");
static long statx_at(int d, const char *h, long fl, long mask, struct statx *st) {
    long r = SC(__NR_statx, d, h, fl, mask, st), id, up; if (r == -ENOSYS) r = old_statx(d, h, fl, st); if (r || st->stx_attributes_mask & 0x2000 || !(mask & 0x5000 /* MNT_ID, MNT_ID_UNIQUE */) && mask != 0x101 /* TYPE, INO: how it asks for the top */) return r;
    int mine = *h || d < 0; long f = mine ? SC(__NR_openat, d, *h ? h : ".", O_PATH | O_CLOEXEC | (fl & AT_SYMLINK_NOFOLLOW ? O_NOFOLLOW : 0), 0) : d; if (f < 0) return 0;
    if ((id = mount_of(f)) >= 0) {
        st->stx_mnt_id = id; st->stx_mask |= 0x1000; st->stx_attributes_mask |= 0x2000;
        if ((st->stx_mode & S_IFMT) == S_IFDIR && (up = SC(__NR_openat, f, "..", O_PATH | O_CLOEXEC, 0)) >= 0) { long u = mount_of(up); SC(__NR_close, up); if (u >= 0 && u != id) st->stx_attributes |= 0x2000; }
    }
    if (mine) SC(__NR_close, f); return 0;
}
static long call(struct ucontext *uc, int nr, long *a, struct later *l) {
    char b[PATHLEN]; int d = (int)a[0]; const char *h; long r;
    switch (nr) {
    case __NR_openat: case __NR_openat2: {
        long fl = a[2], mode = a[3];
        if (nr == __NR_openat2) { const struct open_how *w = (void *)a[2]; fl = w->flags; mode = w->mode; }
        if (!(h = host_path(b, &d, (char *)a[1]))) return -ENAMETOOLONG;
        if ((r = camera_name(h)) >= 0) return camera_open(r, fl); if ((r = ns_open(d, h, fl)) != -EOPNOTSUPP) return r;
        if ((r = cgroup_open(d, h, fl)) != -EOPNOTSUPP) return r;
        r = SC(__NR_openat, d, h, fl, mode); u64 k; if (NO_NS_FILE(r)) return SC(__NR_openat, AT_FDCWD, NS_FILE, fl, mode); if ((fl & O_DIRECTORY) || r == -EACCES) maybe_files(d, h);
        if (r == -ENOENT && !(fl & O_CREAT) && !after(h, "/sys/")) { char c[PATHLEN]; if (behind(c, h)) r = SC(__NR_openat, AT_FDCWD, c, fl, mode); return r; }
        if (r == -EACCES || r == -ENOENT && after(h, "/sys/")) {
            if (r == -EACCES && ((r = memory_file(h, fl)) >= 0 || (r = hardware_open(h, fl)) >= 0)) return r;
            if (h[0] == '/' && (after(h, "/proc/") || after(h, "/sys/"))) {   // what Android hides has a stand-in
                char c[PATHLEN]; put(put(put(c, S.root), "/usr/lib/nixbox"), h); long q = SC(__NR_openat, AT_FDCWD, c, fl & ~O_CREAT, 0); return q >= 0 ? q : r;
            }
            struct stat st;     // root may open what the mode forbids
            if (!S.id[EUID] && !SC(__NR_newfstatat, d, h, &st, 0) && st.st_uid == S.appuid && (st.st_mode & 0600) != 0600 && !SC(__NR_fchmodat, d, h, st.st_mode & 07777 | 0600)) {
                r = SC(__NR_openat, d, h, fl, mode); SC(__NR_fchmodat, d, h, st.st_mode & 07777);
            }
        }
        return r;
    }
    case __NR_newfstatat: case __NR_fstat: {
        struct stat *st; int here = 1;     // not one of pkg, which is elsewhere in truth
        if (nr == __NR_fstat) { st = (void *)a[1]; r = SC(__NR_fstat, d, st); h = ""; }
        else { if (a[1] && !(h = host_path(b, &d, (char *)a[1]))) return -ENAMETOOLONG; if (!a[1]) h = ""; st = (void *)a[2];
            r = SC(__NR_newfstatat, d, h, st, a[3]); u64 k; if (NO_NS_FILE(r)) { r = SC(__NR_newfstatat, AT_FDCWD, NS_FILE, st, a[3]); if (!r) st->st_ino = k; return r; }
            if (r == -ENOENT) { char c[PATHLEN]; if (behind(c, h)) r = SC(__NR_newfstatat, AT_FDCWD, c, st, a[3]); here = 0; }
            if (r == -EACCES && after(h, "/proc/") || r < 0 && after(h, "/sys/")) { char c[PATHLEN]; put(put(put(c, S.root), "/usr/lib/nixbox"), h); r = SC(__NR_newfstatat, AT_FDCWD, c, st, a[3]); } }
        if (r == 0 && *h && camera_name(h) >= 0) { st->st_mode = S_IFCHR | 0666; st->st_rdev = 81 << 8 | 0x40 + camera_name(h); st->st_size = 0; }
        if (r == 0 && foreign(st->st_uid)) st->st_uid = st->st_gid = (st->st_mode & S_IFMT) == S_IFSOCK && !*h ? S.id[EUID] : owner_at(d, h, st, here && nr != __NR_fstat && (a[3] & AT_SYMLINK_NOFOLLOW));
        return r;
    }
    case __NR_statx: {
        struct statx *st = (void *)a[4]; if (a[1] && !(h = host_path(b, &d, (char *)a[1]))) return -ENAMETOOLONG; if (!a[1]) h = "";
        r = statx_at(d, h, a[2], a[3], st); u64 k; if (NO_NS_FILE(r)) { r = statx_at(AT_FDCWD, NS_FILE, a[2], a[3], st); if (!r) st->stx_ino = k; return r; }
        if (r == -ENOENT) { char c[PATHLEN]; if (behind(c, h)) r = statx_at(AT_FDCWD, c, a[2], a[3], st); }
        if (r == -EACCES && after(h, "/proc/") || r < 0 && after(h, "/sys/")) { char c[PATHLEN]; put(put(put(c, S.root), "/usr/lib/nixbox"), h); r = statx_at(AT_FDCWD, c, a[2], a[3], st); }
        if (r == 0 && camera_name(h) >= 0) { st->stx_mode = S_IFCHR | 0666; st->stx_rdev_major = 81; st->stx_rdev_minor = 0x40 + camera_name(h); st->stx_size = 0; }
        static const char *const mounts[] = { "/proc", "/sys", "/dev", "/dev/shm", "/dev/pts", "/run", "/sys/fs/cgroup", 0 };     // as systemd wants them
        if (r == 0) for (int i = 0; a[1] && mounts[i]; i++) if (streq((char *)a[1], mounts[i])) { st->stx_attributes |= 0x2000; st->stx_attributes_mask |= 0x2000; }
        if (r == 0 && foreign(st->stx_uid)) st->stx_uid = st->stx_gid = owner_at(d, h, 0, 0);
        return r;
    }
    case __NR_faccessat: case __NR_faccessat2:
        if (!(h = host_path(b, &d, (char *)a[1]))) return -ENAMETOOLONG;
        if (nr == __NR_faccessat2 && (a[3] & AT_EMPTY_PATH) && !*h) return 0;
        if (nr == __NR_faccessat2 && (a[3] & AT_SYMLINK_NOFOLLOW)) { struct stat st; return SC(__NR_newfstatat, d, h, &st, AT_SYMLINK_NOFOLLOW); }
        r = SC(__NR_faccessat, d, h, a[2]); u64 k; if (NO_NS_FILE(r)) return a[2] & 3 ? -EACCES : 0;
        if (r == -ENOENT) { char c[PATHLEN]; if (behind(c, h)) r = SC(__NR_faccessat, AT_FDCWD, c, a[2]); }
        if (r == -EACCES && after(h, "/proc/") || r < 0 && after(h, "/sys/")) { char c[PATHLEN]; put(put(put(c, S.root), "/usr/lib/nixbox"), h); if (!SC(__NR_faccessat, AT_FDCWD, c, a[2] & ~2)) return a[2] & 2 ? r : 0; }
        if (r == -EACCES && !S.id[EUID] && !(a[2] & 1)) r = SC(__NR_faccessat, d, h, 0);
        return r;
    case __NR_readlinkat: {
        h = a[1] ? host_path(b, &d, (char *)a[1]) : ""; if (!h) return -ENAMETOOLONG;
        const char *g = (char *)a[1], *q = g ? after(g, "/proc/") : 0;
        const char *top = q ? root_of(g) : 0; if (top && !*top) { if (a[3]) *(char *)a[2] = '/'; return a[3] ? 1 : -EINVAL; }
        if (q && !top && h == b && !after(b, "/proc/")) { char z[PATHLEN]; int n = put(z, S.exe) - z; n = ns_out(z, n); if (n > a[3]) n = a[3]; memcpy((void *)a[2], z, n); return n; }
        char t[PATHLEN]; r = ns_link(d, h, t); if (r >= 0) { if (r > a[3]) r = a[3]; memcpy((void *)a[2], t, r); return r; } r = SC(__NR_readlinkat, d, h, t, PATHLEN - 1);
        if (r == -ENOENT && h != t) { char c[PATHLEN]; if (behind(c, h)) r = SC(__NR_readlinkat, AT_FDCWD, c, t, PATHLEN - 1); }
        if (r < 0) return r;
        t[r] = 0;
        if (q && r > 0 && streq(t, S.loader)) {      // another process' program
            const char *z = q; u64 pid = getnum(&z); if (pid == 1) pid = init_pid(); char p[40], e[1200]; put(putnum(put(p, "/proc/"), pid), "/environ");
            long fd = SC(__NR_openat, AT_FDCWD, p, O_RDONLY | O_CLOEXEC);
            if (fd >= 0) { long n = SC(__NR_read, fd, e, sizeof e - 1); SC(__NR_close, fd); if (n > 0) { e[n] = 0; char *s = e; while (*s && *s != '\n') s++; if (*s) { char *f = ++s; while (*s && *s != '\n') s++; *s = 0; r = put(t, f) - t; } } }
        } else r = strip_root(t, r); if (q) r = ns_out(t, r);
        if (r > a[3]) r = a[3]; memcpy((void *)a[2], t, r); return r;
    }
    case __NR_getcwd: {
        char t[PATHLEN]; r = SC(__NR_getcwd, t, PATHLEN); if (r < 0) return r; r = ns_out(t, strip_root(t, r - 1)) + 1; if (r > a[1]) return -ERANGE; memcpy((void *)a[0], t, r); return r;
    }
#define PATH_AT(i, dfd) (h = (d = (int)(dfd), host_path(b, &d, (char *)a[i])))
    case __NR_mkdirat: if (!PATH_AT(1, a[0])) return -ENAMETOOLONG; r = SC(nr, d, h, a[2]); if (!r) cgroup_made(d, h); return r;
    case __NR_mknodat:
        if (!PATH_AT(1, a[0])) return -ENAMETOOLONG;
        if ((a[2] & S_IFMT) == S_IFCHR || (a[2] & S_IFMT) == S_IFBLK) return S.id[EUID] ? -EPERM : SC(nr, d, h, S_IFREG | a[2] & 0777, 0);
        return SC(nr, d, h, a[2], a[3]);
    case __NR_unlinkat: if (!PATH_AT(1, a[0])) return -ENAMETOOLONG; if ((a[2] & AT_REMOVEDIR) && (r = cgroup_remove(d, h)) != -EOPNOTSUPP) return r;
        r = SC(nr, d, h, a[2]); __atomic_fetch_add(a[2] & AT_REMOVEDIR ? &moved : &gone, 1, __ATOMIC_RELAXED); return r;      // the next file can get its number
    case __NR_symlinkat: {
        char t[PATHLEN]; const char *g = (char *)a[0]; d = (int)a[1]; if (!(h = host_path(b, &d, (char *)a[2]))) return -ENAMETOOLONG;
        if (g[0] == '/' && !inside(g, S.root) && !inside(g, S.real) && strlen(g) + S.rootlen < PATHLEN) { put(put(t, S.root), g); g = t; }
        return SC(nr, g, d, h);
    }
    case __NR_linkat: case __NR_renameat: case __NR_renameat2: {
        char c[PATHLEN]; int d2 = (int)a[2]; const char *h2; if (!PATH_AT(1, a[0]) || !(h2 = host_path(c, &d2, (char *)a[3]))) return -ENAMETOOLONG;
        if (nr != __NR_linkat) { r = SC(__NR_renameat2, d, h, d2, h2, nr == __NR_renameat ? 0 : a[4]); __atomic_fetch_add(&moved, 1, __ATOMIC_RELAXED); return r; }      // what was below it is elsewhere now
        char l[40]; int follow = a[4] & AT_SYMLINK_FOLLOW;
        if ((a[4] & AT_EMPTY_PATH) && !*h) { putnum(put(l, "/proc/self/fd/"), d); h = l; d = AT_FDCWD; follow = 1; }
        return copy_file(d, h, d2, h2, follow);
    }
    case __NR_fchmodat: case __NR_fchmodat2:
        if (!PATH_AT(1, a[0])) return -ENAMETOOLONG;
        if (nr == __NR_fchmodat2 && (a[3] & AT_EMPTY_PATH) && !*h) { char l[40]; putnum(put(l, "/proc/self/fd/"), d); return SC(__NR_fchmodat, AT_FDCWD, l, a[2]); }
        if (nr == __NR_fchmodat2 && (a[3] & AT_SYMLINK_NOFOLLOW)) { struct stat st; r = SC(__NR_newfstatat, d, h, &st, AT_SYMLINK_NOFOLLOW); if (r) return r; if ((st.st_mode & S_IFMT) == S_IFLNK) return -EOPNOTSUPP; }
        return SC(__NR_fchmodat, d, h, a[2]);
    case __NR_fchownat: { struct stat st; if (!PATH_AT(1, a[0])) return -ENAMETOOLONG; r = SC(__NR_newfstatat, d, h, &st, a[4] & (AT_SYMLINK_NOFOLLOW | AT_EMPTY_PATH)); return r ? r : S.id[EUID] && (int)a[2] != -1 && a[2] != S.id[EUID] ? -EPERM : 0; }
    case __NR_fchown: { struct stat st; r = SC(__NR_fstat, d, &st); return r ? r : S.id[EUID] && (int)a[1] != -1 && a[1] != S.id[EUID] ? -EPERM : 0; }
    case __NR_utimensat: if (!a[1]) return SC(nr, a[0], 0, a[2], a[3]); if (!PATH_AT(1, a[0])) return -ENAMETOOLONG; return SC(nr, d, h, a[2], a[3]);
    case __NR_inotify_add_watch: d = AT_FDCWD; if (!(h = host_path(b, &d, (char *)a[1]))) return -ENAMETOOLONG; return SC(nr, a[0], h, a[2]);
    case __NR_truncate: case __NR_statfs: case __NR_chdir: case __NR_setxattr: case __NR_lsetxattr: case __NR_getxattr: case __NR_lgetxattr:
    case __NR_listxattr: case __NR_llistxattr: case __NR_removexattr: case __NR_lremovexattr:
        d = AT_FDCWD; if (!(h = host_path(b, &d, (char *)a[0]))) return -ENAMETOOLONG;
        if (nr == __NR_chdir && after(h, "/sys/") && SC(__NR_faccessat, d, h, 4 /* read */)) { char c[PATHLEN]; put(put(put(c, S.root), "/usr/lib/nixbox"), h); if (!SC(nr, c)) return 0; }      // hidden by Android: enter what stands in for it
        if (nr == __NR_chdir) maybe_files(d, h);
        r = SC(nr, h, a[1], a[2], a[3], a[4]); if (nr == __NR_statfs && !r) cgroup_statfs(0, h, (void *)a[1]);
        if (r == -ENOENT) { char c[PATHLEN]; if (behind(c, h)) r = SC(nr, c, a[1], a[2], a[3], a[4]); }
        return r;
    case __NR_fsopen: return plain() ? -EPERM : -ENOSYS;      // as for any user; systemd then does without. mount goes back to the old call
    case __NR_open_tree: case __NR_move_mount: case __NR_fspick: case __NR_fsconfig: case __NR_fsmount: return plain() ? SC(nr, a[0], a[1], a[2], a[3], a[4]) : -ENOSYS;
    case __NR_mount_setattr: return plain() ? SC(nr, a[0], a[1], a[2], a[3], a[4]) : ns_setattr(a[0], (char *)a[1], a[2], (u64 *)a[3]);
    case __NR_getppid: r = SC(nr); return r == init_pid() ? 1 : r;
    case __NR_fstatfs: r = SC(nr, a[0], a[1]); if (!r) cgroup_statfs(a[0], 0, (void *)a[1]); return r;
    case __NR_chroot: return !ns_root() ? -EPERM : plain() || after(S.exe, "/usr/lib/ssh/") ? 0 : ns_chroot((char *)a[0]);      // sshd shuts itself in an empty directory
    case __NR_execve: return do_exec(AT_FDCWD, (char *)a[0], (char **)a[1], (char **)a[2], 0, uc->uc_sigmask.sig[0]);
    case __NR_execveat: return do_exec(a[0], (char *)a[1], (char **)a[2], (char **)a[3], a[4], uc->uc_sigmask.sig[0]);

    case __NR_getuid: return S.id[RUID]; case __NR_geteuid: return S.id[EUID];
    case __NR_getgid: return S.id[RGID]; case __NR_getegid: return S.id[EGID];
    case __NR_getresuid: *(u32 *)a[0] = S.id[RUID]; *(u32 *)a[1] = S.id[EUID]; *(u32 *)a[2] = S.id[SUID]; return 0;
    case __NR_getresgid: *(u32 *)a[0] = S.id[RGID]; *(u32 *)a[1] = S.id[EGID]; *(u32 *)a[2] = S.id[SGID]; return 0;
    case __NR_setuid: return setids(RUID, EUID, SUID, S.id[EUID] ? -1 : a[0], a[0], S.id[EUID] ? -1 : a[0]);
    case __NR_setreuid: return setids(RUID, EUID, SUID, a[0], a[1], (int)a[0] != -1 || ((int)a[1] != -1 && a[1] != S.id[RUID]) ? ((int)a[1] != -1 ? a[1] : S.id[EUID]) : -1);
    case __NR_setresuid: return setids(RUID, EUID, SUID, a[0], a[1], a[2]);
    // the group follows the rule of the user: only root changes it freely
    case __NR_setgid: if (!ns_root() && !keepcaps && a[0] != S.id[RGID] && a[0] != S.id[SGID]) return -EPERM; S.id[EGID] = a[0]; if (!S.id[EUID]) S.id[RGID] = S.id[SGID] = a[0]; write_ids(); return 0;
    case __NR_setregid: a[2] = (int)a[0] != -1 || ((int)a[1] != -1 && a[1] != S.id[RGID]) ? ((int)a[1] != -1 ? a[1] : S.id[EGID]) : -1;   // and on
    case __NR_setresgid:
        for (int i = 0; i < 3; i++) if ((int)a[i] != -1 && !ns_root() && !keepcaps && (u32)a[i] != S.id[RGID] && (u32)a[i] != S.id[EGID] && (u32)a[i] != S.id[SGID]) return -EPERM;
        for (int i = 0; i < 3; i++) if ((int)a[i] != -1) S.id[RGID + i] = a[i]; write_ids(); return 0;
    case __NR_setfsuid: return S.id[EUID]; case __NR_setfsgid: return S.id[EGID];
    case __NR_getgroups: { u32 g[2] = { S.id[EGID], 998 }; int n = S.id[EUID] ? 2 : 1; if (a[0] == 0) return n; if (a[0] < n) return -EINVAL; memcpy((void *)a[1], g, n * 4); return n; }
    case __NR_setgroups: return !ns_root() && !keepcaps ? -EPERM : 0;
    case __NR_capget: {
        struct __user_cap_header_struct *hd = (void *)a[0]; struct __user_cap_data_struct *c = (void *)a[1]; int n = hd->version == _LINUX_CAPABILITY_VERSION_1 ? 1 : 2;
        if (hd->version != _LINUX_CAPABILITY_VERSION_1 && hd->version != _LINUX_CAPABILITY_VERSION_2 && hd->version != _LINUX_CAPABILITY_VERSION_3) { hd->version = _LINUX_CAPABILITY_VERSION_3; return c ? -EINVAL : 0; }
        if (c) for (int i = 0; i < n; i++) { c[i].effective = c[i].permitted = !ns_root() ? 0 : i ? 0x1ff : ~0u; c[i].inheritable = 0; } return 0;
    }
    case __NR_capset: { const struct __user_cap_data_struct *c = (void *)a[1]; if (c && !c->permitted) ns_dropcaps(); return 0; }
    case __NR_prctl:
        if (a[0] == PR_SET_KEEPCAPS || (a[0] == PR_SET_SECUREBITS && a[1] & 16)) keepcaps = a[1] && !S.id[EUID];
        if (a[0] == PR_SET_SECCOMP && after(S.exe, "/usr/lib/ssh/sshd-")) return 0;   // sshd goes no further without; it runs unfiltered, and only for this phone
        if (a[0] == PR_SET_SECCOMP && !plain()) return a[1] == 2 ? guest_seccomp(SECCOMP_SET_MODE_FILTER, 0, (void *)a[2]) : -EINVAL;
        if (a[0] == PR_GET_SECCOMP) return guest_filtered() ? 2 : 0;
        switch (a[0]) { case PR_SET_NO_NEW_PRIVS: case PR_SET_DUMPABLE: case PR_CAPBSET_DROP: case PR_SET_KEEPCAPS: case PR_SET_SECUREBITS: case PR_CAP_AMBIENT: return 0;
        case PR_GET_NO_NEW_PRIVS: case PR_GET_KEEPCAPS: case PR_GET_SECUREBITS: return 0; case PR_CAPBSET_READ: return a[1] <= 40 ? 1 : -EINVAL; }
        return -EINVAL;
    case __NR_seccomp: return plain() ? -EINVAL : guest_seccomp(a[0], a[1], (void *)a[2]);
    case __NR_lseek: r = SC(nr, a[0], a[1], a[2]); if (r == 0) hardware_rewound(d); return r;
    case __NR_kill: return -EPERM;                          // of -1: everything, also the app
    case __NR_mmap: return far_mmap(a);
    case __NR_uname: { struct new_utsname *u = (void *)a[0]; r = SC(nr, u); if (!r) { put(u->nodename, ns_host() ? ns_host() : "nixbox"); put(u->release, NIX_RELEASE); put(u->version, "#1 SMP PREEMPT NixBox"); put(u->domainname, "(none)"); } return r; }
    case __NR_sethostname: return ns_root() ? ns_sethost((char *)a[0], a[1]) : -EPERM; case __NR_setdomainname: return ns_root() ? 0 : -EPERM;
    case __NR_mount: return ns_mount((char *)a[0], (char *)a[1], (char *)a[2], a[3], (char *)a[4]); case __NR_umount2: return ns_umount((char *)a[0], a[1]); case __NR_pivot_root: return ns_pivot((char *)a[0], (char *)a[1]);
    case __NR_unshare: return plain() ? -EPERM : ns_unshare(a[0]); case __NR_setns: return -EPERM;
    case __NR_getdents64: return list_dir(a[0], (char *)a[1], a[2]);
    case __NR_clone:
        if (a[0] & NS_FLAGS) { if (plain()) return -EPERM; u64 x; if ((r = ns_clone(a[0], &x))) return r; uc->uc_mcontext.regs[16] = x; uc->uc_mcontext.regs[17] = uc->uc_mcontext.pc; uc->uc_mcontext.pc = (u64)clone_ns; return a[0] & ~(long)NS_FLAGS; }
        uc->uc_mcontext.regs[17] = uc->uc_mcontext.pc; uc->uc_mcontext.pc = (u64)clone_pidfd; return a[0] & ~0x1000l;
    // How many processes a user may have: all users are one for Android, and the app itself counts, so a small limit for one of them (rtkit sets 3,
    // and PulseAudio then waited for it for ever) would stop them all. It is taken without doing anything.
    // So is the one on real-time work without a pause, which programs set before they ask rtkit for a sound thread. rtkit can give none here, but the
    // phone's graphics driver makes a thread real-time while it draws: Firefox, with its limit of 50 ms, was then killed (SIGXCPU) in the middle of a page.
    case __NR_setrlimit: return 0;
    case __NR_prlimit64: return a[3] ? SC(nr, a[0], a[1], 0, a[3]) : 0;
    case __NR_waitid: {
        long p = fdinfo(a[1], "Pid:"); if (p < 0) { r = SC(__NR_fcntl, a[1], F_GETFD); return r < 0 ? r : -EINVAL; } if (!p) return -ECHILD;      // gone: "-1"
        return later(l, 1, nr, 1 /* P_PID */, p, a[2], a[3], a[4], 0);
    }
    case __NR_close_range: {
        u32 lo = a[0], hi = a[1]; if (lo > hi) return -EINVAL; if (a[2] & ~4) return -EINVAL;
        long df = SC(__NR_openat, AT_FDCWD, "/proc/self/fd", O_RDONLY | O_DIRECTORY | O_CLOEXEC); if (df < 0) return df;
        // closing while reading a directory of /proc is fine: it goes by number
        for (long n; (n = SC(__NR_getdents64, df, b, sizeof b)) > 0;) for (long o = 0; o < n;) {
            u16 len = *(u16 *)(b + o + 16); const char *s = b + o + 19; o += len; if (*s < '0' || *s > '9') continue;
            u32 f = getnum(&s); if (f == df || f < lo || f > hi) continue;
            if (a[2] & 4) SC(__NR_fcntl, f, F_SETFD, 1); else SC(__NR_close, f);
        }
        SC(__NR_close, df); return 0;
    }

    case __NR_rt_sigprocmask: {
        u64 old = uc->uc_sigmask.sig[0]; if (a[3] != 8) return -EINVAL;
        if (a[1]) { u64 s = *(u64 *)a[1]; if (a[0] == SIG_BLOCK) s |= old; else if (a[0] == SIG_UNBLOCK) s = old & ~s; else if (a[0] != SIG_SETMASK) return -EINVAL; uc->uc_sigmask.sig[0] = s & ~SIGMASK_SYS; }
        if (a[2]) *(u64 *)a[2] = old; return 0;
    }
    case __NR_rt_sigaction: {
        struct ksigaction k;
        if (a[0] == SIGSYS) { k = sys; if (a[1]) sys = *(struct ksigaction *)a[1]; if (a[2]) *(struct ksigaction *)a[2] = k; return 0; }
        if (a[1]) { k = *(struct ksigaction *)a[1]; k.mask &= ~SIGMASK_SYS; } return SC(nr, a[0], a[1] ? &k : 0, a[2], a[3]);
    }
    // these set the mask themselves
    case __NR_rt_sigsuspend: l->mask = *(u64 *)a[0] & ~SIGMASK_SYS; return later(l, 0, nr, (long)&l->mask, 8, 0, 0, 0, 0);
    case __NR_ppoll: l->mask = *(u64 *)a[3] & ~SIGMASK_SYS; return later(l, 0, nr, a[0], a[1], a[2], (long)&l->mask, 8, 0);
    case __NR_epoll_pwait: l->mask = *(u64 *)a[4] & ~SIGMASK_SYS; return later(l, 0, nr, a[0], a[1], a[2], a[3], (long)&l->mask, 8);
    case __NR_epoll_pwait2: {
        l->mask = a[4] ? *(u64 *)a[4] & ~SIGMASK_SYS : uc->uc_sigmask.sig[0]; const struct __kernel_timespec *t = (void *)a[3]; long ms = -1;
        if (t) { ms = t->tv_sec > 2000000 ? 2000000000 : t->tv_sec * 1000 + (t->tv_nsec + 999999) / 1000000; } return later(l, 0, __NR_epoll_pwait, a[0], a[1], a[2], ms, (long)&l->mask, 8);
    }
    case __NR_pselect6: {
        struct { u64 *p; u64 n; } *g = (void *)a[5]; l->mask = g->p ? *g->p & ~SIGMASK_SYS : uc->uc_sigmask.sig[0]; l->set[0] = (u64)&l->mask; l->set[1] = 8;
        return later(l, 0, nr, a[0], a[1], a[2], a[3], a[4], (long)l->set);
    }
    case __NR_accept: return later(l, 1, __NR_accept4, a[0], a[1], a[2], 0, 0, 0);     // Android allows apps only accept4
    case __NR_connect: { if ((r = ns_reach((void *)a[1], a[2]))) return r < 0 ? r : 0; int t, n = sock_addr(&l->u, (void *)a[1], a[2], &t); if (n < 0) return n; l->close = t; return later(l, 1, nr, a[0], n ? (long)&l->u : a[1], n ? n : a[2], 0, 0, 0); }
    case __NR_socket: if (a[0] == 16 && ns_net()) return ns_netlink(a[1]); return a[0] == 16 && a[2] == 9 ? -EPROTONOSUPPORT : SC(nr, a[0], a[1], a[2]);   // audit: say there is none, "forbidden" stops PAM
    case __NR_ioctl: {                                      // Android refuses the newer way to ask for terminal settings
        if ((a[1] & 0xff00) == 0x5600) return camera_ioctl(a[0], a[1], (void *)a[2], uc->uc_sigmask.sig[0]);
        r = SC(nr, a[0], a[1], a[2]); if ((u32)a[1] == 0x8933) { if (r && ns_net() && streq((char *)a[2], "lo")) { *(int *)(a[2] + 16) = 1; r = 0; } return r; } if (r != -EACCES) return r; if (a[1] == 0x5401) return -ENOTTY;
        u32 *g = (void *)a[2], t[9]; static const int set[] = { 0x5402, 0x5403, 0x5404 };
        if ((u32)a[1] == 0x802c542a) { r = SC(nr, a[0], 0x5401, t); if (r) return r == -EACCES ? -ENOTTY : r; memcpy(g, t, 36); g[9] = g[10] = 38400; return 0; }
        r = SC(nr, a[0], set[(u32)a[1] - 0x402c542b], g); return r == -EACCES ? -ENOTTY : r;
    }
    case __NR_bind: {
        if ((r = ns_reach((void *)a[1], a[2]))) return r < 0 ? -EADDRNOTAVAIL : 0;
        struct sockaddr_un u; int t; int n = sock_addr(&u, (void *)a[1], a[2], &t); if (n < 0) return n;
        r = n ? SC(nr, a[0], &u, n) : low_port(a[0], (void *)a[1], a[2], SC(nr, a[0], a[1], a[2])); if (t >= 0) SC(__NR_close, t); return r;
    }
    case __NR_listen: r = SC(nr, a[0], a[1]); if (!r) note_listener(a[0]); return r;
    case __NR_sendto: { if ((r = ns_reach((void *)a[4], a[5]))) return r < 0 ? r : ns_answer(a[0], (void *)a[1], a[2]); struct sockaddr_un u; int t; int n = sock_addr(&u, (void *)a[4], a[5], &t); if (n < 0) return n; r = n ? SC(nr, a[0], a[1], a[2], a[3], &u, n) : SC(nr, a[0], a[1], a[2], a[3], a[4], a[5]); if (t >= 0) SC(__NR_close, t); return r; }
    case __NR_sendmsg: {
        l->m = *(struct msghdr_ *)a[1]; int t = -1; if ((r = ns_reach(l->m.name, l->m.namelen))) return r < 0 ? r : l->m.iovlen ? ns_answer(a[0], l->m.iov[0].iov_base, l->m.iov[0].iov_len) : -EINVAL;
        if (l->m.name) { int n = sock_addr(&l->u, l->m.name, l->m.namelen, &t); if (n < 0) return n; if (n) { l->m.name = &l->u; l->m.namelen = n; } }
        if (l->m.control && l->m.controllen >= 16 && l->m.controllen <= sizeof l->c) {   // credentials have to be the real ones
            memcpy(l->c, l->m.control, l->m.controllen); int hit = 0;
            for (u64 o = 0; o + 16 <= l->m.controllen;) { struct cmsg_ *g = (void *)(l->c + o); if (g->len < 16) break; if (g->level == SOL_SOCKET_ && g->type == 2) { struct ucred_ *q = (void *)(g + 1); q->uid = q->gid = S.appuid; if (q->pid == 1) q->pid = SC(__NR_getpid); hit = 1; } o += (g->len + 7) & ~7ul; }
            if (hit) l->m.control = l->c;
        }
        l->close = t; return later(l, 1, nr, a[0], (long)&l->m, a[2], 0, 0, 0);
    }
    case __NR_getsockname: case __NR_getpeername: {
        struct { u16 f; char p[126]; } u; int cap = *(int *)a[2], n = sizeof u - 1; r = SC(nr, a[0], &u, &n); if (r) return r;
        if (u.f == AF_UNIX && n > 3 && u.p[0]) { char t[PATHLEN]; memcpy(t, u.p, n - 3); n = ns_out(t, strip_root(t, n - 3)); if (n > 122) n = 122; memcpy(u.p, t, n); u.p[n] = 0; n += 3; } else if (u.f == AF_UNIX && n > 3 && (r = own_name(u.p, n - 2))) n = r + 2;
        *(int *)a[2] = n; memcpy((void *)a[1], &u, n < cap ? n : cap); return 0;
    }
    case __NR_getsockopt:
        r = SC(nr, a[0], a[1], a[2], a[3], a[4]);
        if (!r && a[1] == SOL_SOCKET_ && a[2] == SO_PEERCRED_ && *(int *)a[4] >= 12) { struct ucred_ *c = (void *)a[3]; if (c->uid == S.appuid) c->uid = c->gid = peer_uid(c->pid); }
        return r;
    case __NR_shmget: case __NR_shmat: case __NR_shmdt: case __NR_shmctl: return sysv(nr, a);
    }
    if (S.debug) logline("no such call", 0, nr);
    return -ENOSYS;
}

// ---- The signal ----

#define SLOTS 128
#define SLOT 65536
static char stacks[SLOTS][SLOT] __attribute__((aligned(4096), section(".bss")));
static u32 used[SLOTS];
struct sysinfo_sig { int no, err, code, pad; void *addr; int nr; u32 arch; };

__attribute__((used)) static void serve(struct ucontext *uc, struct sysinfo_sig *si, struct later *l) {
    __u64 *x = uc->uc_mcontext.regs; long a[6]; for (int i = 0; i < 6; i++) a[i] = x[i];
    l->nr = -1; l->close = -1; u32 v = guest_verdict(si->nr, a, uc->uc_mcontext.pc), kind = v & SECCOMP_RET_ACTION_FULL;
    if (kind == SECCOMP_RET_TRAP) { si->err = v & SECCOMP_RET_DATA; l->nr = -2; return; }
    if (kind == SECCOMP_RET_ERRNO) { u32 e = v & SECCOMP_RET_DATA; x[0] = -(long)(e > 4095 ? 4095 : e); return; }
    if (kind != SECCOMP_RET_ALLOW && kind != SECCOMP_RET_LOG) { x[0] = -ENOSYS; return; }
    if (ns_init()) { long r; if (ns_count(si->nr, a, &r)) { x[0] = r; return; } }
    if (S.id[UNS]) ns_ids(); if (ns_mounts()) { char b[PATHLEN], c[PATHLEN]; long r = ns_args(si->nr, a, b, c); x[0] = r ? r : call(uc, si->nr, a, l); return; }
    x[0] = call(uc, si->nr, a, l);
}
__attribute__((used)) static u64 finish(struct ucontext *uc, struct later *l, struct sysinfo_sig *si) {      // the program's own handler, when its filter wants that
    if (l->nr == -2) {
        u64 m = (uc->uc_sigmask.sig[0] | sys.mask) & ~SIGMASK_SYS; if (sys.handler == 1) return 0;
        if (!sys.handler) { struct ksigaction k = { 0 }; SC(__NR_rt_sigaction, SIGSYS, &k, 0, 8); SC(__NR_rt_sigprocmask, SIG_SETMASK, &m, 0, 8); SC(__NR_tgkill, SC(__NR_getpid), SC(__NR_gettid), SIGSYS); return 0; }
        SC(__NR_rt_sigprocmask, SIG_SETMASK, &m, 0, 8); return sys.handler;
    }
    if (l->nr < 0) return 0; u64 all = ~0ul;
    if (l->open) SC(__NR_rt_sigprocmask, SIG_SETMASK, &uc->uc_sigmask, 0, 8);
    long r = SC(l->nr, l->a[0], l->a[1], l->a[2], l->a[3], l->a[4], l->a[5]);
    if (l->open) SC(__NR_rt_sigprocmask, SIG_SETMASK, &all, 0, 8);
    if (l->close >= 0) SC(__NR_close, l->close); uc->uc_mcontext.regs[0] = r; return 0;
}
__attribute__((used)) long take(struct sysinfo_sig *si) {
    u32 h = ((u64)si >> 12) * 2654435761u >> 25;
    for (int i = 0; i < SLOTS; i++) { u32 k = (h + i) % SLOTS; if (!__atomic_load_n(&used[k], __ATOMIC_RELAXED) && !__atomic_exchange_n(&used[k], 1, __ATOMIC_ACQUIRE)) return (long)stacks[k] + SLOT; }
    return 0;
}
__attribute__((used)) void give(u64 top) { __atomic_store_n(&used[(top - SLOT - (u64)stacks) / SLOT], 0, __ATOMIC_RELEASE); }
static u32 *my_slot(void) { u64 a = (u64)__builtin_frame_address(0) - (u64)stacks; return a < sizeof stacks ? &used[a / SLOT] : 0; }
void on_sys(int, void *, void *);
#define TEXT_(x) #x
#define TEXT(x) TEXT_(x)
asm("on_sys: ldr w9, [x1, #8]\n cmp w9, #1\n b.ne 9f\n"           // only SYS_SECCOMP
    " stp x29, x30, [sp, #-48]!\n stp x19, x20, [sp, #16]\n stp x21, x22, [sp, #32]\n mov x29, sp\n mov x19, x1\n mov x20, x2\n sub sp, sp, #" TEXT(LATER) "\n mov x22, sp\n"
    " mov x0, x1\n bl take\n mov x21, x0\n cbz x0, 1f\n mov sp, x0\n"
    "1: mov x0, x20\n mov x1, x19\n mov x2, x22\n bl serve\n mov sp, x22\n cbz x21, 2f\n mov x0, x21\n bl give\n"
    "2: mov x0, x20\n mov x1, x22\n mov x2, x19\n bl finish\n mov x9, x0\n mov x1, x19\n mov x2, x20\n mov x0, #31\n mov sp, x29\n ldp x21, x22, [sp, #32]\n ldp x19, x20, [sp, #16]\n ldp x29, x30, [sp], #48\n cbz x9, 9f\n br x9\n9: ret\n"
    "on_ret: mov x8, #139\n svc #0\n");
void on_ret(void);
void install_handler(void) {
    struct ksigaction k = { (u64)on_sys, 0x08000000 | 0x04000000 | 4, (u64)on_ret, ~0ul };   // ONSTACK, RESTORER, SIGINFO
    long r = SC(__NR_rt_sigaction, SIGSYS, &k, 0, 8); if (r) die("sigaction", r);
    u64 m = SIGMASK_SYS; SC(__NR_rt_sigprocmask, SIG_UNBLOCK, &m, 0, 8);
}

static const u16 always[] = {
    __NR_accept, __NR_fsopen, __NR_open_tree, __NR_move_mount, __NR_mount_setattr,
    __NR_openat, __NR_openat2, __NR_newfstatat, __NR_fstat, __NR_statx, __NR_faccessat, __NR_faccessat2, __NR_readlinkat, __NR_getcwd, __NR_mkdirat, __NR_mknodat,
    __NR_unlinkat, __NR_symlinkat, __NR_linkat, __NR_renameat, __NR_renameat2, __NR_fchmodat, __NR_fchmodat2, __NR_fchownat, __NR_fchown, __NR_utimensat, __NR_inotify_add_watch,
    __NR_truncate, __NR_statfs, __NR_fstatfs, __NR_getppid, __NR_chdir, __NR_setxattr, __NR_lsetxattr, __NR_getxattr, __NR_lgetxattr, __NR_listxattr, __NR_llistxattr, __NR_removexattr, __NR_lremovexattr,
    __NR_chroot, __NR_execve, __NR_execveat, __NR_getuid, __NR_geteuid, __NR_getgid, __NR_getegid, __NR_getresuid, __NR_getresgid, __NR_setuid, __NR_setreuid, __NR_setresuid,
    __NR_setgid, __NR_setregid, __NR_setresgid, __NR_setfsuid, __NR_setfsgid, __NR_getgroups, __NR_setgroups, __NR_capget, __NR_capset, __NR_seccomp, __NR_uname, __NR_sethostname, __NR_setdomainname,
    __NR_mount, __NR_umount2, __NR_pivot_root, __NR_unshare, __NR_setns, __NR_rt_sigaction, __NR_rt_sigsuspend, __NR_bind, __NR_listen, __NR_connect, __NR_sendmsg, __NR_getsockname, __NR_getpeername,
    __NR_shmget, __NR_shmat, __NR_shmdt, __NR_shmctl, __NR_epoll_pwait2, __NR_getdents64,
};
// calls that are only special when an argument is not zero, or has one value
static const struct { u16 nr; u8 arg; } nonzero[] = { { __NR_ppoll, 3 }, { __NR_pselect6, 5 }, { __NR_epoll_pwait, 4 }, { __NR_sendto, 4 } };
static const u8 prctls[] = { PR_SET_SECCOMP, PR_SET_NO_NEW_PRIVS, PR_SET_DUMPABLE, PR_CAPBSET_DROP, PR_CAPBSET_READ, PR_SET_KEEPCAPS, PR_SET_SECUREBITS, PR_CAP_AMBIENT, PR_GET_NO_NEW_PRIVS, PR_GET_SECCOMP, PR_GET_KEEPCAPS, PR_GET_SECUREBITS };
void install_filter(void) {
    struct sock_filter f[320]; int n = 0;
#define ST(c, k_) (f[n++] = (struct sock_filter){ (c), 0, 0, (u32)(k_) })
#define JP(c, k_, t, e) (f[n++] = (struct sock_filter){ BPF_JMP | (c) | BPF_K, (t), (e), (u32)(k_) })
#define LD(off) ST(BPF_LD | BPF_W | BPF_ABS, off)
#define ARG(i) (16 + 8 * (i))
    LD(0);
    // These trap wherever they come from, so the core itself must not make them: a new limit, a wait for a pidfd, a start with one.
    // Before 5.9 the kernel has no close_range, and Android lets the call through to it on some phones: systemd starts no service then
    struct new_utsname u; int ver = 999; if (!SC(__NR_uname, &u)) { const char *v = u.release; int a = getnum(&v); if (*v == '.') v++; ver = a * 100 + getnum(&v); }
    JP(BPF_JEQ, __NR_prlimit64, 0, 7); LD(ARG(1)); JP(BPF_JEQ, 6 /* RLIMIT_NPROC */, 1, 0); JP(BPF_JEQ, 15 /* RLIMIT_RTTIME */, 0, 3); LD(ARG(2)); JP(BPF_JEQ, 0, 1, 0); ST(BPF_RET | BPF_K, SECCOMP_RET_TRAP); ST(BPF_RET | BPF_K, SECCOMP_RET_ALLOW);
    JP(BPF_JEQ, __NR_setrlimit, 0, 5); LD(ARG(0)); JP(BPF_JEQ, 6, 1, 0); JP(BPF_JEQ, 15, 0, 1); ST(BPF_RET | BPF_K, SECCOMP_RET_TRAP); ST(BPF_RET | BPF_K, SECCOMP_RET_ALLOW);
    if (ver < 509) { JP(BPF_JEQ, __NR_close_range, 0, 1); ST(BPF_RET | BPF_K, SECCOMP_RET_TRAP); }
    if (ver < 504) {
        JP(BPF_JEQ, __NR_waitid, 0, 4); LD(ARG(0)); JP(BPF_JEQ, 3 /* P_PIDFD */, 0, 1); ST(BPF_RET | BPF_K, SECCOMP_RET_TRAP); ST(BPF_RET | BPF_K, SECCOMP_RET_ALLOW);
    }
    JP(BPF_JEQ, __NR_clone, 0, 4); LD(ARG(0)); JP(BPF_JSET, NS_FLAGS | (ver < 504 ? 0x1000 /* CLONE_PIDFD */ : 0), 0, 1); ST(BPF_RET | BPF_K, SECCOMP_RET_TRAP); ST(BPF_RET | BPF_K, SECCOMP_RET_ALLOW);
    int c = sizeof always / sizeof *always, first = n; for (int i = 0; i < c; i++) JP(BPF_JEQ, always[i], 0, 0);
    for (unsigned i = 0; i < sizeof nonzero / sizeof *nonzero; i++) { JP(BPF_JEQ, nonzero[i].nr, 0, 5); LD(ARG(nonzero[i].arg)); JP(BPF_JEQ, 0, 0, 2); LD(ARG(nonzero[i].arg) + 4); JP(BPF_JEQ, 0, 0, 0); f[n - 1].jt = 1; ST(BPF_JMP | BPF_JA, 0); f[n - 1].jf = 1; }
    JP(BPF_JEQ, __NR_getsockopt, 0, 2); LD(ARG(2)); JP(BPF_JEQ, SO_PEERCRED_, 0, 0); f[n - 1].jt = 2;
    JP(BPF_JEQ, __NR_socket, 0, 2); LD(ARG(0)); JP(BPF_JEQ, 16 /* netlink */, 0, 0); f[n - 1].jt = 2;
    JP(BPF_JEQ, __NR_kill, 0, 2); LD(ARG(0)); JP(BPF_JEQ, -1, 0, 0); f[n - 1].jt = 2;
    static const u32 ttys[] = { 0x8933 /* the number of a network device */, 0x5401, 0x802c542a, 0x402c542b, 0x402c542c, 0x402c542d }; int io = n, tc = 6;
    JP(BPF_JEQ, __NR_ioctl, 0, tc + 3); LD(ARG(1)); for (int i = 0; i < tc; i++) JP(BPF_JEQ, ttys[i], 0, 0);
    ST(BPF_ALU | BPF_AND | BPF_K, 0xff00); JP(BPF_JEQ, 0x5600 /* 'V': cameras */, 0, 0);
    int seek = n; JP(BPF_JEQ, __NR_lseek, 0, 4); LD(ARG(2)); JP(BPF_JEQ, 0, 0, 0); LD(ARG(1)); JP(BPF_JEQ, 0, 0, 0);     // to the start
    int far = n; JP(BPF_JEQ, __NR_mmap, 0, 2); LD(ARG(0) + 4); JP(BPF_JGE, 1 << 7, 0, 0);      // an address past 512 GB
    // It can take our signal handler away; glibc goes back to clone. The kernel says so itself: every start of a thread or a program asks.
    JP(BPF_JEQ, __NR_clone3, 0, 1); ST(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | ENOSYS);
    // Asking for the signal mask, or unblocking, cannot block our signal
    int mask = n; JP(BPF_JEQ, __NR_rt_sigprocmask, 0, 6); LD(ARG(0)); JP(BPF_JEQ, SIG_UNBLOCK, 0, 0); LD(ARG(1)); JP(BPF_JEQ, 0, 0, 0); LD(ARG(1) + 4); JP(BPF_JEQ, 0, 0, 0);
    JP(BPF_JEQ, __NR_prctl, 1, 0); ST(BPF_RET | BPF_K, SECCOMP_RET_ALLOW); LD(ARG(0));
    int pfirst = n, pc = sizeof prctls; for (int i = 0; i < pc; i++) JP(BPF_JEQ, prctls[i], 0, 0);
    int allow = n; ST(BPF_RET | BPF_K, SECCOMP_RET_ALLOW);
    int check = n; LD(12); JP(BPF_JEQ, (u64)text_start >> 32, 0, 3); LD(8); JP(BPF_JGE, (u64)text_start, 0, 1); JP(BPF_JGE, (u64)text_end, 0, 1);
    ST(BPF_RET | BPF_K, SECCOMP_RET_TRAP); ST(BPF_RET | BPF_K, SECCOMP_RET_ALLOW);
    // fill in the far jumps
    for (int i = 0; i < c; i++) f[first + i].jt = check - (first + i) - 1;
    for (int i = 0; i < pc; i++) f[pfirst + i].jt = check - (pfirst + i) - 1;
    for (int i = first + c; i < pfirst; i++) {
        struct sock_filter *q = &f[i];
        if (q->code == (BPF_JMP | BPF_JA)) q->k = check - i - 1;
    }
    // the blocks of nonzero, getsockopt and kill, by position
    int at = first + c;
    for (unsigned i = 0; i < sizeof nonzero / sizeof *nonzero; i++, at += 6) {
        f[at].jt = 0; f[at].jf = 5;
        f[at + 2].jt = 0; f[at + 2].jf = 2;                     // low half not zero: trap
        f[at + 4].jt = allow - (at + 4) - 1; f[at + 4].jf = 0;  // both zero: allow
    }
    for (int i = 0; i < 2; i++, at += 3) { f[at].jt = 0; f[at].jf = 2; f[at + 2].jt = check - (at + 2) - 1; f[at + 2].jf = allow - (at + 2) - 1; }
    for (int i = 0; i < tc; i++) { int k = io + 2 + i; f[k].jt = check - k - 1; }
    { int k = io + 3 + tc; f[k].jt = check - k - 1; f[k].jf = allow - k - 1; } if (check - first > 255) die("filter too long", check);
    f[seek + 2].jf = allow - (seek + 2) - 1; f[seek + 4].jt = check - (seek + 4) - 1; f[seek + 4].jf = allow - (seek + 4) - 1;
    f[far + 2].jt = check - (far + 2) - 1; f[far + 2].jf = allow - (far + 2) - 1;
    f[mask + 2].jt = allow - (mask + 2) - 1; f[mask + 4].jf = check - (mask + 4) - 1; f[mask + 6].jt = allow - (mask + 6) - 1; f[mask + 6].jf = check - (mask + 6) - 1;
    struct sock_fprog prog = { n, f };
    long r = SC(__NR_prctl, PR_SET_NO_NEW_PRIVS, 1, 0, 0, 0); if (r) die("no_new_privs", r);
    r = SC(__NR_seccomp, SECCOMP_SET_MODE_FILTER, 0, &prog); if (r) die("seccomp", r);
}
