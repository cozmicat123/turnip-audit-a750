#include <stdio.h>
#include <stdint.h>
#include <time.h>
#include <dlfcn.h>

typedef void *EGLDisplay; typedef void *EGLConfig; typedef void *EGLContext; typedef void *EGLSurface;
typedef int32_t EGLint; typedef unsigned int EGLBoolean; typedef unsigned int EGLenum;
#define EGL_NO_DISPLAY ((EGLDisplay)0)
#define EGL_NO_CONTEXT ((EGLContext)0)
#define EGL_NO_SURFACE ((EGLSurface)0)
#define EGL_PLATFORM_SURFACELESS_MESA 0x31DD
#define EGL_OPENGL_API 0x30A2
#define EGL_NONE 0x3038
#define EGL_RENDERABLE_TYPE 0x3040
#define EGL_OPENGL_BIT 0x0008
#define EGL_CONTEXT_MAJOR_VERSION 0x3098
#define EGL_CONTEXT_MINOR_VERSION 0x3099
#define GL_VENDOR 0x1F00
#define GL_RENDERER 0x1F01
#define GL_VERSION 0x1F02
#define GL_COLOR_BUFFER_BIT 0x00004000
#define GL_TEXTURE_2D 0x0DE1
#define GL_RGBA8 0x8058
#define GL_RGBA 0x1908
#define GL_UNSIGNED_BYTE 0x1401
#define GL_FRAMEBUFFER 0x8D40
#define GL_READ_FRAMEBUFFER 0x8CA8
#define GL_DRAW_FRAMEBUFFER 0x8CA9
#define GL_COLOR_ATTACHMENT0 0x8CE0
#define GL_NEAREST 0x2600

static double now_ms(void) { struct timespec ts; clock_gettime(CLOCK_MONOTONIC, &ts); return ts.tv_sec*1e3 + ts.tv_nsec/1e6; }

int main(int argc, char **argv) {
    void *egl = dlopen(argv[1], RTLD_NOW | RTLD_GLOBAL);
    if (!egl) { printf("dlopen_egl_fail: %s\n", dlerror()); return 0; }
    void *(*gpa)(const char *) = dlsym(egl, "eglGetProcAddress");
    EGLDisplay (*getPlat)(EGLenum, void *, const EGLint *) = gpa ? gpa("eglGetPlatformDisplayEXT") : NULL;
    EGLBoolean (*init)(EGLDisplay, EGLint*, EGLint*) = dlsym(egl, "eglInitialize");
    EGLBoolean (*bindApi)(EGLenum) = dlsym(egl, "eglBindAPI");
    EGLBoolean (*choose)(EGLDisplay, const EGLint*, EGLConfig*, EGLint, EGLint*) = dlsym(egl, "eglChooseConfig");
    EGLContext (*createCtx)(EGLDisplay, EGLConfig, EGLContext, const EGLint*) = dlsym(egl, "eglCreateContext");
    EGLBoolean (*makeCur)(EGLDisplay, EGLSurface, EGLSurface, EGLContext) = dlsym(egl, "eglMakeCurrent");
    if (!getPlat || !init) { printf("egl_syms_missing\n"); return 0; }

    EGLDisplay dpy = getPlat(EGL_PLATFORM_SURFACELESS_MESA, NULL, NULL);
    EGLint maj = 0, min = 0;
    if (dpy == EGL_NO_DISPLAY || !init(dpy, &maj, &min)) { printf("egl_init_fail\n"); return 0; }
    bindApi(EGL_OPENGL_API);
    EGLint cfgAttr[] = { EGL_RENDERABLE_TYPE, EGL_OPENGL_BIT, EGL_NONE };
    EGLConfig cfg = 0; EGLint ncfg = 0;
    choose(dpy, cfgAttr, &cfg, 1, &ncfg);
    EGLint ctxAttr[] = { EGL_CONTEXT_MAJOR_VERSION, 3, EGL_CONTEXT_MINOR_VERSION, 3, EGL_NONE };
    EGLContext ctx = createCtx(dpy, ncfg ? cfg : NULL, EGL_NO_CONTEXT, ctxAttr);
    if (!ctx || !makeCur(dpy, EGL_NO_SURFACE, EGL_NO_SURFACE, ctx)) { printf("egl_ctx_fail ncfg=%d\n", ncfg); return 0; }

    const unsigned char *(*glGetString)(unsigned int) = gpa("glGetString");
    void (*glGenTextures)(int, unsigned int*) = gpa("glGenTextures");
    void (*glBindTexture)(unsigned int, unsigned int) = gpa("glBindTexture");
    void (*glTexImage2D)(unsigned int, int, int, int, int, int, unsigned int, unsigned int, const void*) = gpa("glTexImage2D");
    void (*glGenFramebuffers)(int, unsigned int*) = gpa("glGenFramebuffers");
    void (*glBindFramebuffer)(unsigned int, unsigned int) = gpa("glBindFramebuffer");
    void (*glFramebufferTexture2D)(unsigned int, unsigned int, unsigned int, unsigned int, int) = gpa("glFramebufferTexture2D");
    void (*glClearColor)(float, float, float, float) = gpa("glClearColor");
    void (*glClear)(unsigned int) = gpa("glClear");
    void (*glBlitFramebuffer)(int,int,int,int,int,int,int,int,unsigned int,unsigned int) = gpa("glBlitFramebuffer");
    void (*glFinish)(void) = gpa("glFinish");

    printf("GL_VENDOR=%s\nGL_RENDERER=%s\nGL_VERSION=%s\n",
           glGetString(GL_VENDOR), glGetString(GL_RENDERER), glGetString(GL_VERSION));

    unsigned int tex[2], fbo[2];
    glGenTextures(2, tex); glGenFramebuffers(2, fbo);
    for (int i = 0; i < 2; i++) {
        glBindTexture(GL_TEXTURE_2D, tex[i]);
        glTexImage2D(GL_TEXTURE_2D, 0, GL_RGBA8, 1024, 1024, 0, GL_RGBA, GL_UNSIGNED_BYTE, NULL);
        glBindFramebuffer(GL_FRAMEBUFFER, fbo[i]);
        glFramebufferTexture2D(GL_FRAMEBUFFER, GL_COLOR_ATTACHMENT0, GL_TEXTURE_2D, tex[i], 0);
    }
    glClearColor(0.2f, 0.4f, 0.6f, 1.0f);
    glBindFramebuffer(GL_FRAMEBUFFER, fbo[0]); glClear(GL_COLOR_BUFFER_BIT); glFinish();

    /* Warmup + measure 200x 1024x1024 FBO clear+blit */
    for (int w = 0; w < 20; w++) {
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, fbo[w & 1]); glClear(GL_COLOR_BUFFER_BIT);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, fbo[w & 1]); glBindFramebuffer(GL_DRAW_FRAMEBUFFER, fbo[(w+1) & 1]);
        glBlitFramebuffer(0,0,1024,1024,0,0,1024,1024,GL_COLOR_BUFFER_BIT,GL_NEAREST);
    }
    glFinish();
    double t0 = now_ms();
    for (int i = 0; i < 200; i++) {
        glBindFramebuffer(GL_DRAW_FRAMEBUFFER, fbo[i & 1]); glClear(GL_COLOR_BUFFER_BIT);
        glBindFramebuffer(GL_READ_FRAMEBUFFER, fbo[i & 1]); glBindFramebuffer(GL_DRAW_FRAMEBUFFER, fbo[(i+1) & 1]);
        glBlitFramebuffer(0,0,1024,1024,0,0,1024,1024,GL_COLOR_BUFFER_BIT,GL_NEAREST);
    }
    glFinish();
    printf("fbo1024_clear_blit_200=%.2fms\n", now_ms() - t0);
    return 0;
}
