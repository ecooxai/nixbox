#pragma once
#include "sys.h"
#define PATHLEN 4096
#define ID_USER 1000            // the user nixbox
enum { RUID, EUID, SUID, RGID, EGID, SGID, CG /* the number of its control group */, UNS /* and of its user namespace */, IDS };
#define NS_FLAGS 0x7e020000u     // of clone and unshare: all namespaces but time
#define CGROUPS "/run/nixbox/cgroup"             // where /sys/fs/cgroup is
#define MANAGER "/usr/lib/systemd/systemd"
struct state {
    char root[128]; int rootlen;     // the root file system on the host, without a slash at the end
    char real[128]; int reallen;     // the same as the kernel names it (/data/user/0 and /data/data are one)
    char loader[256];                // this program
    char exe[PATHLEN];               // the guest's program, as the guest names it
    u32 id[IDS];                     // the identity programs believe to have
    u32 appuid;                      // the one they do have
    int debug;
    char *envids;                    // where NIXBOX= has the ids, so that others can read them from /proc/<pid>/environ
};
extern struct state S;
void die(const char *what, long err);
void logline(const char *a, const char *b, long v);
void install_filter(void);
void install_handler(void);
void write_ids(void);
long do_exec(int dirfd, const char *path, char **argv, char **envp, int flags, u64 mask);
// Host path of a guest path. Returns out, or the path itself when it is good as it is. *dirfd is changed when needed.
const char *host_path(char *out, int *dirfd, const char *path);
const char *behind(char *out, const char *host);
int fd_path(int fd, char *out, int size);
int strip_root(char *path, int len);   // host path to guest path, in place; the new length
long sysv(int nr, const long *a);
int guest_filtered(void);
u32 guest_verdict(int nr, const long *a, u64 pc);
long guest_seccomp(u32 op, u32 flags, const struct sock_fprog *p);
int guest_pack(void);
void guest_unpack(int fd);
const char *root_of(const char *path);
int ns_root(void);                      // whether this program may do what root may
int ns_mounts(void);
u32 ns_net(void);
u32 ns_ipc(void);
const char *ns_host(void);
int ns_sethost(const char *s, u64 n);
void ns_dropcaps(void);
u32 ns_seen(u32 uid);
void ns_ids(void);
long ns_unshare(u32 flags);
long ns_clone(u32 flags, u64 *x16);
void clone_ns(void);
int ns_out(char *path, int len);
long ns_path(char *out, int dirfd, const char *path, int follow);
long ns_args(int nr, long *a, char *b, char *c);
long ns_mount(const char *src, const char *target, const char *type, u64 flags, const char *data);
long ns_umount(const char *target, int flags);
long ns_setattr(int d, const char *path, u32 flags, const u64 *attr);
long ns_pivot(const char *top, const char *old);
long ns_chroot(const char *path);
long ns_open(int d, const char *h, long flags);
#define NS_FILE "/proc/self/status"
#define NO_NS_FILE(r) (((r) == -ENOENT || (r) == -EACCES) && (k = ns_file(d, h)))
u64 ns_file(int d, const char *h); long ns_link(int d, const char *h, char *out);
long ns_netlink(long type);
long ns_answer(int fd, const void *question, long n);
long ns_reach(const void *addr, int len);
int ns_pack(int fd);
void ns_unpack(int fd);
int ns_any(void); u32 ns_init(void); int ns_count(int nr, long *a, long *r);
int init_pid(void);
long cgroup_open(int d, const char *h, long flags);
void cgroup_made(int d, const char *h);
long cgroup_remove(int d, const char *h);
void cgroup_statfs(int fd, const char *h, void *to);
long hardware_open(const char *h, long flags);
void hardware_rewound(int fd);
int camera_name(const char *host);      // 0 or 1, or -1 when this is not a camera
long camera_open(int cam, long flags);
long camera_ioctl(int fd, u32 cmd, void *arg, u64 mask);
