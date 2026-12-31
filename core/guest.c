// Seccomp filters of the guest's programs (the sandboxes of Firefox and Chromium are made of them). The kernel gets each filter with a few lines
// before it, which let the core's own calls pass: they are made for a call that was judged before. When the kernel then raises SIGSYS, nobody
// knows whose filter it was, so the core keeps the programs and judges the call again itself.
// This is weaker than on a computer: code that has taken over a program can jump to the core's own system calls, if it knows of them.
#include "nixbox.h"
#define MAXF 200
#define POOL 1000000
#define MAGIC 0x4e69784f
extern char text_start[], text_end[];
static struct filters { u32 n, words; struct { u32 at, len, before; } f[MAXF]; struct sock_filter code[POOL / 8]; } *G;

static int ready(void) {
    if (G) return 1; long p = SC(__NR_mmap, 0, sizeof *G, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS | MAP_NORESERVE, -1, 0);
    if (p < 0 && p > -4096) return 0; struct filters *none = 0; if (!__atomic_compare_exchange_n(&G, &none, (struct filters *)p, 0, __ATOMIC_ACQ_REL, __ATOMIC_ACQUIRE)) SC(__NR_munmap, p, sizeof *G); return 1;
}
// The newest filter of this thread, counted from 1; threads differ. Each filter answers this question, and the kernel takes the newest one's word
static u32 newest(void) { long r = SC(__NR_getpid, 0, 0, 0, 0, 0, MAGIC); return r < 0 ? -r : 0; }
int guest_filtered(void) { return G && G->n && newest(); }

static u32 judge(const struct sock_filter *f, u32 len, const u32 *d /* 16 words */) {
    u32 a = 0, x = 0, m[16] = { 0 };
    for (u32 i = 0; i < len; i++) {
        u32 k = f[i].k, v;
        switch (f[i].code) {
        case BPF_LD | BPF_W | BPF_ABS: a = k < 64 ? d[k / 4] : 0; break; case BPF_LD | BPF_IMM: a = k; break; case BPF_LDX | BPF_IMM: x = k; break;
        case BPF_LD | BPF_W | BPF_LEN: a = 64; break; case BPF_LDX | BPF_W | BPF_LEN: x = 64; break;
        case BPF_LD | BPF_MEM: a = m[k & 15]; break; case BPF_LDX | BPF_MEM: x = m[k & 15]; break; case BPF_ST: m[k & 15] = a; break; case BPF_STX: m[k & 15] = x; break;
        case BPF_MISC | BPF_TAX: x = a; break; case BPF_MISC | BPF_TXA: a = x; break; case BPF_ALU | BPF_NEG: a = -a; break;
        case BPF_RET | BPF_K: return k; case BPF_RET | BPF_A: return a; case BPF_JMP | BPF_JA: i += k; break;
        default: v = f[i].code & BPF_X ? x : k;
            if (BPF_CLASS(f[i].code) == BPF_ALU) switch (BPF_OP(f[i].code)) {
                case BPF_ADD: a += v; break; case BPF_SUB: a -= v; break; case BPF_MUL: a *= v; break; case BPF_DIV: a = v ? a / v : 0; break; case BPF_AND: a &= v; break;
                case BPF_OR: a |= v; break; case BPF_XOR: a ^= v; break; case BPF_LSH: a = v < 32 ? a << v : 0; break; case BPF_RSH: a = v < 32 ? a >> v : 0; break; default: return SECCOMP_RET_KILL_PROCESS; }
            else if (BPF_CLASS(f[i].code) == BPF_JMP) { int y; switch (BPF_OP(f[i].code)) { case BPF_JEQ: y = a == v; break; case BPF_JGT: y = a > v; break; case BPF_JGE: y = a >= v; break; case BPF_JSET: y = !!(a & v); break; default: return SECCOMP_RET_KILL_PROCESS; } i += y ? f[i].jt : f[i].jf; }
            else return SECCOMP_RET_KILL_PROCESS;
        }
    }
    return SECCOMP_RET_KILL_PROCESS;
}
// What the filters of this thread say to a call; of several the strictest, and of the same kind the newest
u32 guest_verdict(int nr, const long *a, u64 pc) {
    u32 best = SECCOMP_RET_ALLOW; if (!G || !G->n) return best;
    u32 d[16] = { nr, AUDIT_ARCH_AARCH64, pc, pc >> 32 }; memcpy(d + 4, a, 48);
    for (u32 i = newest(); i && i <= G->n; i = G->f[i - 1].before) { u32 v = judge(G->code + G->f[i - 1].at, G->f[i - 1].len, d); if ((int)(v & SECCOMP_RET_ACTION_FULL) < (int)(best & SECCOMP_RET_ACTION_FULL)) best = v; }
    return best;
}
long guest_seccomp(u32 op, u32 flags, const struct sock_fprog *p) {
    if (op == SECCOMP_GET_ACTION_AVAIL) {
        if (flags) return -EINVAL; if (!p) return -EFAULT; u32 v = *(const u32 *)p;
        return v == SECCOMP_RET_KILL_PROCESS || v == SECCOMP_RET_KILL_THREAD || v == SECCOMP_RET_TRAP || v == SECCOMP_RET_ERRNO || v == SECCOMP_RET_LOG || v == SECCOMP_RET_ALLOW ? 0 : -EOPNOTSUPP;
    }
    if (op != SECCOMP_SET_MODE_FILTER || flags & ~(1u | 2 | 4 | 16)) return -EINVAL; if (!p) return -EFAULT;      // the usual question whether there are filters
    u32 n = p->len; if (!n || n > 4000 || !p->filter) return -EINVAL; if (!ready()) return -ENOMEM;
    u32 at = __atomic_fetch_add(&G->words, n, __ATOMIC_ACQ_REL); if (at + n > POOL / 8) return -ENOMEM;
    u32 id = __atomic_add_fetch(&G->n, 1, __ATOMIC_ACQ_REL); if (id > MAXF) { __atomic_fetch_sub(&G->n, 1, __ATOMIC_ACQ_REL); return -ENOMEM; }
    memcpy(G->code + at, p->filter, n * 8); G->f[id - 1].at = at; G->f[id - 1].len = n; G->f[id - 1].before = newest();
    u64 s = (u64)text_start, e = (u64)text_end;
    struct sock_filter head[] = {
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, 12), BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, s >> 32, 0, 9), BPF_STMT(BPF_LD | BPF_W | BPF_ABS, 8),
        BPF_JUMP(BPF_JMP | BPF_JGE | BPF_K, (u32)s, 0, 7), BPF_JUMP(BPF_JMP | BPF_JGE | BPF_K, (u32)e, 6, 0),
        BPF_STMT(BPF_LD | BPF_W | BPF_ABS, 0), BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, __NR_getpid, 0, 3), BPF_STMT(BPF_LD | BPF_W | BPF_ABS, 56), BPF_JUMP(BPF_JMP | BPF_JEQ | BPF_K, MAGIC, 0, 1),
        BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ERRNO | id), BPF_STMT(BPF_RET | BPF_K, SECCOMP_RET_ALLOW), BPF_STMT(BPF_LD | BPF_IMM, 0) };
    enum { H = sizeof head / 8 }; long size = (H + n) * 8, t = SC(__NR_mmap, 0, size, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0); if (t < 0 && t > -4096) return t;
    memcpy((void *)t, head, sizeof head); memcpy((char *)t + sizeof head, p->filter, n * 8); struct sock_fprog q = { H + n, (void *)t };
    long r = SC(__NR_seccomp, op, flags, &q); SC(__NR_munmap, t, size); return r;
}
// The next program keeps the filters and namespaces: they travel in a file without a name. Its number, -1 when there are none, or -2: then the program must not start
int guest_pack(void) {
    int g = guest_filtered(); if (!g && !ns_any()) return -1; long f = SC(__NR_memfd_create, "nixbox", 0); if (f < 0) return -2;
    if (!ns_pack(f) || g && (SC(__NR_write, f, G, (char *)G->code - (char *)G) < 0 || SC(__NR_write, f, G->code, G->words * 8) < 0)) { SC(__NR_close, f); return -2; } return f;
}
void guest_unpack(int f) {
    if (f < 0) return; SC(__NR_lseek, f, 0, 0); ns_unpack(f); if (!ready()) die("no memory for filters", 0); long n; char *to = (char *)G; while ((n = SC(__NR_read, f, to, 1 << 20)) > 0) to += n; SC(__NR_close, f);
}
