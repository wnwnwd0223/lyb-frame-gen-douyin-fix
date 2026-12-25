#pragma once

#include <android/log.h>
#include <dlfcn.h>
#include <elf.h>
#include <errno.h>
#include <fcntl.h>
#include <poll.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <unistd.h>

// Minimal NDK/EGL/GLES2 definitions (no extra link dependencies!)
namespace live_bridge {

#ifndef LOGI
#define LB_LOGI(...) __android_log_print(ANDROID_LOG_INFO, "LybFgFix", __VA_ARGS__)
#define LB_LOGE(...) __android_log_print(ANDROID_LOG_ERROR, "LybFgFix", __VA_ARGS__)
#else
#define LB_LOGI(...) LOGI(__VA_ARGS__)
#define LB_LOGE(...) LOGE(__VA_ARGS__)
#endif

// Opaque NDK types
struct AImageReader;
struct AImage;
struct AHardwareBuffer;
struct ANativeWindow;

struct AImageCropRect {
    int32_t left;
    int32_t top;
    int32_t right;
    int32_t bottom;
};

struct AImageReader_ImageListener {
    void *context;
    void (*onImageAvailable)(void *context, AImageReader *reader);
};

struct AHardwareBuffer_Desc {
    uint32_t width;
    uint32_t height;
    uint32_t layers;
    uint32_t format;
    uint64_t usage;
    uint32_t stride;
    uint32_t rfu0;
    uint64_t rfu1;
};

static constexpr int32_t AIMAGE_FORMAT_PRIVATE_VAL = 0x22;
static constexpr uint64_t AHARDWAREBUFFER_USAGE_GPU_SAMPLED = 0x100ULL;
static constexpr int32_t WINDOW_FMT_RGBA_8888 = 1;
static constexpr int32_t NW_Q_WIDTH = 0;
static constexpr int32_t NW_Q_HEIGHT = 1;
static constexpr int32_t NW_Q_CONSUMER_USAGE = 10;
static constexpr int32_t GRALLOC_HWC = 0x00000800;

// EGL / GLES2 types & constants
using EGLDisplay = void *;
using EGLConfig = void *;
using EGLSurface = void *;
using EGLContext = void *;
using EGLImageKHR = void *;
using EGLSyncKHR = void *;
using EGLClientBuffer = void *;
using EGLBoolean = unsigned int;
using EGLint = int32_t;
using EGLenum = unsigned int;
using EGLTimeKHR = uint64_t;
using GLuint = unsigned int;
using GLint = int32_t;
using GLenum = unsigned int;
using GLsizei = int32_t;
using GLboolean = unsigned char;
using GLchar = char;
using GLfloat = float;

static constexpr EGLDisplay kNoDisplay = nullptr;
static constexpr EGLSurface kNoSurface = nullptr;
static constexpr EGLContext kNoContext = nullptr;
static constexpr EGLImageKHR kNoImage = nullptr;
static constexpr EGLSyncKHR kNoSync = nullptr;

static constexpr EGLint kEglNone = 0x3038;
static constexpr EGLint kEglRedSize = 0x3024;
static constexpr EGLint kEglGreenSize = 0x3023;
static constexpr EGLint kEglBlueSize = 0x3022;
static constexpr EGLint kEglAlphaSize = 0x3021;
static constexpr EGLint kEglSurfaceType = 0x3033;
static constexpr EGLint kEglWindowBit = 0x0004;
static constexpr EGLint kEglRenderableType = 0x3040;
static constexpr EGLint kEglOpenglEs2Bit = 0x0004;
static constexpr EGLint kEglContextClientVersion = 0x3098;
static constexpr EGLint kEglWidth = 0x3057;
static constexpr EGLint kEglHeight = 0x3056;
static constexpr EGLenum kEglNativeBufferAndroid = 0x3140;
static constexpr EGLint kEglImagePreservedKhr = 0x30D2;
static constexpr EGLenum kEglSyncNativeFenceAndroid = 0x3144;
static constexpr EGLint kEglSyncNativeFenceFdAndroid = 0x3145;
static constexpr EGLint kEglNoNativeFenceFd = -1;

static constexpr GLenum kGlVertexShader = 0x8B31;
static constexpr GLenum kGlFragmentShader = 0x8B30;
static constexpr GLenum kGlCompileStatus = 0x8B81;
static constexpr GLenum kGlLinkStatus = 0x8B82;
static constexpr GLenum kGlTextureExternalOes = 0x8D65;
static constexpr GLenum kGlTexture2D = 0x0DE1;
static constexpr GLenum kGlTexture0 = 0x84C0;
static constexpr GLenum kGlTextureMinFilter = 0x2801;
static constexpr GLenum kGlTextureMagFilter = 0x2800;
static constexpr GLenum kGlTextureWrapS = 0x2802;
static constexpr GLenum kGlTextureWrapT = 0x2803;
static constexpr GLint kGlLinear = 0x2601;
static constexpr GLint kGlClampToEdge = 0x812F;
static constexpr GLenum kGlFloat = 0x1406;
static constexpr GLenum kGlTriangleStrip = 0x0005;
static constexpr GLenum kGlColorBufferBit = 0x00004000;
static constexpr GLenum kGlRgba = 0x1908;
static constexpr GLenum kGlRgb = 0x1907;
static constexpr GLenum kGlUnsignedByte = 0x1401;
static constexpr GLenum kGlUnsignedShort565 = 0x8363;
static constexpr GLenum kGlUnpackAlignment = 0x0CF5;

// Dynamically resolved NDK / EGL / GLES2 APIs
struct Api {
    bool ready = false;
    // libmediandk.so
    int32_t (*ir_new_with_usage)(int32_t w, int32_t h, int32_t fmt, uint64_t usage, int32_t maxImages, AImageReader **out) = nullptr;
    int32_t (*ir_get_window)(AImageReader *r, ANativeWindow **out) = nullptr;
    int32_t (*ir_set_listener)(AImageReader *r, AImageReader_ImageListener *l) = nullptr;
    int32_t (*ir_acquire_latest_async)(AImageReader *r, AImage **out, int *fenceFd) = nullptr;
    int32_t (*ir_acquire_latest)(AImageReader *r, AImage **out) = nullptr;
    void (*ir_delete)(AImageReader *r) = nullptr;
    int32_t (*img_get_ahb)(const AImage *img, AHardwareBuffer **out) = nullptr;
    int32_t (*img_get_crop)(const AImage *img, AImageCropRect *out) = nullptr;
    void (*img_delete_async)(AImage *img, int releaseFenceFd) = nullptr;
    void (*img_delete)(AImage *img) = nullptr;

    // libnativewindow.so / libandroid.so
    void (*nw_acquire)(ANativeWindow *w) = nullptr;
    void (*nw_release)(ANativeWindow *w) = nullptr;
    int32_t (*nw_set_geom)(ANativeWindow *w, int32_t width, int32_t height, int32_t format) = nullptr;
    void (*ahb_describe)(const AHardwareBuffer *buf, AHardwareBuffer_Desc *out) = nullptr;

    // libEGL.so (public symbols -> go through lybfghook/our router!)
    EGLDisplay (*egl_get_display)(void *) = nullptr;
    EGLBoolean (*egl_initialize)(EGLDisplay, EGLint *, EGLint *) = nullptr;
    EGLBoolean (*egl_choose_config)(EGLDisplay, const EGLint *, EGLConfig *, EGLint, EGLint *) = nullptr;
    EGLContext (*egl_create_context)(EGLDisplay, EGLConfig, EGLContext, const EGLint *) = nullptr;
    EGLBoolean (*egl_destroy_context)(EGLDisplay, EGLContext) = nullptr;
    EGLSurface (*egl_create_window_surface)(EGLDisplay, EGLConfig, void *, const EGLint *) = nullptr;
    EGLBoolean (*egl_destroy_surface)(EGLDisplay, EGLSurface) = nullptr;
    EGLBoolean (*egl_make_current)(EGLDisplay, EGLSurface, EGLSurface, EGLContext) = nullptr;
    EGLBoolean (*egl_swap_buffers)(EGLDisplay, EGLSurface) = nullptr;
    EGLBoolean (*egl_query_surface)(EGLDisplay, EGLSurface, EGLint, EGLint *) = nullptr;
    void *(*egl_get_proc_address)(const char *) = nullptr;

    // EGL extensions
    EGLClientBuffer (*egl_get_native_client_buffer)(const AHardwareBuffer *) = nullptr;
    EGLImageKHR (*egl_create_image)(EGLDisplay, EGLContext, EGLenum, EGLClientBuffer, const EGLint *) = nullptr;
    EGLBoolean (*egl_destroy_image)(EGLDisplay, EGLImageKHR) = nullptr;
    EGLSyncKHR (*egl_create_sync)(EGLDisplay, EGLenum, const EGLint *) = nullptr;
    EGLBoolean (*egl_destroy_sync)(EGLDisplay, EGLSyncKHR) = nullptr;
    EGLint (*egl_wait_sync)(EGLDisplay, EGLSyncKHR, EGLint) = nullptr;
    EGLint (*egl_dup_fence)(EGLDisplay, EGLSyncKHR) = nullptr;

    // libGLESv2.so
    GLuint (*gl_create_shader)(GLenum) = nullptr;
    void (*gl_shader_source)(GLuint, GLsizei, const GLchar *const *, const GLint *) = nullptr;
    void (*gl_compile_shader)(GLuint) = nullptr;
    void (*gl_get_shaderiv)(GLuint, GLenum, GLint *) = nullptr;
    void (*gl_delete_shader)(GLuint) = nullptr;
    GLuint (*gl_create_program)() = nullptr;
    void (*gl_attach_shader)(GLuint, GLuint) = nullptr;
    void (*gl_link_program)(GLuint) = nullptr;
    void (*gl_get_programiv)(GLuint, GLenum, GLint *) = nullptr;
    void (*gl_delete_program)(GLuint) = nullptr;
    void (*gl_use_program)(GLuint) = nullptr;
    GLint (*gl_get_attrib_location)(GLuint, const GLchar *) = nullptr;
    GLint (*gl_get_uniform_location)(GLuint, const GLchar *) = nullptr;
    void (*gl_uniform1i)(GLint, GLint) = nullptr;
    void (*gl_gen_textures)(GLsizei, GLuint *) = nullptr;
    void (*gl_delete_textures)(GLsizei, const GLuint *) = nullptr;
    void (*gl_active_texture)(GLenum) = nullptr;
    void (*gl_bind_texture)(GLenum, GLuint) = nullptr;
    void (*gl_tex_parameteri)(GLenum, GLenum, GLint) = nullptr;
    void (*gl_viewport)(GLint, GLint, GLsizei, GLsizei) = nullptr;
    void (*gl_clear_color)(GLfloat, GLfloat, GLfloat, GLfloat) = nullptr;
    void (*gl_clear)(GLenum) = nullptr;
    void (*gl_enable_vertex_attrib_array)(GLuint) = nullptr;
    void (*gl_vertex_attrib_pointer)(GLuint, GLint, GLenum, GLboolean, GLsizei, const void *) = nullptr;
    void (*gl_draw_arrays)(GLenum, GLint, GLsizei) = nullptr;
    void (*gl_flush)() = nullptr;
    void (*gl_finish)() = nullptr;
    void (*gl_egl_image_target_tex2d)(GLenum, EGLImageKHR) = nullptr;
    void (*gl_tex_image_2d)(GLenum, GLint, GLint, GLsizei, GLsizei, GLint, GLenum, GLenum, const void *) = nullptr;
    void (*gl_tex_sub_image_2d)(GLenum, GLint, GLint, GLint, GLsizei, GLsizei, GLenum, GLenum, const void *) = nullptr;
    void (*gl_pixel_storei)(GLenum, GLint) = nullptr;
};

static Api g_api;

static bool init_apis() {
    if (g_api.ready) return true;

    void *mndk = dlopen("libmediandk.so", RTLD_NOW);
    void *nw = dlopen("libnativewindow.so", RTLD_NOW);
    void *la = dlopen("libandroid.so", RTLD_NOW);
    void *egl = dlopen("libEGL.so", RTLD_NOW);
    void *gles = dlopen("libGLESv2.so", RTLD_NOW);
    if (!mndk || !egl || !gles || (!nw && !la)) {
        LB_LOGE("LiveBridge: dlopen failed mndk=%p nw=%p la=%p egl=%p gles=%p", mndk, nw, la, egl, gles);
        return false;
    }

#define LOAD_SYM(lib, field, name) g_api.field = reinterpret_cast<decltype(g_api.field)>(dlsym(lib, name))
    LOAD_SYM(mndk, ir_new_with_usage, "AImageReader_newWithUsage");
    LOAD_SYM(mndk, ir_get_window, "AImageReader_getWindow");
    LOAD_SYM(mndk, ir_set_listener, "AImageReader_setImageListener");
    LOAD_SYM(mndk, ir_acquire_latest_async, "AImageReader_acquireLatestImageAsync");
    LOAD_SYM(mndk, ir_acquire_latest, "AImageReader_acquireLatestImage");
    LOAD_SYM(mndk, ir_delete, "AImageReader_delete");
    LOAD_SYM(mndk, img_get_ahb, "AImage_getHardwareBuffer");
    LOAD_SYM(mndk, img_get_crop, "AImage_getCropRect");
    LOAD_SYM(mndk, img_delete_async, "AImage_deleteAsync");
    LOAD_SYM(mndk, img_delete, "AImage_delete");

    void *nwlib = nw ? nw : la;
    LOAD_SYM(nwlib, nw_acquire, "ANativeWindow_acquire");
    LOAD_SYM(nwlib, nw_release, "ANativeWindow_release");
    LOAD_SYM(nwlib, nw_set_geom, "ANativeWindow_setBuffersGeometry");
    LOAD_SYM(nwlib, ahb_describe, "AHardwareBuffer_describe");
    if (!g_api.nw_acquire && la) LOAD_SYM(la, nw_acquire, "ANativeWindow_acquire");
    if (!g_api.nw_release && la) LOAD_SYM(la, nw_release, "ANativeWindow_release");
    if (!g_api.nw_set_geom && la) LOAD_SYM(la, nw_set_geom, "ANativeWindow_setBuffersGeometry");
    if (!g_api.ahb_describe && la) LOAD_SYM(la, ahb_describe, "AHardwareBuffer_describe");

    LOAD_SYM(egl, egl_get_display, "eglGetDisplay");
    LOAD_SYM(egl, egl_initialize, "eglInitialize");
    LOAD_SYM(egl, egl_choose_config, "eglChooseConfig");
    LOAD_SYM(egl, egl_create_context, "eglCreateContext");
    LOAD_SYM(egl, egl_destroy_context, "eglDestroyContext");
    LOAD_SYM(egl, egl_create_window_surface, "eglCreateWindowSurface");
    LOAD_SYM(egl, egl_destroy_surface, "eglDestroySurface");
    LOAD_SYM(egl, egl_make_current, "eglMakeCurrent");
    LOAD_SYM(egl, egl_swap_buffers, "eglSwapBuffers");
    LOAD_SYM(egl, egl_query_surface, "eglQuerySurface");
    LOAD_SYM(egl, egl_get_proc_address, "eglGetProcAddress");

    if (g_api.egl_get_proc_address) {
        g_api.egl_get_native_client_buffer = reinterpret_cast<decltype(g_api.egl_get_native_client_buffer)>(
            g_api.egl_get_proc_address("eglGetNativeClientBufferANDROID"));
        g_api.egl_create_image = reinterpret_cast<decltype(g_api.egl_create_image)>(
            g_api.egl_get_proc_address("eglCreateImageKHR"));
        g_api.egl_destroy_image = reinterpret_cast<decltype(g_api.egl_destroy_image)>(
            g_api.egl_get_proc_address("eglDestroyImageKHR"));
        g_api.egl_create_sync = reinterpret_cast<decltype(g_api.egl_create_sync)>(
            g_api.egl_get_proc_address("eglCreateSyncKHR"));
        g_api.egl_destroy_sync = reinterpret_cast<decltype(g_api.egl_destroy_sync)>(
            g_api.egl_get_proc_address("eglDestroySyncKHR"));
        g_api.egl_wait_sync = reinterpret_cast<decltype(g_api.egl_wait_sync)>(
            g_api.egl_get_proc_address("eglWaitSyncKHR"));
        g_api.egl_dup_fence = reinterpret_cast<decltype(g_api.egl_dup_fence)>(
            g_api.egl_get_proc_address("eglDupNativeFenceFDANDROID"));
        g_api.gl_egl_image_target_tex2d = reinterpret_cast<decltype(g_api.gl_egl_image_target_tex2d)>(
            g_api.egl_get_proc_address("glEGLImageTargetTexture2DOES"));
    }

    LOAD_SYM(gles, gl_create_shader, "glCreateShader");
    LOAD_SYM(gles, gl_shader_source, "glShaderSource");
    LOAD_SYM(gles, gl_compile_shader, "glCompileShader");
    LOAD_SYM(gles, gl_get_shaderiv, "glGetShaderiv");
    LOAD_SYM(gles, gl_delete_shader, "glDeleteShader");
    LOAD_SYM(gles, gl_create_program, "glCreateProgram");
    LOAD_SYM(gles, gl_attach_shader, "glAttachShader");
    LOAD_SYM(gles, gl_link_program, "glLinkProgram");
    LOAD_SYM(gles, gl_get_programiv, "glGetProgramiv");
    LOAD_SYM(gles, gl_delete_program, "glDeleteProgram");
    LOAD_SYM(gles, gl_use_program, "glUseProgram");
    LOAD_SYM(gles, gl_get_attrib_location, "glGetAttribLocation");
    LOAD_SYM(gles, gl_get_uniform_location, "glGetUniformLocation");
    LOAD_SYM(gles, gl_uniform1i, "glUniform1i");
    LOAD_SYM(gles, gl_gen_textures, "glGenTextures");
    LOAD_SYM(gles, gl_delete_textures, "glDeleteTextures");
    LOAD_SYM(gles, gl_active_texture, "glActiveTexture");
    LOAD_SYM(gles, gl_bind_texture, "glBindTexture");
    LOAD_SYM(gles, gl_tex_parameteri, "glTexParameteri");
    LOAD_SYM(gles, gl_viewport, "glViewport");
    LOAD_SYM(gles, gl_clear_color, "glClearColor");
    LOAD_SYM(gles, gl_clear, "glClear");
    LOAD_SYM(gles, gl_enable_vertex_attrib_array, "glEnableVertexAttribArray");
    LOAD_SYM(gles, gl_vertex_attrib_pointer, "glVertexAttribPointer");
    LOAD_SYM(gles, gl_draw_arrays, "glDrawArrays");
    LOAD_SYM(gles, gl_flush, "glFlush");
    LOAD_SYM(gles, gl_finish, "glFinish");
    LOAD_SYM(gles, gl_tex_image_2d, "glTexImage2D");
    LOAD_SYM(gles, gl_tex_sub_image_2d, "glTexSubImage2D");
    LOAD_SYM(gles, gl_pixel_storei, "glPixelStorei");
#undef LOAD_SYM

    if (!g_api.ir_new_with_usage || !g_api.ir_get_window || !g_api.ir_set_listener ||
        (!g_api.ir_acquire_latest_async && !g_api.ir_acquire_latest) || !g_api.ir_delete ||
        !g_api.img_get_ahb || !g_api.img_delete || !g_api.nw_acquire || !g_api.nw_release ||
        !g_api.ahb_describe || !g_api.egl_get_display || !g_api.egl_create_window_surface ||
        !g_api.egl_swap_buffers || !g_api.egl_get_native_client_buffer || !g_api.egl_create_image ||
        !g_api.egl_destroy_image || !g_api.gl_egl_image_target_tex2d || !g_api.gl_draw_arrays) {
        LB_LOGE("LiveBridge: missing critical symbols!");
        return false;
    }

    g_api.ready = true;
    LB_LOGI("LiveBridge: all NDK/EGL/GLES2 APIs resolved");
    return true;
}

static bool query_anw_int(void *win, int what, int *out) {
    if (!win || !out) return false;
    using QueryFn = int (*)(const void *, int, int *);
    QueryFn fn = *(QueryFn *)((const uint8_t *)win + 0x90);
    if (!fn) return false;
    int val = 0;
    if (fn(win, what, &val) != 0) return false;
    *out = val;
    return true;
}

static bool g_allow_late_setsurf_bridge = false;
static bool g_check_tg_off = false;
static bool g_check_dyn_off = false;

static bool is_live_bridge_enabled() {
    struct stat st;
    if (stat("/data/local/tmp/lybfg_fix.off", &st) == 0) return false;
    if (stat("/data/local/tmp/lybfg_live.off", &st) == 0) return false;
    if (g_check_tg_off && stat("/data/local/tmp/lybfg_tg.off", &st) == 0) return false;
    if (g_check_dyn_off && stat("/data/local/tmp/lybfg_dyn.off", &st) == 0) return false;
    return true;
}

static GLuint compile_shader(GLenum type, const char *src) {
    GLuint s = g_api.gl_create_shader(type);
    if (!s) return 0;
    g_api.gl_shader_source(s, 1, &src, nullptr);
    g_api.gl_compile_shader(s);
    GLint ok = 0;
    g_api.gl_get_shaderiv(s, kGlCompileStatus, &ok);
    if (!ok) {
        g_api.gl_delete_shader(s);
        return 0;
    }
    return s;
}

struct Bridge {
    void *codec = nullptr;
    AImageReader *reader = nullptr;
    ANativeWindow *proxy_win = nullptr;

    pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
    pthread_cond_t cond = PTHREAD_COND_INITIALIZER;
    ANativeWindow *real_win = nullptr;
    ANativeWindow *pending_win = nullptr;
    bool surface_changed = false;
    bool stop_flag = false;
    uint64_t rendered_frames = 0;
    bool thread_started = false;
    pthread_t gl_tid{};
};

static uint64_t mono_ms() {
    struct timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)(ts.tv_nsec / 1000000L);
}

static void wait_cond_ms(pthread_cond_t *cond, pthread_mutex_t *lock, long ms) {
    struct timespec ts{};
    clock_gettime(CLOCK_REALTIME, &ts);
    ts.tv_nsec += ms * 1000000L;
    if (ts.tv_nsec >= 1000000000L) {
        ts.tv_sec += ts.tv_nsec / 1000000000L;
        ts.tv_nsec %= 1000000000L;
    }
    pthread_cond_timedwait(cond, lock, &ts);
}

static void *bridge_gl_thread(void *arg) {
    auto *b = reinterpret_cast<Bridge *>(arg);

    EGLDisplay dpy = g_api.egl_get_display(nullptr);
    if (dpy == kNoDisplay || !g_api.egl_initialize(dpy, nullptr, nullptr)) {
        LB_LOGE("LiveBridge: eglInitialize failed");
        return nullptr;
    }

    const EGLint cfg_attrs[] = {
        kEglSurfaceType, kEglWindowBit,
        kEglRenderableType, kEglOpenglEs2Bit,
        kEglRedSize, 8,
        kEglGreenSize, 8,
        kEglBlueSize, 8,
        kEglAlphaSize, 0,
        kEglNone
    };
    EGLConfig cfg = nullptr;
    EGLint num_cfg = 0;
    if (!g_api.egl_choose_config(dpy, cfg_attrs, &cfg, 1, &num_cfg) || num_cfg < 1) {
        LB_LOGE("LiveBridge: eglChooseConfig failed");
        return nullptr;
    }

    const EGLint ctx_attrs[] = {kEglContextClientVersion, 2, kEglNone};
    EGLContext ctx = g_api.egl_create_context(dpy, cfg, kNoContext, ctx_attrs);
    if (ctx == kNoContext) {
        LB_LOGE("LiveBridge: eglCreateContext failed");
        return nullptr;
    }

    pthread_mutex_lock(&b->lock);
    ANativeWindow *cur_win = b->real_win;
    pthread_mutex_unlock(&b->lock);

    EGLSurface surf = cur_win ? g_api.egl_create_window_surface(dpy, cfg, cur_win, nullptr) : kNoSurface;
    if (surf == kNoSurface || !g_api.egl_make_current(dpy, surf, surf, ctx)) {
        LB_LOGE("LiveBridge: initial eglCreateWindowSurface/MakeCurrent failed win=%p surf=%p", cur_win, surf);
        if (surf != kNoSurface) g_api.egl_destroy_surface(dpy, surf);
        g_api.egl_destroy_context(dpy, ctx);
        return nullptr;
    }

    static const char *kVs =
        "attribute vec2 aPos;\n"
        "attribute vec2 aTex;\n"
        "varying vec2 vTex;\n"
        "void main() {\n"
        "  gl_Position = vec4(aPos, 0.0, 1.0);\n"
        "  vTex = aTex;\n"
        "}\n";
    static const char *kFs =
        "#extension GL_OES_EGL_image_external : require\n"
        "precision mediump float;\n"
        "varying vec2 vTex;\n"
        "uniform samplerExternalOES uTex;\n"
        "void main() {\n"
        "  gl_FragColor = texture2D(uTex, vTex);\n"
        "}\n";

    GLuint vs = compile_shader(kGlVertexShader, kVs);
    GLuint fs = compile_shader(kGlFragmentShader, kFs);
    GLuint prog = g_api.gl_create_program();
    g_api.gl_attach_shader(prog, vs);
    g_api.gl_attach_shader(prog, fs);
    g_api.gl_link_program(prog);
    g_api.gl_delete_shader(vs);
    g_api.gl_delete_shader(fs);

    GLint linked = 0;
    g_api.gl_get_programiv(prog, kGlLinkStatus, &linked);
    if (!linked) {
        LB_LOGE("LiveBridge: shader link failed");
        g_api.gl_delete_program(prog);
        g_api.egl_make_current(dpy, kNoSurface, kNoSurface, kNoContext);
        g_api.egl_destroy_surface(dpy, surf);
        g_api.egl_destroy_context(dpy, ctx);
        return nullptr;
    }

    GLint a_pos = g_api.gl_get_attrib_location(prog, "aPos");
    GLint a_tex = g_api.gl_get_attrib_location(prog, "aTex");
    GLint u_tex = g_api.gl_get_uniform_location(prog, "uTex");

    GLuint tex_id = 0;
    g_api.gl_gen_textures(1, &tex_id);
    g_api.gl_bind_texture(kGlTextureExternalOes, tex_id);
    g_api.gl_tex_parameteri(kGlTextureExternalOes, kGlTextureMinFilter, kGlLinear);
    g_api.gl_tex_parameteri(kGlTextureExternalOes, kGlTextureMagFilter, kGlLinear);
    g_api.gl_tex_parameteri(kGlTextureExternalOes, kGlTextureWrapS, kGlClampToEdge);
    g_api.gl_tex_parameteri(kGlTextureExternalOes, kGlTextureWrapT, kGlClampToEdge);
    g_api.gl_bind_texture(kGlTextureExternalOes, 0);

    static const GLfloat kQuadPos[8] = {
        -1.0f, -1.0f,
         1.0f, -1.0f,
        -1.0f,  1.0f,
         1.0f,  1.0f
    };

    int last_geom_w = 0, last_geom_h = 0;
    int idle_polls = 0;
    uint64_t last_frame_ms = 0;
    float ema_interval_ms = 0.0f;
    uint64_t total_empty_polls = 0;
    uint64_t stat_frames_base = 0;
    LB_LOGI("LiveBridge: GL worker ready codec=%p win=%p surf=%p", b->codec, cur_win, surf);

    // Smart adaptive poll loop (immune to Android 17 libmediandk __cfi_slowpath crash):
    // - After a frame arrives, sleep ~55% of the estimated frame interval (clamped 4..20ms)
    //   so wakeups drop ~50% while keeping capture latency ~1.5ms.
    // - When paused/buffering (>250ms / >2s idle), back off to 16ms / 80ms to save power.
    while (true) {
        uint64_t loop_now = mono_ms();
        long wait_ms = 0;
        if (surf == kNoSurface) {
            wait_ms = 20;
        } else if (idle_polls == 0) {
            if (last_frame_ms > 0 && ema_interval_ms >= 14.0f && b->rendered_frames >= 5) {
                uint64_t since = (loop_now >= last_frame_ms) ? (loop_now - last_frame_ms) : 0;
                long target = (long)(ema_interval_ms * 0.55f);
                if (target > 20) target = 20;
                if (target < 4) target = 4;
                if ((long)since < target) {
                    wait_ms = target - (long)since;
                }
            }
        } else {
            uint64_t idle_ms = (last_frame_ms > 0 && loop_now >= last_frame_ms)
                ? (loop_now - last_frame_ms)
                : (uint64_t)idle_polls * 4ULL;
            if (idle_ms > 2000ULL) {
                wait_ms = 80;
            } else if (idle_ms > 250ULL) {
                wait_ms = 16;
            } else {
                wait_ms = 3;
            }
        }

        pthread_mutex_lock(&b->lock);
        if (!b->stop_flag && !b->surface_changed && wait_ms > 0) {
            wait_cond_ms(&b->cond, &b->lock, wait_ms);
        }
        bool do_stop = b->stop_flag;
        bool do_swap_win = b->surface_changed;
        ANativeWindow *next_win = nullptr;
        if (do_swap_win) {
            next_win = b->pending_win;
            b->pending_win = nullptr;
            b->surface_changed = false;
        }
        pthread_mutex_unlock(&b->lock);

        if (do_stop) break;

        if (do_swap_win) {
            g_api.egl_make_current(dpy, kNoSurface, kNoSurface, kNoContext);
            if (surf != kNoSurface) {
                g_api.egl_destroy_surface(dpy, surf);
                surf = kNoSurface;
            }
            if (cur_win) {
                g_api.nw_release(cur_win);
                cur_win = nullptr;
            }
            cur_win = next_win;
            last_geom_w = last_geom_h = 0;
            if (cur_win) {
                surf = g_api.egl_create_window_surface(dpy, cfg, cur_win, nullptr);
                if (surf == kNoSurface || !g_api.egl_make_current(dpy, surf, surf, ctx)) {
                    LB_LOGE("LiveBridge: setSurface recreate failed win=%p surf=%p", cur_win, surf);
                    if (surf != kNoSurface) {
                        g_api.egl_destroy_surface(dpy, surf);
                        surf = kNoSurface;
                    }
                } else {
                    LB_LOGI("LiveBridge: switched target surface win=%p surf=%p", cur_win, surf);
                }
            }
        }

        if (surf == kNoSurface || !b->reader) continue;

        AImage *img = nullptr;
        int acq_fence = -1;
        int32_t rc = -1;
        if (g_api.ir_acquire_latest_async) {
            rc = g_api.ir_acquire_latest_async(b->reader, &img, &acq_fence);
        } else {
            rc = g_api.ir_acquire_latest(b->reader, &img);
        }
        if (rc != 0 || !img) {
            if (acq_fence >= 0) close(acq_fence);
            if (idle_polls < 10000) idle_polls++;
            total_empty_polls++;
            continue;
        }
        uint64_t got_ms = mono_ms();
        if (last_frame_ms > 0 && got_ms >= last_frame_ms) {
            uint64_t dt = got_ms - last_frame_ms;
            if (dt >= 8 && dt <= 120) {
                ema_interval_ms = (ema_interval_ms < 1.0f)
                    ? (float)dt
                    : (ema_interval_ms * 0.75f + (float)dt * 0.25f);
            }
        }
        last_frame_ms = got_ms;
        idle_polls = 0;

        // Wait for decoder fence before GPU samples AHardwareBuffer
        if (acq_fence >= 0) {
            bool gpu_waited = false;
            if (g_api.egl_create_sync && g_api.egl_wait_sync && g_api.egl_destroy_sync) {
                const EGLint sync_attrs[] = {kEglSyncNativeFenceFdAndroid, acq_fence, kEglNone};
                EGLSyncKHR sync = g_api.egl_create_sync(dpy, kEglSyncNativeFenceAndroid, sync_attrs);
                if (sync != kNoSync) {
                    // eglCreateSyncKHR took ownership of acq_fence
                    acq_fence = -1;
                    g_api.egl_wait_sync(dpy, sync, 0);
                    g_api.egl_destroy_sync(dpy, sync);
                    gpu_waited = true;
                }
            }
            if (!gpu_waited && acq_fence >= 0) {
                struct pollfd pfd{acq_fence, POLLIN, 0};
                poll(&pfd, 1, 50);
                close(acq_fence);
                acq_fence = -1;
            }
        }

        AHardwareBuffer *ahb = nullptr;
        if (g_api.img_get_ahb(img, &ahb) != 0 || !ahb) {
            g_api.img_delete(img);
            continue;
        }

        AHardwareBuffer_Desc desc{};
        g_api.ahb_describe(ahb, &desc);
        AImageCropRect crop{0, 0, (int32_t)desc.width, (int32_t)desc.height};
        if (g_api.img_get_crop) {
            AImageCropRect cr{};
            if (g_api.img_get_crop(img, &cr) == 0 && cr.right > cr.left && cr.bottom > cr.top) {
                crop = cr;
            }
        }
        int32_t cw = crop.right - crop.left;
        int32_t ch = crop.bottom - crop.top;

        // Match output RGBA buffer geometry to decoded video resolution (saves 4x GPU & lets HWC scale!)
        if (cur_win && g_api.nw_set_geom && cw > 0 && ch > 0 && (cw != last_geom_w || ch != last_geom_h)) {
            g_api.nw_set_geom(cur_win, cw, ch, WINDOW_FMT_RGBA_8888);
            last_geom_w = cw;
            last_geom_h = ch;
            LB_LOGI("LiveBridge: setBuffersGeometry %dx%d (buf %ux%u) codec=%p",
                    cw, ch, desc.width, desc.height, b->codec);
        }

        EGLClientBuffer cbuf = g_api.egl_get_native_client_buffer(ahb);
        const EGLint img_attrs[] = {kEglImagePreservedKhr, 1, kEglNone};
        EGLImageKHR egl_img = cbuf ? g_api.egl_create_image(dpy, kNoContext, kEglNativeBufferAndroid, cbuf, img_attrs) : kNoImage;
        if (egl_img == kNoImage) {
            g_api.img_delete(img);
            continue;
        }

        EGLint sw = cw > 0 ? cw : (EGLint)desc.width;
        EGLint sh = ch > 0 ? ch : (EGLint)desc.height;
        if (g_api.egl_query_surface) {
            EGLint qw = 0, qh = 0;
            if (g_api.egl_query_surface(dpy, surf, kEglWidth, &qw) && qw > 0) sw = qw;
            if (g_api.egl_query_surface(dpy, surf, kEglHeight, &qh) && qh > 0) sh = qh;
        }

        float inv_w = desc.width > 0 ? (1.0f / (float)desc.width) : 1.0f;
        float inv_h = desc.height > 0 ? (1.0f / (float)desc.height) : 1.0f;
        float u0 = (float)crop.left * inv_w;
        float u1 = (float)crop.right * inv_w;
        float v0 = (float)crop.top * inv_h;
        float v1 = (float)crop.bottom * inv_h;
        // Flip Y: AHardwareBuffer top-left (v0) maps to GL top (+1.0)
        const GLfloat tex_coords[8] = {
            u0, v1,
            u1, v1,
            u0, v0,
            u1, v0
        };

        g_api.gl_viewport(0, 0, sw, sh);
        g_api.gl_use_program(prog);
        g_api.gl_active_texture(kGlTexture0);
        g_api.gl_bind_texture(kGlTextureExternalOes, tex_id);
        g_api.gl_egl_image_target_tex2d(kGlTextureExternalOes, egl_img);
        g_api.gl_uniform1i(u_tex, 0);

        g_api.gl_enable_vertex_attrib_array((GLuint)a_pos);
        g_api.gl_vertex_attrib_pointer((GLuint)a_pos, 2, kGlFloat, 0, 0, kQuadPos);
        g_api.gl_enable_vertex_attrib_array((GLuint)a_tex);
        g_api.gl_vertex_attrib_pointer((GLuint)a_tex, 2, kGlFloat, 0, 0, tex_coords);
        g_api.gl_draw_arrays(kGlTriangleStrip, 0, 4);

        // Create release fence before swap so MediaCodec won't overwrite YUV buffer mid-draw
        int rel_fence = kEglNoNativeFenceFd;
        if (g_api.egl_create_sync && g_api.egl_dup_fence && g_api.egl_destroy_sync && g_api.img_delete_async) {
            EGLSyncKHR rel_sync = g_api.egl_create_sync(dpy, kEglSyncNativeFenceAndroid, nullptr);
            if (rel_sync != kNoSync) {
                g_api.gl_flush();
                rel_fence = g_api.egl_dup_fence(dpy, rel_sync);
                g_api.egl_destroy_sync(dpy, rel_sync);
            }
        }
        if (rel_fence == kEglNoNativeFenceFd) {
            g_api.gl_finish();
        }

        EGLBoolean ok = g_api.egl_swap_buffers(dpy, surf);

        g_api.gl_bind_texture(kGlTextureExternalOes, 0);
        g_api.egl_destroy_image(dpy, egl_img);
        if (g_api.img_delete_async && rel_fence >= 0) {
            g_api.img_delete_async(img, rel_fence);
        } else {
            if (rel_fence >= 0) close(rel_fence);
            g_api.img_delete(img);
        }

        b->rendered_frames++;
        if (b->rendered_frames == 1 || b->rendered_frames == 60) {
            LB_LOGI("LiveBridge: RENDER#%llu codec=%p out=%dx%d crop=%dx%d ok=%u ema=%.1fms",
                    (unsigned long long)b->rendered_frames, b->codec, sw, sh, cw, ch, ok, ema_interval_ms);
        } else if (b->rendered_frames - stat_frames_base >= 300) {
            uint64_t df = b->rendered_frames - stat_frames_base;
            float avg_empty = (float)total_empty_polls / (float)df;
            LB_LOGI("LiveBridge: PACING codec=%p frames=%llu ema=%.1fms empty_polls/frame=%.2f",
                    b->codec, (unsigned long long)b->rendered_frames, ema_interval_ms, avg_empty);
            stat_frames_base = b->rendered_frames;
            total_empty_polls = 0;
        }
        if (!ok) {
            LB_LOGE("LiveBridge: eglSwapBuffers failed on frame %llu, detaching surface",
                    (unsigned long long)b->rendered_frames);
            g_api.egl_make_current(dpy, kNoSurface, kNoSurface, kNoContext);
            g_api.egl_destroy_surface(dpy, surf);
            surf = kNoSurface;
        }
    }

    g_api.gl_delete_textures(1, &tex_id);
    g_api.gl_delete_program(prog);
    g_api.egl_make_current(dpy, kNoSurface, kNoSurface, kNoContext);
    if (surf != kNoSurface) g_api.egl_destroy_surface(dpy, surf);
    g_api.egl_destroy_context(dpy, ctx);
    if (cur_win) g_api.nw_release(cur_win);
    LB_LOGI("LiveBridge: GL worker exited codec=%p total_frames=%llu",
            b->codec, (unsigned long long)b->rendered_frames);
    return nullptr;
}

static void destroy_bridge(Bridge *b) {
    if (!b) return;
    pthread_mutex_lock(&b->lock);
    b->stop_flag = true;
    ANativeWindow *pwin = b->pending_win;
    b->pending_win = nullptr;
    pthread_cond_broadcast(&b->cond);
    pthread_mutex_unlock(&b->lock);

    if (pwin && g_api.nw_release) g_api.nw_release(pwin);

    if (b->thread_started) {
        pthread_join(b->gl_tid, nullptr);
        b->thread_started = false;
    } else if (b->real_win && g_api.nw_release) {
        g_api.nw_release(b->real_win);
        b->real_win = nullptr;
    }
    if (b->reader && g_api.ir_delete) {
        g_api.ir_delete(b->reader);
        b->reader = nullptr;
    }
    pthread_cond_destroy(&b->cond);
    pthread_mutex_destroy(&b->lock);
    free(b);
}

static Bridge *create_bridge(void *codec, ANativeWindow *real_win) {
    if (!init_apis()) return nullptr;
    auto *b = (Bridge *)calloc(1, sizeof(Bridge));
    if (!b) return nullptr;
    b->codec = codec;
    pthread_mutex_init(&b->lock, nullptr);
    pthread_cond_init(&b->cond, nullptr);

    AImageReader *reader = nullptr;
    int32_t rc = g_api.ir_new_with_usage(16, 16, AIMAGE_FORMAT_PRIVATE_VAL,
                                         AHARDWAREBUFFER_USAGE_GPU_SAMPLED, 6, &reader);
    if (rc != 0 || !reader) {
        LB_LOGE("LiveBridge: AImageReader_newWithUsage failed rc=%d", rc);
        destroy_bridge(b);
        return nullptr;
    }
    b->reader = reader;

    ANativeWindow *pwin = nullptr;
    if (g_api.ir_get_window(reader, &pwin) != 0 || !pwin) {
        LB_LOGE("LiveBridge: AImageReader_getWindow failed");
        destroy_bridge(b);
        return nullptr;
    }
    b->proxy_win = pwin;

    g_api.nw_acquire(real_win);
    b->real_win = real_win;

    if (pthread_create(&b->gl_tid, nullptr, bridge_gl_thread, b) != 0) {
        LB_LOGE("LiveBridge: pthread_create failed");
        destroy_bridge(b);
        return nullptr;
    }
    b->thread_started = true;
    return b;
}

// Active codec -> Bridge table
static constexpr int kMaxBridges = 16;
static Bridge *g_bridges[kMaxBridges] = {};
static pthread_mutex_t g_bridge_lock = PTHREAD_MUTEX_INITIALIZER;

static Bridge *find_bridge_locked(void *codec) {
    for (int i = 0; i < kMaxBridges; i++) {
        if (g_bridges[i] && g_bridges[i]->codec == codec) return g_bridges[i];
    }
    return nullptr;
}

static Bridge *detach_bridge(void *codec) {
    pthread_mutex_lock(&g_bridge_lock);
    Bridge *found = nullptr;
    for (int i = 0; i < kMaxBridges; i++) {
        if (g_bridges[i] && g_bridges[i]->codec == codec) {
            found = g_bridges[i];
            g_bridges[i] = nullptr;
            break;
        }
    }
    pthread_mutex_unlock(&g_bridge_lock);
    return found;
}

static bool attach_bridge(Bridge *b) {
    pthread_mutex_lock(&g_bridge_lock);
    for (int i = 0; i < kMaxBridges; i++) {
        if (!g_bridges[i]) {
            g_bridges[i] = b;
            pthread_mutex_unlock(&g_bridge_lock);
            return true;
        }
    }
    pthread_mutex_unlock(&g_bridge_lock);
    return false;
}

// MediaCodec hook signatures (verified on device libstagefright.so)
using FnMcConfigure5 = int32_t (*)(void *self, const void *format_sp, const void *surface_sp,
                                   const void *crypto_sp, const void *descrambler_sp, uint32_t flags);
using FnMcSetSurface = int32_t (*)(void *self, const void *surface_sp);
using FnMcSimple = int32_t (*)(void *self);

static FnMcConfigure5 g_orig_mc_configure = nullptr;
static FnMcSetSurface g_orig_mc_set_surface = nullptr;
static FnMcSimple g_orig_mc_stop = nullptr;
static FnMcSimple g_orig_mc_reset = nullptr;
static FnMcSimple g_orig_mc_release = nullptr;

static bool is_direct_screen_surface(void *win, int *out_w, int *out_h, int *out_usage) {
    if (!win) return false;
    int w = -1, h = -1, usage = 0;
    query_anw_int(win, NW_Q_WIDTH, &w);
    query_anw_int(win, NW_Q_HEIGHT, &h);
    query_anw_int(win, NW_Q_CONSUMER_USAGE, &usage);
    if (out_w) *out_w = w;
    if (out_h) *out_h = h;
    if (out_usage) *out_usage = usage;

    bool has_hwc = (usage & GRALLOC_HWC) != 0;
    bool too_small = (w > 0 && w < 240) || (h > 0 && h < 240);
    return has_hwc && !too_small;
}

static inline ANativeWindow *surface_to_anw(void *surface_obj) {
    // Verified from /system/lib64/libgui.so <Surface::hook_query>: sub x21, x0, #0x10
    return surface_obj ? reinterpret_cast<ANativeWindow *>((uint8_t *)surface_obj + 0x10) : nullptr;
}

static inline void *anw_to_surface(ANativeWindow *anw) {
    return anw ? reinterpret_cast<void *>((uint8_t *)anw - 0x10) : nullptr;
}

static int32_t hook_mc_configure(void *self, const void *format_sp, const void *surface_sp,
                                 const void *crypto_sp, const void *descrambler_sp, uint32_t flags) {
    Bridge *old = detach_bridge(self);
    if (old) destroy_bridge(old);

    void *real_surf_obj = surface_sp ? *(void *const *)surface_sp : nullptr;
    ANativeWindow *real_win = surface_to_anw(real_surf_obj);
    if (!real_win || (flags & 1u) != 0 || !is_live_bridge_enabled()) {
        return g_orig_mc_configure(self, format_sp, surface_sp, crypto_sp, descrambler_sp, flags);
    }

    int w = -1, h = -1, usage = 0;
    bool intercept = is_direct_screen_surface(real_win, &w, &h, &usage);
    LB_LOGI("MC_CFG codec=%p surf=%p win=%p %dx%d usage=0x%x flags=0x%x intercept=%d",
            self, real_surf_obj, real_win, w, h, usage, flags, intercept ? 1 : 0);

    if (!intercept) {
        return g_orig_mc_configure(self, format_sp, surface_sp, crypto_sp, descrambler_sp, flags);
    }

    Bridge *b = create_bridge(self, real_win);
    if (!b) {
        return g_orig_mc_configure(self, format_sp, surface_sp, crypto_sp, descrambler_sp, flags);
    }

    void *proxy_sp = anw_to_surface(b->proxy_win);
    if (!attach_bridge(b)) {
        LB_LOGE("MC_CFG bridge table full, falling back to direct surface");
        destroy_bridge(b);
        return g_orig_mc_configure(self, format_sp, surface_sp, crypto_sp, descrambler_sp, flags);
    }
    int32_t rc = g_orig_mc_configure(self, format_sp, &proxy_sp, crypto_sp, descrambler_sp, flags);
    if (rc != 0) {
        LB_LOGE("MC_CFG proxy configure failed rc=%d, falling back to direct surface", rc);
        detach_bridge(self);
        destroy_bridge(b);
        return g_orig_mc_configure(self, format_sp, surface_sp, crypto_sp, descrambler_sp, flags);
    }

    LB_LOGI("MC_CFG BRIDGE ACTIVE codec=%p real_win=%p -> proxy_win=%p (proxy_surf=%p)",
            self, real_win, b->proxy_win, proxy_sp);
    return rc;
}

static int32_t hook_mc_set_surface(void *self, const void *surface_sp) {
    void *new_surf_obj = surface_sp ? *(void *const *)surface_sp : nullptr;
    ANativeWindow *new_win = surface_to_anw(new_surf_obj);
    pthread_mutex_lock(&g_bridge_lock);
    Bridge *b = find_bridge_locked(self);
    if (b && new_win && is_live_bridge_enabled()) {
        int w = -1, h = -1, usage = 0;
        if (is_direct_screen_surface(new_win, &w, &h, &usage)) {
            g_api.nw_acquire(new_win);
            pthread_mutex_lock(&b->lock);
            if (b->pending_win) g_api.nw_release(b->pending_win);
            b->pending_win = new_win;
            b->surface_changed = true;
            pthread_cond_signal(&b->cond);
            pthread_mutex_unlock(&b->lock);
            pthread_mutex_unlock(&g_bridge_lock);
            LB_LOGI("MC_SETSURF bridged codec=%p new_win=%p %dx%d usage=0x%x", self, new_win, w, h, usage);
            return 0; // OK, MediaCodec keeps decoding into our AImageReader
        }
    }
    pthread_mutex_unlock(&g_bridge_lock);

    // Late-attach path (e.g. Telegram ExoPlayer configures with a dummy SurfaceTexture,
    // then calls setSurface(SurfaceView) once playback starts)
    if (!b && g_allow_late_setsurf_bridge && new_win && is_live_bridge_enabled()) {
        int w = -1, h = -1, usage = 0;
        if (is_direct_screen_surface(new_win, &w, &h, &usage)) {
            Bridge *nb = create_bridge(self, new_win);
            if (nb) {
                if (!attach_bridge(nb)) {
                    LB_LOGE("MC_SETSURF late bridge table full!");
                    destroy_bridge(nb);
                    return g_orig_mc_set_surface(self, surface_sp);
                }
                void *proxy_sp = anw_to_surface(nb->proxy_win);
                int32_t rc = g_orig_mc_set_surface(self, &proxy_sp);
                if (rc == 0) {
                    LB_LOGI("MC_SETSURF LATE BRIDGE ACTIVE codec=%p real_win=%p -> proxy_win=%p %dx%d usage=0x%x",
                            self, new_win, nb->proxy_win, w, h, usage);
                    return 0;
                }
                LB_LOGE("MC_SETSURF late proxy setSurface failed rc=%d, falling back", rc);
                detach_bridge(self);
                destroy_bridge(nb);
            }
        } else {
            LB_LOGI("MC_SETSURF skip non-screen codec=%p win=%p %dx%d usage=0x%x",
                    self, new_win, w, h, usage);
        }
    }

    Bridge *old = detach_bridge(self);
    int32_t rc = g_orig_mc_set_surface(self, surface_sp);
    if (old) destroy_bridge(old);
    return rc;
}

static int32_t hook_mc_stop(void *self) {
    Bridge *b = detach_bridge(self);
    int32_t rc = g_orig_mc_stop(self);
    if (b) destroy_bridge(b);
    return rc;
}

static int32_t hook_mc_reset(void *self) {
    Bridge *b = detach_bridge(self);
    int32_t rc = g_orig_mc_reset(self);
    if (b) destroy_bridge(b);
    return rc;
}

static int32_t hook_mc_release(void *self) {
    Bridge *b = detach_bridge(self);
    int32_t rc = g_orig_mc_release(self);
    if (b) destroy_bridge(b);
    return rc;
}

// Inline 16-byte ARM64 hook helper (reuses same verified strategy as libEGL.so)
static uint8_t *g_mc_tramp_pool = nullptr;
static size_t g_mc_tramp_used = 0;

// Detect ARM64 PC-relative instructions inside a 16-byte prologue before copying it into a trampoline.
static bool has_pc_relative_arm64(const uint8_t insns16[16], uint32_t *out_bad_insn) {
    for (int i = 0; i < 4; i++) {
        uint32_t insn = 0;
        memcpy(&insn, insns16 + i * 4, 4);
        bool pc_rel =
            ((insn & 0x1F000000u) == 0x10000000u) || // ADR / ADRP
            ((insn & 0x7C000000u) == 0x14000000u) || // B / BL
            ((insn & 0xFF000010u) == 0x54000000u) || // B.cond
            ((insn & 0x7E000000u) == 0x34000000u) || // CBZ / CBNZ
            ((insn & 0x7E000000u) == 0x36000000u) || // TBZ / TBNZ
            ((insn & 0x3B000000u) == 0x18000000u);   // LDR (literal) / LDRSW / PRFM
        if (pc_rel) {
            if (out_bad_insn) *out_bad_insn = insn;
            return true;
        }
    }
    return false;
}

static bool install_inline_hook(void *fn_addr, void *hook_fn, void **out_orig, const char *name) {
    if (!fn_addr || !hook_fn || !out_orig) return false;
    uint8_t orig16[16];
    memcpy(orig16, fn_addr, 16);
    uint32_t bad_insn = 0;
    if (has_pc_relative_arm64(orig16, &bad_insn)) {
        LB_LOGE("LiveBridge: refuse hooking %s @ %p (PC-relative insn 0x%08x in prologue)",
                name, fn_addr, bad_insn);
        return false;
    }
    if (!g_mc_tramp_pool) {
        g_mc_tramp_pool = (uint8_t *)mmap(nullptr, 4096, PROT_READ | PROT_WRITE | PROT_EXEC,
                                          MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (g_mc_tramp_pool == MAP_FAILED) {
            g_mc_tramp_pool = nullptr;
            return false;
        }
    }
    if (g_mc_tramp_used + 32 > 4096) return false;

    uint8_t *slot = g_mc_tramp_pool + g_mc_tramp_used;
    g_mc_tramp_used += 32;

    memcpy(slot, orig16, 16);
    uint32_t insn_ldr = 0x58000050u; // ldr x16, .+8
    uint32_t insn_br  = 0xd61f0200u; // br x16
    uint64_t cont = (uint64_t)((uintptr_t)fn_addr + 16);
    memcpy(slot + 16, &insn_ldr, 4);
    memcpy(slot + 20, &insn_br, 4);
    memcpy(slot + 24, &cont, 8);
    __builtin___clear_cache((char *)slot, (char *)(slot + 32));
    *out_orig = slot;

    long pagesz = sysconf(_SC_PAGESIZE);
    uintptr_t pstart = (uintptr_t)fn_addr & ~(uintptr_t)(pagesz - 1);
    uintptr_t pend = ((uintptr_t)fn_addr + 16 + (uintptr_t)pagesz - 1) & ~(uintptr_t)(pagesz - 1);
    if (mprotect((void *)pstart, pend - pstart, PROT_READ | PROT_WRITE | PROT_EXEC) != 0) {
        LB_LOGE("LiveBridge: mprotect failed for %s: %s", name, strerror(errno));
        return false;
    }

    uint32_t j_ldr = 0x58000051u; // ldr x17, .+8
    uint32_t j_br  = 0xd61f0220u; // br x17
    uint64_t target = (uint64_t)(uintptr_t)hook_fn;
    memcpy((uint8_t *)fn_addr + 0, &j_ldr, 4);
    memcpy((uint8_t *)fn_addr + 4, &j_br, 4);
    memcpy((uint8_t *)fn_addr + 8, &target, 8);
    __builtin___clear_cache((char *)fn_addr, (char *)((uint8_t *)fn_addr + 16));
    mprotect((void *)pstart, pend - pstart, PROT_READ | PROT_EXEC);

    LB_LOGI("LiveBridge: HOOKED %s @ %p -> %p (orig=%p)", name, fn_addr, hook_fn, slot);
    return true;
}

// Direct 16-byte ARM64 jump hook (for tiny leaf functions like ANativeWindow_lock/unlockAndPost
// whose original behavior is dispatched directly via ANativeWindow::perform without a trampoline)
static bool install_direct_jump_hook(void *fn_addr, void *hook_fn, const char *name) {
    if (!fn_addr || !hook_fn) return false;
    long pagesz = sysconf(_SC_PAGESIZE);
    uintptr_t pstart = (uintptr_t)fn_addr & ~(uintptr_t)(pagesz - 1);
    uintptr_t pend = ((uintptr_t)fn_addr + 16 + (uintptr_t)pagesz - 1) & ~(uintptr_t)(pagesz - 1);
    if (mprotect((void *)pstart, pend - pstart, PROT_READ | PROT_WRITE | PROT_EXEC) != 0) {
        LB_LOGE("LiveBridge: mprotect failed for %s: %s", name, strerror(errno));
        return false;
    }
    uint32_t j_ldr = 0x58000051u; // ldr x17, .+8
    uint32_t j_br  = 0xd61f0220u; // br x17
    uint64_t target = (uint64_t)(uintptr_t)hook_fn;
    memcpy((uint8_t *)fn_addr + 0, &j_ldr, 4);
    memcpy((uint8_t *)fn_addr + 4, &j_br, 4);
    memcpy((uint8_t *)fn_addr + 8, &target, 8);
    __builtin___clear_cache((char *)fn_addr, (char *)((uint8_t *)fn_addr + 16));
    mprotect((void *)pstart, pend - pstart, PROT_READ | PROT_EXEC);
    LB_LOGI("LiveBridge: DIRECT_HOOKED %s @ %p -> %p", name, fn_addr, hook_fn);
    return true;
}

static bool install_hooks() {
    static bool installed = false;
    if (installed) return true;

    void *sf = dlopen("libstagefright.so", RTLD_NOLOAD | RTLD_NOW);
    if (!sf) sf = dlopen("/system/lib64/libstagefright.so", RTLD_NOW);
    if (!sf) {
        LB_LOGE("LiveBridge: failed to open libstagefright.so");
        return false;
    }

    void *p_cfg = dlsym(sf, "_ZN7android10MediaCodec9configureERKNS_2spINS_8AMessageEEERKNS1_INS_7SurfaceEEERKNS1_INS_7ICryptoEEERKNS1_INS_8hardware3cas6native4V1_012IDescramblerEEEj");
    void *p_set = dlsym(sf, "_ZN7android10MediaCodec10setSurfaceERKNS_2spINS_7SurfaceEEE");
    void *p_stp = dlsym(sf, "_ZN7android10MediaCodec4stopEv");
    void *p_rst = dlsym(sf, "_ZN7android10MediaCodec5resetEv");
    void *p_rel = dlsym(sf, "_ZN7android10MediaCodec7releaseEv");

    if (!p_cfg || !p_set || !p_stp || !p_rst || !p_rel) {
        LB_LOGE("LiveBridge: missing MediaCodec symbols cfg=%p set=%p stp=%p rst=%p rel=%p",
                p_cfg, p_set, p_stp, p_rst, p_rel);
        return false;
    }

    bool ok = true;
    ok &= install_inline_hook(p_cfg, (void *)hook_mc_configure, (void **)&g_orig_mc_configure, "MediaCodec::configure");
    ok &= install_inline_hook(p_set, (void *)hook_mc_set_surface, (void **)&g_orig_mc_set_surface, "MediaCodec::setSurface");
    ok &= install_inline_hook(p_stp, (void *)hook_mc_stop, (void **)&g_orig_mc_stop, "MediaCodec::stop");
    ok &= install_inline_hook(p_rst, (void *)hook_mc_reset, (void **)&g_orig_mc_reset, "MediaCodec::reset");
    ok &= install_inline_hook(p_rel, (void *)hook_mc_release, (void **)&g_orig_mc_release, "MediaCodec::release");
    installed = ok;
    return ok;
}

} // namespace live_bridge
