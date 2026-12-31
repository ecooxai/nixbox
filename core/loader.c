// Starts a guest program in this process: maps its ELF file and the dynamic linker it names, gives it the
// stack the kernel would have, and jumps in. Every program of the guest starts this way: exec runs this
// loader again, with the environment entry NIXBOX= carrying the state over.
#include "nixbox.h"
#include <asm/auxvec.h>
struct state S;

void *memcpy(void *d, const void *s, size_t n) { char *a = d; const char *b = s; while (n >= 8) { u64 v; __builtin_memcpy_inline(&v, b, 8); __builtin_memcpy_inline(a, &v, 8); a += 8; b += 8; n -= 8; } while (n--) *a++ = *b++; return d; }
void *memmove(void *d, const void *s, size_t n) { char *a = d; const char *b = s; if (a <= b) while (n--) *a++ = *b++; else while (n--) a[n] = b[n]; return d; }
void *memset(void *d, int c, size_t n) { volatile char *a = d; while (n--) *a++ = c; return d; }
int memcmp(const void *x, const void *y, size_t n) { const u8 *a = x, *b = y; for (; n--; a++, b++) if (*a != *b) return *a - *b; return 0; }
size_t strlen(const char *s) { const char *p = s; while (*p) p++; return p - s; }

void logline(const char *a, const char *b, long v) {
    char m[600], *p = put(m, "nixbox: "); p = put(p, a);
    if (b) { *p++ = ' '; for (int i = 0; b[i] && i < 400; i++) *p++ = b[i]; *p++ = ' '; }
    if (v < 0) { *p++ = '-'; v = -v; } p = putnum(p, v); *p++ = '\n';
    SC(__NR_write, 2, m, p - m);
}
void die(const char *what, long err) { logline(what, 0, err); SC(__NR_exit_group, 127); __builtin_unreachable(); }

#define PG 4096ul
#define DOWN(x) ((x) & ~(PG - 1))
#define UP(x) DOWN((x) + PG - 1)
struct image { u64 base, entry, phdr; int phnum; char interp[256]; };

static void map_elf(const char *host, struct image *im) {
    long fd = SC(__NR_openat, AT_FDCWD, host, O_RDONLY | O_CLOEXEC);
    if (fd < 0) { logline("cannot open", host, fd); die("exec", fd); }
    char top[2048] __attribute__((aligned(16))); struct elf64_hdr h; struct elf64_phdr ph[64];      // one read has all of it for nearly every program
    long got = SC(__NR_pread64, fd, top, sizeof top, 0); if (got < (long)sizeof h) die("bad ELF header", 0);
    memcpy(&h, top, sizeof h); if (h.e_phnum > 64) die("bad ELF header", 0);
#define PART(to, len, off) if ((u64)(off) <= got && (u64)(len) <= got - (u64)(off)) memcpy(to, top + (off), len); else SC(__NR_pread64, fd, to, len, off)
    PART(ph, h.e_phnum * sizeof *ph, h.e_phoff);
    u64 lo = ~0ul, hi = 0, align = PG; im->interp[0] = 0;
    for (int i = 0; i < h.e_phnum; i++) {
        if (ph[i].p_type == PT_INTERP && ph[i].p_filesz < sizeof im->interp) {
            PART(im->interp, ph[i].p_filesz, ph[i].p_offset); im->interp[ph[i].p_filesz] = 0;
        }
        if (ph[i].p_type != PT_LOAD) continue;
        if (DOWN(ph[i].p_vaddr) < lo) lo = DOWN(ph[i].p_vaddr);
        if (UP(ph[i].p_vaddr + ph[i].p_memsz) > hi) hi = UP(ph[i].p_vaddr + ph[i].p_memsz);
        if (ph[i].p_align > align) align = ph[i].p_align;
    }
    u64 bias = 0;
    if (h.e_type == ET_DYN) {
        u64 more = align > PG ? align : 0; long r = SC(__NR_mmap, 0, hi - lo + more, PROT_NONE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
        if (r < 0 && r > -4096) die("no address space", r);
        u64 at = (r + align - 1) & ~(align - 1);
        if (at > (u64)r) SC(__NR_munmap, r, at - r);
        if (r + more > at) SC(__NR_munmap, at + (hi - lo), r + more - at);
        bias = at - lo;
    }
    im->phdr = 0;
    for (int i = 0; i < h.e_phnum; i++) {
        if (ph[i].p_type != PT_LOAD) continue;
        u64 v = bias + ph[i].p_vaddr, off = ph[i].p_vaddr & (PG - 1);
        int prot = (ph[i].p_flags & PF_R ? PROT_READ : 0) | (ph[i].p_flags & PF_W ? PROT_WRITE : 0) | (ph[i].p_flags & PF_X ? PROT_EXEC : 0);
        u64 fend = v + ph[i].p_filesz, mend = v + ph[i].p_memsz;
        if (ph[i].p_filesz) {
            long r = SC(__NR_mmap, v - off, ph[i].p_filesz + off, prot, MAP_PRIVATE | MAP_FIXED, fd, ph[i].p_offset - off);
            if (r < 0 && r > -4096) die("cannot map program", r);
        }
        if (mend > fend) {
            u64 z = ph[i].p_filesz ? UP(fend) : DOWN(v);
            if (UP(mend) > z) SC(__NR_mmap, z, UP(mend) - z, prot, MAP_PRIVATE | MAP_FIXED | MAP_ANONYMOUS, -1, 0);
            if (ph[i].p_filesz && (prot & PROT_WRITE)) memset((void *)fend, 0, (z < mend ? z : UP(mend)) - fend);
        }
        if (h.e_phoff >= ph[i].p_offset && h.e_phoff < ph[i].p_offset + ph[i].p_filesz) im->phdr = v + h.e_phoff - ph[i].p_offset;
    }
    SC(__NR_close, fd);
    im->base = bias; im->entry = bias + h.e_entry; im->phnum = h.e_phnum;
}

// NIXBOX=<9 digits>:x8:<appuid>:<filtered>:<debug>:<signal mask, high and low half>:<descriptor of its filters, or 0>:<root>\n<guest exe>\n<host exe>\n<real root>
void write_ids(void) {
    char *p = S.envids; if (!p) return;
    for (int i = 0; i < IDS; i++) { u32 v = S.id[i]; for (int k = 9; k--;) { p[k] = '0' + v % 10; v /= 10; } p += 10; }
}
static void find_real_root(void) {
    long fd = SC(__NR_openat, AT_FDCWD, S.root, O_PATH | O_DIRECTORY | O_CLOEXEC); if (fd < 0) die("no root file system", fd);
    char l[40]; putnum(put(l, "/proc/self/fd/"), fd);
    long n = SC(__NR_readlinkat, AT_FDCWD, l, S.real, sizeof S.real - 1);
    SC(__NR_close, fd); if (n <= 0) die("root", n);
    S.real[n] = 0; S.reallen = n;
}

__attribute__((noreturn)) void start(u64 *sp) {
    int argc = *sp; char **argv = (char **)(sp + 1), **envp = argv + argc + 1, **e = envp, *mine = 0;
    int envc = 0; for (; *e; e++) { if (after(*e, "NIXBOX=") && !mine) mine = *e; envc++; }
    struct { u64 k, v; } *aux = (void *)(e + 1);
    if (!mine) {
        // nixbox ROOT UID DIR PROGRAM [ARGUMENTS]: from Android
        long n = SC(__NR_readlinkat, AT_FDCWD, "/proc/self/exe", S.loader, sizeof S.loader - 1); if (n > 0) S.loader[n] = 0;
        S.appuid = SC(__NR_getuid);
        // Java starts programs with every signal blocked and some ignored; Linux begins with none
        u64 none = 0; SC(__NR_rt_sigprocmask, 2 /* set */, &none, 0, 8);
        for (int i = 1; i < 32; i++) { u64 k[4] = { 0 }; if (i != 9 && i != 19) SC(__NR_rt_sigaction, i, k, 0, 8); }
        if (argc < 5) die("usage: nixbox ROOT UID DIR PROGRAM [ARG...]", argc);
        S.rootlen = put(S.root, argv[1]) - S.root;
        const char *u = argv[2]; u32 id = getnum(&u); for (int i = 0; i < IDS; i++) S.id[i] = id; S.id[CG] = S.id[UNS] = 0;
        for (char **x = envp; *x; x++) if (after(*x, "NIXBOX_DEBUG=")) S.debug = 1;
        find_real_root();
        char b[PATHLEN]; int d = AT_FDCWD; long r = SC(__NR_chdir, host_path(b, &d, argv[3])); if (r) die("cannot enter directory", r);
        S.exe[0] = 1;                 // says that no filter is there yet
        r = do_exec(AT_FDCWD, argv[4], argv + 4, envp, 0, 0);
        logline("cannot start", argv[4], r); die("exec", r);
    }
    const char *p = mine + 7; S.envids = (char *)p;
    for (int i = 0; i < IDS; i++) { S.id[i] = getnum(&p); p++; }
    S.appuid = getnum(&p); p++; int filtered = getnum(&p); p++; S.debug = getnum(&p); p++; u64 mask = getnum(&p) << 32; p++; mask |= getnum(&p); p++; int bag = getnum(&p) - 1; p++;
    char host[PATHLEN]; char *d = S.root; while (*p != '\n') *d++ = *p++; *d = 0; S.rootlen = d - S.root; p++;
    d = S.exe; while (*p != '\n') *d++ = *p++; *d = 0; p++; d = host; while (*p != '\n') *d++ = *p++; *d = 0; p++;
    S.reallen = put(S.real, p) - S.real;
    for (int i = 0; aux[i].k; i++) if (aux[i].k == AT_EXECFN) put(S.loader, (char *)aux[i].v);     // the path that do_exec gave
    install_handler();
    if (!filtered) install_filter(); guest_unpack(bag);

    struct image prog, ld; map_elf(host, &prog); u64 entry = prog.entry; ld.base = 0;
    if (prog.interp[0]) { char b[PATHLEN]; int dfd = AT_FDCWD; char c[PATHLEN]; map_elf(host_path(b, &dfd, ns_mounts() && ns_path(c, AT_FDCWD, prog.interp, 1) >= 0 ? c : prog.interp), &ld); entry = ld.entry; }
    const char *name = S.exe; for (const char *q = S.exe; *q; q++) if (*q == '/') name = q + 1;
    SC(__NR_prctl, PR_SET_NAME, name);

    int auxc = 0; while (aux[auxc].k) auxc++; auxc++;
    u64 words = 1 + argc + 1 + envc + (auxc + 2) * 2;
    u64 *ns = (u64 *)(((u64)sp - words * 8) & ~15ul), *w = ns;
    *w++ = argc; for (int i = 0; i < argc; i++) *w++ = (u64)argv[i]; *w++ = 0;
    for (char **x = envp; *x; x++) if (*x != mine) *w++ = (u64)*x; *w++ = 0;
    int secure = S.id[RUID] != S.id[EUID] || S.id[RGID] != S.id[EGID];
    for (int i = 0; i < auxc; i++) {
        u64 k = aux[i].k, v = aux[i].v;
        switch (k) {
        case AT_PHDR: v = prog.phdr; break;
        case AT_PHNUM: v = prog.phnum; break;
        case AT_ENTRY: v = prog.entry; break;
        case AT_BASE: v = ld.base; break;
        case AT_EXECFN: v = (u64)S.exe; break;
        case AT_UID: v = S.id[RUID]; break; case AT_EUID: v = S.id[EUID]; break;
        case AT_GID: v = S.id[RGID]; break; case AT_EGID: v = S.id[EGID]; break;
        case AT_SECURE: v = secure; break;
        case AT_MINSIGSTKSZ: if (v < 16384) v = 16384; break;
        }
        *w++ = k; *w++ = v;
    }
    mask &= ~(1ul << 30); SC(__NR_rt_sigprocmask, 2, &mask, 0, 8);
    asm volatile("mov sp, %0\n mov x0, xzr\n mov x1, xzr\n mov x2, xzr\n mov x29, xzr\n mov x30, xzr\n br %1" : : "r"(ns), "r"(entry) : "x0", "x1", "x2", "x30", "memory");
    __builtin_unreachable();
}
asm(".globl _start\n_start: mov x29, xzr\n mov x30, xzr\n mov x0, sp\n and sp, x0, #~15\n b start\n");
