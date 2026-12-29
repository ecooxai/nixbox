// The GPU for phones without a Qualcomm one: Linux programs send their OpenGL here (Mesa's virgl), and Android's own driver draws it.
// An ordinary Android program, started by the app; every client gets a process of its own. The start is what the NDK's crtbegin does.
#include <signal.h>
#include <stddef.h>
#include <stdio.h>
#include <string.h>
#include <sys/prctl.h>
#include <EGL/egl.h>
#include <EGL/eglext.h>
#include <GLES2/gl2.h>
int vtest_main(int argc, char **argv);
struct arrays { void (**pre)(void), (**init)(void), (**fini)(void); size_t n[2]; };
__attribute__((noreturn)) void __libc_init(void *raw, void (*onexit)(void), int (*main)(int, char **, char **), const struct arrays *);
int __cxa_atexit(void (*)(void *), void *, void *);
int atexit(void (*f)(void)) { return __cxa_atexit((void (*)(void *))(void *)f, 0, 0); }

/* --name: says who draws, and ends. This also shows whether the driver works at all without a window. */
static int name(void) {
    EGLDisplay d = eglGetDisplay(EGL_DEFAULT_DISPLAY); if (!eglInitialize(d, 0, 0) || !eglBindAPI(EGL_OPENGL_ES_API)) return 1;
    static const EGLint want[] = { EGL_RENDERABLE_TYPE, EGL_OPENGL_ES3_BIT_KHR, EGL_SURFACE_TYPE, EGL_PBUFFER_BIT, EGL_NONE }, es3[] = { EGL_CONTEXT_CLIENT_VERSION, 3, EGL_NONE };
    EGLConfig c; EGLint n = 0; if (!eglChooseConfig(d, want, &c, 1, &n) || !n) return 2;
    EGLContext x = eglCreateContext(d, c, EGL_NO_CONTEXT, es3); if (!x || !eglMakeCurrent(d, EGL_NO_SURFACE, EGL_NO_SURFACE, x)) return 3;
    const char *r = (const char *)glGetString(GL_RENDERER), *v = (const char *)glGetString(GL_VERSION); if (!r || !v) return 4;
    printf("\nGPU=%s\nGL=%s\n", r, v);   // marked: some drivers print lines of their own, as MediaTek's does
    return 0;
}
static int run(int argc, char **argv, char **env) {
    if (argc == 2 && !strcmp(argv[1], "--name")) return name();
    if (argc != 2) return 64;
    prctl(PR_SET_PDEATHSIG, SIGKILL);     // ends with the app
    char *a[] = { argv[0], "--use-egl-surfaceless", "--use-gles", "--socket-path", argv[1], 0 }; return vtest_main(5, a);
}
__attribute__((used)) static void begin(void *raw) { static const struct arrays none; __libc_init(raw, 0, run, &none); }
__asm__(".globl _start\n_start: mov x29, xzr\n mov x30, xzr\n mov x0, sp\n b begin\n");
