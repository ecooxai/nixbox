// X display and input driver for NixBox. The screen lives in ordinary memory; what changed is copied, once per
// refresh, into one of the buffers the app shows without any further copy. GPU programs hand over their pictures
// as dma-bufs (DRI3) and time them with Present.
#include <xorg-server.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <stdlib.h>
#include <string.h>
#include <sys/ioctl.h>
#include <sys/mman.h>
#include <sys/socket.h>
#include <sys/stat.h>
#include <sys/un.h>
#include <time.h>
#include <unistd.h>
#include <linux/dma-buf.h>
#include <xf86.h>
#include <xf86Module.h>
#include <xf86Crtc.h>
#include <xf86Xinput.h>
#include <xf86cmap.h>
#include <xserver-properties.h>
#include <xkbsrv.h>
#include <X11/Xatom.h>
#include <exevents.h>
#include <fb.h>
#include <mipointer.h>
#include <micmap.h>
#include <damage.h>
#include <xf86Cursor.h>
#include <arm_neon.h>
#include <dri3.h>
#include <present.h>
#include <misyncshm.h>
#include "proto.h"

#define BUFS 4
#define CUR 256               // the largest pointer, a multiple of 64; X draws a larger one itself
#define PATHNAME "/run/nixbox/display"
struct buf { int fd; char *map; size_t size; int busy; RegionRec stale; };
static struct {
    int fd, w, h, stride, n, mhz, next;
    struct buf b[BUFS];
    ScrnInfoPtr scrn; ScreenPtr screen; DamagePtr damage; OsTimerPtr timer; int armed;
    char *mem; size_t memsize;
    CreateScreenResourcesProcPtr CreateScreenResources; CloseScreenProcPtr CloseScreen; DestroyPixmapProcPtr DestroyPixmap;
    InputInfoPtr touch, pointer, keyboard;
    struct nb_msg in[64]; size_t got;
    struct { int x, y, on; BoxRec box; RegionRec changed; uint32_t img[CUR * CUR]; } cur;     // the pointer; box: the part of img that is not empty
} N = { .fd = -1 };

static uint64_t now_us(void) { struct timespec t; clock_gettime(CLOCK_MONOTONIC, &t); return t.tv_sec * 1000000ull + t.tv_nsec / 1000; }
static uint64_t frame_us(void) { return 1000000000ull / (N.mhz > 0 ? N.mhz : 60000); }

// ---- The socket ----
static void drop_buffers(void) { for (int i = 0; i < N.n; i++) { if (N.b[i].map) munmap(N.b[i].map, N.b[i].size); close(N.b[i].fd); RegionUninit(&N.b[i].stale); } memset(N.b, 0, sizeof N.b); N.n = 0; }
static int take_screen(const struct nb_msg *m, const int *fds, int nfds) {
    drop_buffers(); RegionEmpty(&N.cur.changed); N.w = m->a; N.h = m->b; N.stride = m->c; N.mhz = m->e; N.next = 0;
    BoxRec all = { 0, 0, N.w, N.h };
    for (int i = 0; i < nfds; i++) {
        if (i >= BUFS) { close(fds[i]); continue; }
        struct buf *b = &N.b[N.n++]; b->fd = fds[i]; b->size = (size_t)N.stride * N.h; b->busy = 0; RegionInit(&b->stale, &all, 1);
        b->map = mmap(0, b->size, PROT_READ | PROT_WRITE, MAP_SHARED, b->fd, 0);
        if (b->map == MAP_FAILED) { b->map = 0; xf86Msg(X_ERROR, "nixbox: cannot map a screen buffer: %s\n", strerror(errno)); }
    }
    return N.n > 0;
}
// Reads what is there; fds come only with NB_SCREEN
static int receive(struct nb_msg *m, int *fds, int *nfds) {
    char c[CMSG_SPACE(sizeof(int) * 8)]; struct iovec v = { (char *)m + N.got, sizeof *m - N.got };
    struct msghdr h = { .msg_iov = &v, .msg_iovlen = 1, .msg_control = c, .msg_controllen = sizeof c };
    ssize_t r = recvmsg(N.fd, &h, MSG_CMSG_CLOEXEC); if (r == 0) return -1; if (r < 0) return errno == EAGAIN || errno == EINTR ? 0 : -1;
    for (struct cmsghdr *x = CMSG_FIRSTHDR(&h); x; x = CMSG_NXTHDR(&h, x)) if (x->cmsg_type == SCM_RIGHTS) { *nfds = (x->cmsg_len - CMSG_LEN(0)) / sizeof(int); memcpy(fds, CMSG_DATA(x), *nfds * sizeof(int)); }
    N.got += r; if (N.got < sizeof *m) return 0; N.got = 0; return 1;
}
static int connect_app(void) {
    struct sockaddr_un a = { AF_UNIX, PATHNAME }; int s = socket(AF_UNIX, SOCK_STREAM | SOCK_CLOEXEC, 0);
    for (int i = 0; connect(s, (void *)&a, sizeof a); i++) { if (i == 100) { close(s); return 0; } usleep(50000); }
    N.fd = s; struct nb_msg m; int fds[8], nf = 0, r;
    while ((r = receive(&m, fds, &nf)) >= 0) if (r && m.type == NB_SCREEN) break;
    if (r < 0) { close(s); N.fd = -1; return 0; }
    fcntl(s, F_SETFL, O_NONBLOCK); return take_screen(&m, fds, nf);
}

// ---- Showing what changed ----
static void sync_buf(int fd, uint64_t f) { struct dma_buf_sync s = { f }; while (ioctl(fd, DMA_BUF_IOCTL_SYNC, &s) < 0 && errno == EINTR); }
static CARD32 flush_cb(OsTimerPtr t, CARD32 now, void *arg);
static void arm(void) { if (!N.armed) { N.armed = 1; uint64_t f = frame_us(), n = now_us(); N.timer = TimerSet(N.timer, 0, (f - n % f) / 1000 + 1, flush_cb, 0); } }
// X draws BGRX; the phone gets opaque RGBA. BGRA buffers abort SurfaceFlinger (and with it all of Android) when it composes with the GPU.
static void to_rgba(uint32_t *d, const uint32_t *s, int n) {
    static const uint8_t order[16] = { 2, 1, 0, 3, 6, 5, 4, 7, 10, 9, 8, 11, 14, 13, 12, 15 };
    const uint8x16_t t = vld1q_u8(order), a = vreinterpretq_u8_u32(vdupq_n_u32(0xff000000));
    for (; n >= 16; n -= 16, s += 16, d += 16) {
        uint8x16x4_t v = vld1q_u8_x4((const uint8_t *)s); for (int i = 0; i < 4; i++) v.val[i] = vorrq_u8(vqtbl1q_u8(v.val[i], t), a);
        vst1q_u8_x4((uint8_t *)d, v);
    }
    for (; n-- > 0; s++) *d++ = 0xff000000 | (*s & 0xff00) | (*s >> 16 & 0xff) | (*s & 0xff) << 16;
}
// The pointer is not part of X's picture: it is laid over each buffer. Drawn into the picture, X takes it out whenever something beneath it
// changes and puts it back later, and the pictures shown in between have none: it flickered.
static int cursor_box(BoxPtr b) {
    if (!N.cur.on) return 0; *b = (BoxRec){ max(N.cur.x + N.cur.box.x1, 0), max(N.cur.y + N.cur.box.y1, 0), min(N.cur.x + N.cur.box.x2, N.w), min(N.cur.y + N.cur.box.y2, N.h) };
    return b->x1 < b->x2 && b->y1 < b->y2;
}
static void cursor_changed(void) { BoxRec b; if (!cursor_box(&b)) return; RegionRec r; RegionInit(&r, &b, 1); RegionUnion(&N.cur.changed, &N.cur.changed, &r); RegionUninit(&r); arm(); }
static void lay_cursor(const struct buf *b, const BoxRec *r) {      // r was just copied from X, so nothing is laid twice
    BoxRec c; if (!cursor_box(&c)) return; int x1 = max(c.x1, r->x1), x2 = min(c.x2, r->x2), y2 = min(c.y2, r->y2);
    for (int y = max(c.y1, r->y1); y < y2; y++) {
        const uint8_t *s = (const uint8_t *)&N.cur.img[(y - N.cur.y) * CUR + x1 - N.cur.x]; uint8_t *d = (uint8_t *)b->map + (size_t)y * N.stride + x1 * 4;
        for (int x = x1; x < x2; x++, s += 4, d += 4) if (s[3]) for (int k = 0; k < 3; k++) { int v = s[2 - k] + (d[k] * (255 - s[3]) + 127) / 255; d[k] = v > 255 ? 255 : v; }
    }
}
static int changed(void) { return (N.damage && RegionNotEmpty(DamageRegion(N.damage))) || RegionNotEmpty(&N.cur.changed); }
static void flush_screen(void) {
    if (!N.damage || !changed() || N.fd < 0) return; RegionPtr d = DamageRegion(N.damage);
    PixmapPtr p = N.screen->GetScreenPixmap(N.screen); if (p->drawable.width != N.w || p->drawable.height != N.h) return;
    int i = -1; for (int k = 0; k < N.n; k++) { int j = (N.next + k) % N.n; if (!N.b[j].busy && N.b[j].map) { i = j; break; } }
    if (i < 0) return;                       // all on their way to the screen; NB_FREE comes back here
    for (int k = 0; k < N.n; k++) { RegionUnion(&N.b[k].stale, &N.b[k].stale, d); RegionUnion(&N.b[k].stale, &N.b[k].stale, &N.cur.changed); }
    RegionUnion(&N.cur.changed, &N.cur.changed, d); BoxRec e = *RegionExtents(&N.cur.changed); RegionEmpty(&N.cur.changed); DamageEmpty(N.damage);
    struct buf *b = &N.b[i]; int n = RegionNumRects(&b->stale); BoxPtr r = RegionRects(&b->stale);
    sync_buf(b->fd, DMA_BUF_SYNC_START | DMA_BUF_SYNC_WRITE);
    const char *src = p->devPrivate.ptr; int ss = p->devKind;
    for (; n--; r++) { for (int y = r->y1; y < r->y2; y++) to_rgba((uint32_t *)(b->map + (size_t)y * N.stride) + r->x1, (const uint32_t *)(src + (size_t)y * ss) + r->x1, r->x2 - r->x1); lay_cursor(b, r); }
    sync_buf(b->fd, DMA_BUF_SYNC_END | DMA_BUF_SYNC_WRITE);
    RegionEmpty(&b->stale); b->busy = 1; N.next = (i + 1) % N.n;
    struct nb_msg m = { NB_SHOW, i, e.x1, e.y1, e.x2 - e.x1, e.y2 - e.y1, now_us() }; if (write(N.fd, &m, sizeof m) != sizeof m) xf86Msg(X_WARNING, "nixbox: the app does not read\n");
}
static CARD32 flush_cb(OsTimerPtr t, CARD32 now, void *arg) { N.armed = 0; flush_screen(); return 0; }
static void damaged(DamagePtr d, RegionPtr r, void *c) { arm(); }

// ---- Input ----
static void post_touch(const struct nb_msg *m) {
    if (!N.touch) return; static ValuatorMask *v; if (!v) v = valuator_mask_new(2); valuator_mask_zero(v);
    valuator_mask_set_double(v, 0, m->c * 65535.0 / (N.w - 1)); valuator_mask_set_double(v, 1, m->d * 65535.0 / (N.h - 1));
    xf86PostTouchEvent(N.touch->dev, m->b, m->a == 0 ? XI_TouchBegin : m->a == 1 ? XI_TouchUpdate : XI_TouchEnd, 0, v);
}
static void on_message(struct nb_msg *m, int *fds, int nf) {
    static ValuatorMask *v; if (!v) v = valuator_mask_new(4); valuator_mask_zero(v); DeviceIntPtr p = N.pointer ? N.pointer->dev : 0;
    switch (m->type) {
    case NB_SCREEN: if (take_screen(m, fds, nf)) {
        DisplayModePtr mode = xf86CVTMode(N.w, N.h, N.mhz / 1000.0, FALSE, FALSE); mode->HDisplay = N.w; mode->type = M_T_DRIVER | M_T_PREFERRED;
        xf86CrtcConfigPtr c = XF86_CRTC_CONFIG_PTR(N.scrn); xf86OutputPtr o = c->output[0];
        // The mode alone leaves the root window as it was: when the phone turns, the screen has to change its size too, which also tells the window manager
        int dpi = monitorResolution > 0 ? monitorResolution : 160; o->mm_width = N.w * 254 / 10 / dpi; o->mm_height = N.h * 254 / 10 / dpi;
        if (N.screen->width != N.w || N.screen->height != N.h) RRScreenSizeSet(N.screen, N.w, N.h, o->mm_width, o->mm_height);
        RRGetInfo(N.screen, TRUE); xf86SetSingleMode(N.scrn, mode, RR_Rotate_0); RRGetInfo(N.screen, TRUE); RRTellChanged(N.screen);
        BoxRec b = { 0, 0, N.w, N.h }; RegionRec r; RegionInit(&r, &b, 1); DamageDamageRegion(&N.screen->GetScreenPixmap(N.screen)->drawable, &r); RegionUninit(&r); } break;
    case NB_TOUCH: post_touch(m); break;
    case NB_MOVE: if (p) { valuator_mask_set_double(v, 0, m->a * 65535.0 / (N.w - 1)); valuator_mask_set_double(v, 1, m->b * 65535.0 / (N.h - 1)); xf86PostMotionEventM(p, Absolute, v); } break;
    case NB_REL: if (p) { double x = m->a * 65535.0 / (N.w - 1), y = m->b * 65535.0 / (N.h - 1); valuator_mask_set_double(v, 0, x); valuator_mask_set_double(v, 1, y); xf86PostMotionEventM(p, Relative, v); } break;
    case NB_BUTTON: if (p) xf86PostButtonEventP(p, Relative, m->a, m->b != 0, 0, 0, 0); break;
    case NB_SCROLL: if (p) { if (m->a) valuator_mask_set_double(v, 2, m->a); if (m->b) valuator_mask_set_double(v, 3, m->b); xf86PostMotionEventM(p, Relative, v); } break;
    case NB_KEY: if (N.keyboard) xf86PostKeyboardEvent(N.keyboard->dev, m->a + 8, m->b != 0); break;
    case NB_FREE: if (m->a >= 0 && m->a < N.n) N.b[m->a].busy = 0; if (changed()) arm(); break;
    }
}
static void readable(int fd, int ready, void *data) {
    static struct nb_msg m; int fds[8], nf = 0, r; input_lock();
    while ((r = receive(&m, fds, &nf)) > 0) { on_message(&m, fds, nf); nf = 0; }
    input_unlock(); if (r < 0) { xf86Msg(X_INFO, "nixbox: the app is gone\n"); RemoveNotifyFd(fd); close(fd); N.fd = -1; GiveUp(0); }
}
static void no_ctrl(DeviceIntPtr d, PtrCtrl *c) {}
static int control(DeviceIntPtr d, int what) {
    InputInfoPtr i = d->public.devicePrivate; int kind = (int)(intptr_t)i->private;
    if (what == DEVICE_INIT) {
        BYTE map[8]; for (int k = 0; k < 8; k++) map[k] = k; Atom b[7], a[4]; for (int k = 0; k < 7; k++) b[k] = XIGetKnownProperty(BTN_LABEL_PROP_BTN_LEFT);
        a[0] = XIGetKnownProperty(kind ? AXIS_LABEL_PROP_ABS_X : AXIS_LABEL_PROP_ABS_MT_POSITION_X); a[1] = XIGetKnownProperty(kind ? AXIS_LABEL_PROP_ABS_Y : AXIS_LABEL_PROP_ABS_MT_POSITION_Y);
        a[2] = XIGetKnownProperty(AXIS_LABEL_PROP_REL_HSCROLL); a[3] = XIGetKnownProperty(AXIS_LABEL_PROP_REL_VSCROLL);
        if (kind == 2) { XkbRMLVOSet r = { "evdev", "pc105", "us", "", "" }; return InitKeyboardDeviceStruct(d, &r, 0, 0) ? Success : BadAlloc; }
        int axes = kind ? 4 : 2; InitButtonClassDeviceStruct(d, 7, b, map); InitValuatorClassDeviceStruct(d, axes, a, GetMotionHistorySize(), Absolute);
        for (int k = 0; k < 2; k++) xf86InitValuatorAxisStruct(d, k, a[k], 0, 65535, 1, 0, 1, Absolute);
        if (kind) { for (int k = 2; k < 4; k++) { xf86InitValuatorAxisStruct(d, k, a[k], NO_AXIS_LIMITS, NO_AXIS_LIMITS, 0, 0, 0, Relative); SetScrollValuator(d, k, k == 2 ? SCROLL_TYPE_HORIZONTAL : SCROLL_TYPE_VERTICAL, 120, k == 3 ? SCROLL_FLAG_PREFERRED : 0); } InitPtrFeedbackClassDeviceStruct(d, no_ctrl); }
        else { InitProximityClassDeviceStruct(d); InitTouchClassDeviceStruct(d, 10, XIDirectTouch, 2); }
    } else if (what == DEVICE_ON) d->public.on = TRUE; else if (what == DEVICE_OFF) d->public.on = FALSE;
    return Success;
}
static int in_init(InputDriverPtr drv, InputInfoPtr i, int flags) {
    char *k = xf86SetStrOption(i->options, "Kind", "pointer"); int kind = !strcmp(k, "touch") ? 0 : !strcmp(k, "keyboard") ? 2 : 1; free(k);
    i->private = (void *)(intptr_t)kind; i->fd = -1; i->device_control = control; i->type_name = kind == 0 ? XI_TOUCHSCREEN : kind == 1 ? XI_MOUSE : XI_KEYBOARD;
    *(kind == 0 ? &N.touch : kind == 1 ? &N.pointer : &N.keyboard) = i; return Success;
}
static void in_uninit(InputDriverPtr drv, InputInfoPtr i, int flags) { if (N.touch == i) N.touch = 0; if (N.pointer == i) N.pointer = 0; if (N.keyboard == i) N.keyboard = 0; xf86DeleteInput(i, flags); }
static InputDriverRec input = { 1, "nixbox", 0, in_init, in_uninit };

// ---- DRI3: pictures of the GPU as pixmaps, mapped for reading ----
static DevPrivateKeyRec pkey; struct imported { void *map; size_t size; int fd; };
static struct imported *imp(PixmapPtr p) { return dixGetPrivateAddr(&p->devPrivates, &pkey); }
static Bool destroy_pixmap(PixmapPtr p) {
    if (p->refcnt == 1 && imp(p)->map) { munmap(imp(p)->map, imp(p)->size); close(imp(p)->fd); imp(p)->map = 0; }
    ScreenPtr s = p->drawable.pScreen; s->DestroyPixmap = N.DestroyPixmap; Bool r = s->DestroyPixmap(p); N.DestroyPixmap = s->DestroyPixmap; s->DestroyPixmap = destroy_pixmap; return r;
}
static PixmapPtr from_fds(ScreenPtr s, CARD8 n, const int *fds, CARD16 w, CARD16 h, const CARD32 *strides, const CARD32 *offsets, CARD8 depth, CARD8 bpp, CARD64 mod) {
    if (n != 1 || bpp != 32 || (mod && mod != 0x00ffffffffffffffull)) return 0; size_t size = offsets[0] + (size_t)strides[0] * h; int fd = fcntl(fds[0], F_DUPFD_CLOEXEC, 0);
    char *m = mmap(0, size, PROT_READ | PROT_WRITE, MAP_SHARED, fd, 0); if (m == MAP_FAILED) { close(fd); return 0; }
    PixmapPtr p = s->CreatePixmap(s, 0, 0, depth, 0); if (!p) { munmap(m, size); close(fd); return 0; }
    s->ModifyPixmapHeader(p, w, h, depth, bpp, strides[0], m + offsets[0]); *imp(p) = (struct imported){ m, size, fd }; return p;
}
static int fds_from(ScreenPtr s, PixmapPtr p, int *fds, uint32_t *strides, uint32_t *offsets, uint64_t *mod) { if (!imp(p)->map) return 0; fds[0] = fcntl(imp(p)->fd, F_DUPFD_CLOEXEC, 0); strides[0] = p->devKind; offsets[0] = (char *)p->devPrivate.ptr - (char *)imp(p)->map; *mod = 0; return 1; }
static int open_client(ClientPtr c, ScreenPtr s, RRProviderPtr r, int *fd) {
    // DRI3 wants a device fd, not a particular kernel driver: keep kgsl first for Snapdragon, then Mali and DRM,
    // and /dev/null as the discovery-only token when the X server owns no render node.
    static const char *const devs[] = { "/dev/kgsl-3d0", "/dev/mali0", "/dev/dri/renderD128", "/dev/null", 0 };
    for (int i = 0; devs[i]; i++) { int f = open(devs[i], O_RDWR | O_CLOEXEC); if (f >= 0) { *fd = f; return Success; } }
    return BadAlloc;
}
static int formats(ScreenPtr s, CARD32 *n, CARD32 **f) { *n = 0; *f = 0; return TRUE; }
static int modifiers(ScreenPtr s, uint32_t f, uint32_t *n, uint64_t **m) { *n = 1; *m = calloc(1, sizeof **m); return TRUE; }
static int drawable_modifiers(DrawablePtr d, uint32_t f, uint32_t *n, uint64_t **m) { return modifiers(d->pScreen, f, n, m); }
static dri3_screen_info_rec dri3 = { .version = 2, .open_client = open_client, .pixmap_from_fds = from_fds, .fds_from_pixmap = fds_from, .get_formats = formats, .get_modifiers = modifiers, .get_drawable_modifiers = drawable_modifiers };

// ---- Present: a steady clock at the refresh rate of the phone ----
struct vblank { uint64_t id, msc; OsTimerPtr t; struct vblank *next; }; static struct vblank *waiting;
static RRCrtcPtr get_crtc(WindowPtr w) { rrScrPrivPtr r = rrGetScrPriv(w->drawable.pScreen); return r && r->numCrtcs ? r->crtcs[0] : 0; }
static int ust_msc(RRCrtcPtr c, uint64_t *ust, uint64_t *msc) { uint64_t n = now_us(); *msc = n / frame_us(); *ust = *msc * frame_us(); return Success; }
static CARD32 vblank_cb(OsTimerPtr t, CARD32 now, void *arg) {
    struct vblank *v = arg, **p; uint64_t f = frame_us(), n = now_us(); if (n / f < v->msc) return (v->msc * f - n) / 1000 + 1;
    for (p = &waiting; *p && *p != v; p = &(*p)->next); if (*p) *p = v->next; uint64_t id = v->id, m = n / f; TimerFree(v->t); free(v); present_event_notify(id, m * f, m); return 0;
}
static int queue_vblank(RRCrtcPtr c, uint64_t id, uint64_t msc) { struct vblank *v = calloc(1, sizeof *v); if (!v) return BadAlloc; uint64_t n = now_us(), at = msc * frame_us(); v->id = id; v->msc = msc; v->next = waiting; waiting = v; v->t = TimerSet(0, 0, at > n ? (at - n) / 1000 + 1 : 1, vblank_cb, v); return Success; }
static void abort_vblank(RRCrtcPtr c, uint64_t id, uint64_t msc) { for (struct vblank **p = &waiting; *p; p = &(*p)->next) if ((*p)->id == id) { struct vblank *v = *p; *p = v->next; TimerFree(v->t); free(v); return; } }
static void present_flush(WindowPtr w) {}
static present_screen_info_rec present = { .version = PRESENT_SCREEN_INFO_VERSION, .get_crtc = get_crtc, .get_ust_msc = ust_msc, .queue_vblank = queue_vblank, .abort_vblank = abort_vblank, .flush = present_flush, .capabilities = PresentCapabilityNone };

// ---- The screen ----
static int grow(int w, int h) { size_t s = (size_t)w * h * 4; if (s <= N.memsize) return 1; char *m = mmap(0, s, PROT_READ | PROT_WRITE, MAP_PRIVATE | MAP_ANONYMOUS, -1, 0); if (m == MAP_FAILED) return 0; if (N.mem) munmap(N.mem, N.memsize); N.mem = m; N.memsize = s; return 1; }
static Bool resize(ScrnInfoPtr s, int w, int h) {
    if (!grow(w, h)) return FALSE; s->virtualX = w; s->virtualY = h; s->displayWidth = w; ScreenPtr sc = s->pScreen;
    if (sc) { PixmapPtr p = sc->GetScreenPixmap(sc); sc->ModifyPixmapHeader(p, w, h, -1, -1, w * 4, N.mem); } return TRUE;
}
static const xf86CrtcConfigFuncsRec config = { resize };
static void c_dpms(xf86CrtcPtr c, int m) {}
static Bool c_mode(xf86CrtcPtr c, DisplayModePtr m, Rotation r, int x, int y) { c->mode = *m; c->x = x; c->y = y; c->rotation = r; return TRUE; }
static void c_gamma(xf86CrtcPtr c, CARD16 *r, CARD16 *g, CARD16 *b, int n) {}
static void c_cursor_at(xf86CrtcPtr c, int x, int y) { if (x == N.cur.x && y == N.cur.y) return; cursor_changed(); N.cur.x = x; N.cur.y = y; cursor_changed(); }
static void c_cursor_show(xf86CrtcPtr c) { if (!N.cur.on) { N.cur.on = 1; cursor_changed(); } }
static void c_cursor_hide(xf86CrtcPtr c) { cursor_changed(); N.cur.on = 0; }
static void c_cursor_load(xf86CrtcPtr c, CARD32 *img) {
    cursor_changed(); memcpy(N.cur.img, img, sizeof N.cur.img); BoxRec b = { CUR, CUR, 0, 0 };
    for (int y = 0; y < CUR; y++) for (int x = 0; x < CUR; x++) if (img[y * CUR + x] >> 24) { b.x1 = min(b.x1, x); b.x2 = max(b.x2, x + 1); b.y1 = min(b.y1, y); b.y2 = y + 1; }
    N.cur.box = b; cursor_changed();
}
static const xf86CrtcFuncsRec crtc = { .dpms = c_dpms, .set_mode_major = c_mode, .gamma_set = c_gamma, .set_cursor_position = c_cursor_at, .show_cursor = c_cursor_show, .hide_cursor = c_cursor_hide, .load_cursor_argb = c_cursor_load };
static void o_dpms(xf86OutputPtr o, int m) {}
static int o_valid(xf86OutputPtr o, DisplayModePtr m) { return MODE_OK; }
static xf86OutputStatus o_detect(xf86OutputPtr o) { return XF86OutputStatusConnected; }
static DisplayModePtr o_modes(xf86OutputPtr o) { DisplayModePtr m = xf86CVTMode(N.w, N.h, N.mhz / 1000.0, FALSE, FALSE); m->HDisplay = N.w; m->VDisplay = N.h; free((void *)m->name); m->name = 0; xf86SetModeDefaultName(m); m->type = M_T_DRIVER | M_T_PREFERRED; return m; }
static void o_destroy(xf86OutputPtr o) {}
static const xf86OutputFuncsRec output = { .dpms = o_dpms, .mode_valid = o_valid, .detect = o_detect, .get_modes = o_modes, .destroy = o_destroy };

static Bool pre_init(ScrnInfoPtr s, int flags) {
    if (flags & PROBE_DETECT) return TRUE; if (N.fd < 0 && !connect_app()) { xf86DrvMsg(s->scrnIndex, X_ERROR, "the app does not answer at " PATHNAME "\n"); return FALSE; }
    N.scrn = s; s->monitor = s->confScreen->monitor; rgb zero = { 0, 0, 0 }; Gamma g = { 0, 0, 0 };
    if (!xf86SetDepthBpp(s, 24, 24, 32, Support32bppFb) || !xf86SetWeight(s, zero, zero) || !xf86SetDefaultVisual(s, -1) || !xf86SetGamma(s, g)) return FALSE;
    RegionNull(&N.cur.changed); xf86CrtcConfigInit(s, &config); xf86CrtcSetSizeRange(s, 64, 64, 8192, 8192); xf86CrtcCreate(s, &crtc);
    xf86OutputPtr o = xf86OutputCreate(s, &output, "Phone"); o->possible_crtcs = 1; int dpi = monitorResolution > 0 ? monitorResolution : 160; o->mm_width = N.w * 254 / 10 / dpi; o->mm_height = N.h * 254 / 10 / dpi;
    if (!xf86InitialConfiguration(s, TRUE)) return FALSE; s->currentMode = s->modes; xf86SetDpi(s, 0, 0);
    return xf86LoadSubModule(s, "fb") != 0;
}
static Bool create_resources(ScreenPtr s) {
    s->CreateScreenResources = N.CreateScreenResources; if (!s->CreateScreenResources(s)) return FALSE; PixmapPtr p = s->GetScreenPixmap(s);
    s->ModifyPixmapHeader(p, N.scrn->virtualX, N.scrn->virtualY, -1, -1, N.scrn->virtualX * 4, N.mem);
    N.damage = DamageCreate(damaged, 0, DamageReportNonEmpty, TRUE, s, 0); DamageRegister(&p->drawable, N.damage); return TRUE;
}
static Bool close_screen(ScreenPtr s) { if (N.damage) { DamageDestroy(N.damage); N.damage = 0; } TimerFree(N.timer); N.timer = 0; N.armed = 0; xf86_cursors_fini(s); s->DestroyPixmap = N.DestroyPixmap; s->CloseScreen = N.CloseScreen; if (N.fd >= 0) RemoveNotifyFd(N.fd); return s->CloseScreen(s); }
static Bool save(ScreenPtr s, int m) { return TRUE; }
static Bool screen_init(ScreenPtr s, int argc, char **argv) {
    ScrnInfoPtr i = N.scrn; N.screen = s; i->displayWidth = i->virtualX; if (!grow(i->virtualX, i->virtualY)) return FALSE;
    miClearVisualTypes(); if (!miSetVisualTypes(24, TrueColorMask, i->rgbBits, TrueColor) || !miSetPixmapDepths()) return FALSE;
    if (!fbScreenInit(s, N.mem, i->virtualX, i->virtualY, i->xDpi, i->yDpi, i->displayWidth, 32)) return FALSE;
    for (int k = 0; k < s->numVisuals; k++) if ((s->visuals[k].class | DynamicClass) == DirectColor) { VisualPtr v = &s->visuals[k]; v->offsetRed = i->offset.red; v->offsetGreen = i->offset.green; v->offsetBlue = i->offset.blue; v->redMask = i->mask.red; v->greenMask = i->mask.green; v->blueMask = i->mask.blue; }
    fbPictureInit(s, 0, 0); xf86SetBlackWhitePixels(s); xf86SetBackingStore(s);
    if (!dixRegisterPrivateKey(&pkey, PRIVATE_PIXMAP, sizeof(struct imported))) return FALSE;
    N.CreateScreenResources = s->CreateScreenResources; s->CreateScreenResources = create_resources; N.DestroyPixmap = s->DestroyPixmap; s->DestroyPixmap = destroy_pixmap;
    miDCInitialize(s, xf86GetPointerScreenFuncs());
    if (!xf86_cursors_init(s, CUR, CUR, HARDWARE_CURSOR_SOURCE_MASK_INTERLEAVE_64 | HARDWARE_CURSOR_UPDATE_UNHIDDEN | HARDWARE_CURSOR_ARGB)) xf86DrvMsg(i->scrnIndex, X_WARNING, "X draws the pointer: it may flicker\n");
    s->SaveScreen = save; i->vtSema = TRUE;
    if (!xf86CrtcScreenInit(s) || !miCreateDefColormap(s)) return FALSE; N.CloseScreen = s->CloseScreen; s->CloseScreen = close_screen;
    if (!miSyncShmScreenInit(s) || !dri3_screen_init(s, &dri3) || !present_screen_init(s, &present)) xf86DrvMsg(i->scrnIndex, X_WARNING, "no DRI3 or Present\n");
    SetNotifyFd(N.fd, readable, X_NOTIFY_READ, 0); return xf86SetDesiredModes(i);
}
static Bool switch_mode(ScrnInfoPtr s, DisplayModePtr m) { return xf86SetSingleMode(s, m, RR_Rotate_0); }
static void adjust(ScrnInfoPtr s, int x, int y) {}
static Bool enter(ScrnInfoPtr s) { return TRUE; }
static void leave(ScrnInfoPtr s) {}
static const OptionInfoRec *options(int chip, int bus) { static const OptionInfoRec o[] = { { -1, 0, OPTV_NONE, { 0 }, FALSE } }; return o; }
static void identify(int f) { xf86Msg(X_INFO, "nixbox: the screen of the phone\n"); }
static Bool probe(DriverPtr d, int flags) {
    GDevPtr *g; int n = xf86MatchDevice("nixbox", &g); if (n <= 0) return FALSE; if (flags & PROBE_DETECT) return TRUE;
    ScrnInfoPtr s = xf86AllocateScreen(d, 0); xf86AddEntityToScreen(s, xf86ClaimNoSlot(d, 0, g[0], TRUE)); s->driverVersion = 1; s->driverName = "nixbox"; s->name = "nixbox"; s->Probe = probe; s->PreInit = pre_init; s->ScreenInit = screen_init; s->SwitchMode = switch_mode; s->AdjustFrame = adjust; s->EnterVT = enter; s->LeaveVT = leave; return TRUE;
}
static Bool func(ScrnInfoPtr s, xorgDriverFuncOp op, void *p) { if (op == GET_REQUIRED_HW_INTERFACES) { *(CARD32 *)p = HW_SKIP_CONSOLE; return TRUE; } return FALSE; }
static DriverRec video = { 1, "nixbox", identify, probe, options, 0, 0, func };
static void *setup(void *mod, void *opts, int *maj, int *min) { static int done; if (done) return (void *)1; done = 1; xf86AddDriver(&video, mod, HaveDriverFuncs); xf86AddInputDriver(&input, mod, 0); return (void *)1; }
static XF86ModuleVersionInfo version = { "nixbox", "NixBox", MODINFOSTRING1, MODINFOSTRING2, XORG_VERSION_CURRENT, 1, 0, 0, ABI_CLASS_VIDEODRV, ABI_VIDEODRV_VERSION, MOD_CLASS_NONE, { 0, 0, 0, 0 } };
_X_EXPORT XF86ModuleData nixboxModuleData = { &version, setup, 0 };
