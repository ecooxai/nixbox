// System V shared memory, which Android's kernel does not have: files in /dev/shm.
#include "nixbox.h"
#include <linux/shm.h>
#define MAPS 512
static struct { u64 at, size; int id; } maps[MAPS];
// A segment that is deleted while its maker has it lives on until the maker lets go of it or ends, as in Linux: X clients delete theirs at once, before
// X comes to attach it, and Mesa has X attach the same one again for each picture. A link next to it, .sysv-d and the id, then says which process that is.
enum { MADE = 64 }; static int made[MADE], made_n;
static int is_mine(int id) { for (int i = 0; i < MADE; i++) if (made[i] == id) return 1; return 0; }
static char *name(char *b, const char *kind, u64 id) { return putnum(put(put(put(b, S.root), "/dev/shm/.sysv-"), kind), id); }
static long new_id(void) { u32 v; SC(__NR_getrandom, &v, 4, 0); return v & 0x3fffffff; }
static int maker(u64 id) { char p[300], t[24]; name(p, "d", id); long n = SC(__NR_readlinkat, AT_FDCWD, p, t, 20); if (n <= 0) return 0; t[n] = 0; const char *z = t; return getnum(&z); }
static void forget(u64 id) { char p[300]; name(p, "", id); SC(__NR_unlinkat, AT_FDCWD, p, 0); name(p, "d", id); SC(__NR_unlinkat, AT_FDCWD, p, 0); }
// Deleted segments whose maker has ended without letting go
static void sweep(void) {
    char p[300], b[2048]; put(put(p, S.root), "/dev/shm"); long d = SC(__NR_openat, AT_FDCWD, p, O_RDONLY | O_DIRECTORY | O_CLOEXEC), n; if (d < 0) return;
    while ((n = SC(__NR_getdents64, d, b, sizeof b)) > 0) for (long o = 0; o < n; o += *(u16 *)(b + o + 16)) {
        const char *f = after(b + o + 19, ".sysv-d"); if (!f) continue; u64 id = getnum(&f); int m = maker(id); if (m && SC(__NR_kill, m, 0) == -ESRCH) forget(id); }
    SC(__NR_close, d);
}
long sysv(int nr, const long *a) {
    char p[300], q[300]; long fd, r; struct stat st;
    switch (nr) {
    case __NR_shmget: {
        u32 key = a[0]; char t[24];
        if (key) {      // the file of a key contains the id
            name(q, "k", key | (u64)ns_ipc() << 32); r = SC(__NR_openat, AT_FDCWD, q, O_RDONLY | O_CLOEXEC);
            if (r >= 0) { long n = SC(__NR_read, r, t, 20); SC(__NR_close, r); if (n > 0) { t[n] = 0; const char *z = t; long id = getnum(&z); name(p, "", id);
                if (!SC(__NR_newfstatat, AT_FDCWD, p, &st, 0)) { if ((a[2] & IPC_CREAT) && (a[2] & IPC_EXCL)) return -EEXIST; return a[1] > st.st_size ? -EINVAL : id; } } }
            if (!(a[2] & IPC_CREAT)) return -ENOENT;
        }
        if (a[1] <= 0) return -EINVAL;
        long id = new_id(); name(p, "", id); fd = SC(__NR_openat, AT_FDCWD, p, O_RDWR | O_CREAT | O_EXCL | O_CLOEXEC, 0600); if (fd < 0) return fd;
        r = SC(__NR_ftruncate, fd, (a[1] + 4095) & ~4095l); SC(__NR_close, fd); if (r) return r;
        if (key) { fd = SC(__NR_openat, AT_FDCWD, q, O_WRONLY | O_CREAT | O_TRUNC | O_CLOEXEC, 0600); if (fd >= 0) { SC(__NR_write, fd, t, putnum(t, id) - t); SC(__NR_close, fd); } }
        int k = __atomic_fetch_add(&made_n, 1, __ATOMIC_RELAXED); made[k % MADE] = id; if (!(k & 15)) sweep(); return id;
    }
    case __NR_shmat: {
        int ro = a[2] & SHM_RDONLY; name(p, "", a[0]); fd = SC(__NR_openat, AT_FDCWD, p, (ro ? O_RDONLY : O_RDWR) | O_CLOEXEC); if (fd < 0) return -EINVAL;
        SC(__NR_fstat, fd, &st); r = SC(__NR_mmap, a[1], st.st_size, ro ? PROT_READ : PROT_READ | PROT_WRITE, MAP_SHARED | (a[1] ? MAP_FIXED : 0), fd, 0); SC(__NR_close, fd);
        if (r < 0 && r > -4096) return r;
        for (int i = 0; i < MAPS; i++) { u64 z = 0; if (__atomic_compare_exchange_n(&maps[i].at, &z, r, 0, __ATOMIC_ACQ_REL, __ATOMIC_RELAXED)) { maps[i].size = st.st_size; maps[i].id = a[0]; break; } }
        return r;
    }
    case __NR_shmdt:
        for (int i = 0; i < MAPS; i++) if (maps[i].at == a[0] && a[0]) {
            u64 n = maps[i].size; int id = maps[i].id, m = maker(id), last = 1; maps[i].at = 0;
            if (m == SC(__NR_getpid)) { for (int k = 0; k < MAPS; k++) if (maps[k].at && maps[k].id == id) last = 0; if (last) forget(id); } else if (m && SC(__NR_kill, m, 0) == -ESRCH) forget(id);
            return SC(__NR_munmap, a[0], n); }
        return -EINVAL;
    case __NR_shmctl: {
        int cmd = a[1] & 0xff; name(p, "", a[0]);
        if (cmd == IPC_RMID && is_mine(a[0]) && !SC(__NR_newfstatat, AT_FDCWD, p, &st, 0))
            for (int i = 0; i < MAPS; i++) if (maps[i].at && maps[i].id == a[0]) { char t[24]; putnum(t, SC(__NR_getpid)); name(q, "d", a[0]); r = SC(__NR_symlinkat, t, AT_FDCWD, q); return r == -EEXIST ? 0 : r; }
        if (cmd == IPC_RMID) return SC(__NR_unlinkat, AT_FDCWD, p, 0) ? -EINVAL : 0;
        if (cmd == IPC_STAT || cmd == SHM_STAT) {
            if (SC(__NR_newfstatat, AT_FDCWD, p, &st, 0)) return -EINVAL; struct shmid64_ds *s = (void *)a[2]; memset(s, 0, sizeof *s);
            s->shm_segsz = st.st_size; s->shm_perm.mode = 0600; s->shm_perm.uid = s->shm_perm.cuid = S.id[EUID]; s->shm_nattch = 1; return 0;
        }
        return cmd == IPC_SET ? 0 : -EINVAL;
    }
    }
    return -ENOSYS;
}
