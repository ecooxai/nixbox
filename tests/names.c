// Abstract socket names are one space for all apps of a phone. The core gives ours an ending, and programs must not notice.
// Build with aarch64-linux-gnu-gcc -static, run it in the guest: names. With "hold NAME..." it takes names, outside of the guest, as a second NixBox would.
#define _GNU_SOURCE
#include <stdio.h>
#include <stddef.h>
#include <string.h>
#include <errno.h>
#include <sys/socket.h>
#include <sys/un.h>
#include <unistd.h>
static int bad; static void ck(const char *n, int ok) { printf("%s %s\n", ok ? "PASS" : "FAIL", n); bad += !ok; }
static socklen_t name(struct sockaddr_un *a, const char *s) { memset(a, 0, sizeof *a); a->sun_family = AF_UNIX; strcpy(a->sun_path + 1, s); return offsetof(struct sockaddr_un, sun_path) + 1 + strlen(s); }
static int same(struct sockaddr_un *a, socklen_t n, const char *s) { struct sockaddr_un b; socklen_t m = name(&b, s); return n == m && !memcmp(a, &b, m); }
int main(int c, char **v) {
    struct sockaddr_un a, b; socklen_t n, m; char t[8];
    if (c > 2 && !strcmp(v[1], "hold")) { for (int i = 2; i < c; i++) { int s = socket(AF_UNIX, SOCK_STREAM, 0); n = name(&a, v[i]); printf("holding %s: %d\n", v[i], bind(s, (void *)&a, n) || listen(s, 5)); } fflush(stdout); for (;;) pause(); }
    int s = socket(AF_UNIX, SOCK_STREAM, 0); n = name(&a, "nixbox-test"); ck("bind", !bind(s, (void *)&a, n) && !listen(s, 5));
    int s2 = socket(AF_UNIX, SOCK_STREAM, 0); ck("the name is taken for others of ours", bind(s2, (void *)&a, n) && errno == EADDRINUSE);
    m = sizeof b; ck("getsockname gives the plain name", !getsockname(s, (void *)&b, &m) && same(&b, m, "nixbox-test"));
    int k = socket(AF_UNIX, SOCK_STREAM, 0); ck("connect", !connect(k, (void *)&a, n)); m = sizeof b; ck("getpeername gives the plain name", !getpeername(k, (void *)&b, &m) && same(&b, m, "nixbox-test"));
    int d = socket(AF_UNIX, SOCK_DGRAM, 0), e = socket(AF_UNIX, SOCK_DGRAM, 0); n = name(&a, "nixbox-d"); bind(d, (void *)&a, n); struct sockaddr_un x; socklen_t xn = name(&x, "nixbox-e"); bind(e, (void *)&x, xn);
    ck("sendto", sendto(e, "hi", 2, 0, (void *)&a, n) == 2); m = sizeof b; ck("recvfrom", recvfrom(d, t, 8, MSG_DONTWAIT, (void *)&b, &m) == 2); ck("the answer finds its way", sendto(d, "yo", 2, 0, (void *)&b, m) == 2 && recv(e, t, 8, MSG_DONTWAIT) == 2);
    int u = socket(AF_UNIX, SOCK_STREAM, 0); a.sun_family = AF_UNIX; bind(u, (void *)&a, 2); listen(u, 2); m = sizeof b; getsockname(u, (void *)&b, &m); int w = socket(AF_UNIX, SOCK_STREAM, 0); ck("a name the kernel gave", m == 8 && !connect(w, (void *)&b, m));
    char l[96]; memset(l, 'x', 95); l[95] = 0; int q = socket(AF_UNIX, SOCK_STREAM, 0), r = socket(AF_UNIX, SOCK_STREAM, 0); n = name(&a, l); ck("a long name", !bind(q, (void *)&a, n) && !listen(q, 1) && !connect(r, (void *)&a, n));
    printf("%d wrong\n", bad); return bad != 0;
}
