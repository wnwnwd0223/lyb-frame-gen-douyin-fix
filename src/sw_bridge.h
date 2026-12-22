#pragma once

#include "live_bridge.h"

#include <time.h>

// Bridges Douyin CPU software-decoded live streams (e.g. ByteVC2/H.266, ByteVC1 SW fallback)
// where libttmplayer.so writes RGBX_8888/RGBA_8888/RGB_565 frames directly to live-player-surface
// via ANativeWindow_lock + ANativeWindow_unlockAndPost (NATIVE_WINDOW_API_CPU = 2), bypassing EGL.
// By intercepting those calls ONLY from libttmplayer.so / libliveplayer2.so on HWC screen surfaces,
// we supply a ping-pong CPU staging buffer and upload frames via GLES2 Texture2D + eglSwapBuffers
// so lybfghook can frame-generate them cleanly.
namespace sw_bridge {

using live_bridge::ANativeWindow;
using live_bridge::EGLConfig;
using live_bridge::EGLContext;
using live_bridge::EGLDisplay;
using live_bridge::EGLSurface;
using live_bridge::EGLint;
using live_bridge::EGLBoolean;
using live_bridge::GLenum;
using live_bridge::GLfloat;
using live_bridge::GLint;
using live_bridge::GLuint;

struct ANativeWindow_Buffer {
    int32_t width;
    int32_t height;
    int32_t stride;
    int32_t format;
    void *bits;
    uint32_t reserved[6];
};

struct ARect {
    int32_t left;
    int32_t top;
    int32_t right;
    int32_t bottom;
};

static constexpr int32_t kFmtRgba8888 = 1;
static constexpr int32_t kFmtRgbx8888 = 2;
static constexpr int32_t kFmtRgb565   = 4;
static constexpr int32_t kNwFormat    = 2;
static constexpr int32_t kNwPerformLock = 11;
static constexpr int32_t kNwPerformUnlockAndPost = 12;

using FnSetGeom = int32_t (*)(ANativeWindow *, int32_t, int32_t, int32_t);
using FnPerform = int32_t (*)(ANativeWindow *, int, ...);

static FnSetGeom g_orig_set_geom = nullptr;
static thread_local int t_in_sw_egl_create = 0;

static inline bool is_sw_bridge_enabled() {
    struct stat st;
    if (stat("/data/local/tmp/lybfg_fix.off", &st) == 0) return false;
    if (stat("/data/local/tmp/lybfg_live.off", &st) == 0) return false;
    if (stat("/data/local/tmp/lybfg_sw.off", &st) == 0) return false;
    return true;
}

static inline int32_t call_orig_set_geom(ANativeWindow *win, int32_t w, int32_t h, int32_t fmt) {
    if (g_orig_set_geom) return g_orig_set_geom(win, w, h, fmt);
    if (live_bridge::g_api.nw_set_geom) return live_bridge::g_api.nw_set_geom(win, w, h, fmt);
    return -EINVAL;
}

// Verified from /system/lib64/libandroid.so:
//   ANativeWindow_lock          -> win->perform(win, 11, outBuffer, inOutDirtyBounds)
//   ANativeWindow_unlockAndPost -> win->perform(win, 12)
static inline int32_t call_orig_lock(ANativeWindow *win, ANativeWindow_Buffer *buf, ARect *bounds) {
    if (!win) return -EINVAL;
    auto perform = *(FnPerform *)((uint8_t *)win + 0x98);
    return perform ? perform(win, kNwPerformLock, buf, bounds) : -EINVAL;
}

static inline int32_t call_orig_unlock_and_post(ANativeWindow *win) {
    if (!win) return -EINVAL;
    auto perform = *(FnPerform *)((uint8_t *)win + 0x98);
    return perform ? perform(win, kNwPerformUnlockAndPost) : -EINVAL;
}

static bool is_player_caller(void *ret_addr) {
    Dl_info info{};
    if (!dladdr(ret_addr, &info) || !info.dli_fname) return false;
    const char *slash = strrchr(info.dli_fname, '/');
    const char *base = slash ? slash + 1 : info.dli_fname;
    return strcmp(base, "libttmplayer.so") == 0 || strcmp(base, "libliveplayer2.so") == 0;
}

static inline int fmt_bpp(int32_t fmt) {
    if (fmt == kFmtRgba8888 || fmt == kFmtRgbx8888) return 4;
    if (fmt == kFmtRgb565) return 2;
    return 0;
}

// Geometry hint cache from ANativeWindow_setBuffersGeometry
struct GeomHint {
    ANativeWindow *win = nullptr;
    int32_t w = 0;
    int32_t h = 0;
    int32_t fmt = 0;
};

static constexpr int kMaxGeomHints = 32;
static GeomHint g_geom_hints[kMaxGeomHints];
static int g_geom_hint_cursor = 0;
static pthread_mutex_t g_geom_lock = PTHREAD_MUTEX_INITIALIZER;

static void record_geom_hint(ANativeWindow *win, int32_t w, int32_t h, int32_t fmt) {
    pthread_mutex_lock(&g_geom_lock);
    for (int i = 0; i < kMaxGeomHints; i++) {
        if (g_geom_hints[i].win == win) {
            if (w > 0) g_geom_hints[i].w = w;
            if (h > 0) g_geom_hints[i].h = h;
            if (fmt > 0) g_geom_hints[i].fmt = fmt;
            pthread_mutex_unlock(&g_geom_lock);
            return;
        }
    }
    int idx = g_geom_hint_cursor++ % kMaxGeomHints;
    g_geom_hints[idx] = {win, w, h, fmt};
    pthread_mutex_unlock(&g_geom_lock);
}

static bool lookup_geom_hint(ANativeWindow *win, int32_t *w, int32_t *h, int32_t *fmt) {
    pthread_mutex_lock(&g_geom_lock);
    for (int i = 0; i < kMaxGeomHints; i++) {
        if (g_geom_hints[i].win == win) {
            *w = g_geom_hints[i].w;
            *h = g_geom_hints[i].h;
            *fmt = g_geom_hints[i].fmt;
            pthread_mutex_unlock(&g_geom_lock);
            return true;
        }
    }
    pthread_mutex_unlock(&g_geom_lock);
    return false;
}

struct SwBridge {
    ANativeWindow *win = nullptr;
    pthread_mutex_t lock = PTHREAD_MUTEX_INITIALIZER;
    pthread_cond_t cond = PTHREAD_COND_INITIALIZER;
    bool cond_monotonic = false;

    // Triple-buffered CPU staging slots (write / ready / gl-upload) for zero tearing & zero stall
    uint8_t *buf[3] = {nullptr, nullptr, nullptr};
    size_t buf_cap[3] = {0, 0, 0};

    bool locked = false;
    int locked_idx = 0;
    int32_t locked_w = 0;
    int32_t locked_h = 0;
    int32_t locked_fmt = 0;

    bool has_new_frame = false;
    int ready_idx = 0;
    int32_t ready_w = 0;
    int32_t ready_h = 0;
    int32_t ready_fmt = 0;

    int gl_reading_idx = -1;
    bool stop_flag = false;
    bool exited = false;
    bool thread_started = false;
    pthread_t gl_tid{};
    uint64_t rendered_frames = 0;
};

static constexpr int kMaxSwBridges = 8;
static SwBridge *g_sw_bridges[kMaxSwBridges] = {};
static pthread_mutex_t g_sw_lock = PTHREAD_MUTEX_INITIALIZER;

static SwBridge *find_sw_locked(ANativeWindow *win) {
    for (int i = 0; i < kMaxSwBridges; i++) {
        if (g_sw_bridges[i] && g_sw_bridges[i]->win == win) return g_sw_bridges[i];
    }
    return nullptr;
}

static void remove_sw_locked(SwBridge *b) {
    for (int i = 0; i < kMaxSwBridges; i++) {
        if (g_sw_bridges[i] == b) {
            g_sw_bridges[i] = nullptr;
            break;
        }
    }
}

static void free_sw_bridge_resources(SwBridge *b) {
    if (!b) return;
    free(b->buf[0]);
    free(b->buf[1]);
    free(b->buf[2]);
    pthread_cond_destroy(&b->cond);
    pthread_mutex_destroy(&b->lock);
    free(b);
}

static void *sw_gl_thread(void *arg) {
    auto *b = reinterpret_cast<SwBridge *>(arg);
    auto &api = live_bridge::g_api;

    EGLDisplay dpy = api.egl_get_display(nullptr);
    if (dpy == live_bridge::kNoDisplay || !api.egl_initialize(dpy, nullptr, nullptr)) {
        LB_LOGE("SwBridge: eglInitialize failed win=%p", b->win);
        goto cleanup_early;
    }

    {
        const EGLint cfg_attrs[] = {
            live_bridge::kEglSurfaceType, live_bridge::kEglWindowBit,
            live_bridge::kEglRenderableType, live_bridge::kEglOpenglEs2Bit,
            live_bridge::kEglRedSize, 8,
            live_bridge::kEglGreenSize, 8,
            live_bridge::kEglBlueSize, 8,
            live_bridge::kEglAlphaSize, 0,
            live_bridge::kEglNone
        };
        EGLConfig cfg = nullptr;
        EGLint num_cfg = 0;
        if (!api.egl_choose_config(dpy, cfg_attrs, &cfg, 1, &num_cfg) || num_cfg < 1) {
            LB_LOGE("SwBridge: eglChooseConfig failed win=%p", b->win);
            goto cleanup_early;
        }

        const EGLint ctx_attrs[] = {live_bridge::kEglContextClientVersion, 2, live_bridge::kEglNone};
        EGLContext ctx = api.egl_create_context(dpy, cfg, live_bridge::kNoContext, ctx_attrs);
        if (ctx == live_bridge::kNoContext) {
            LB_LOGE("SwBridge: eglCreateContext failed win=%p", b->win);
            goto cleanup_early;
        }

        t_in_sw_egl_create++;
        EGLSurface surf = api.egl_create_window_surface(dpy, cfg, b->win, nullptr);
        t_in_sw_egl_create--;
        if (surf == live_bridge::kNoSurface || !api.egl_make_current(dpy, surf, surf, ctx)) {
            LB_LOGE("SwBridge: eglCreateWindowSurface/MakeCurrent failed win=%p surf=%p", b->win, surf);
            if (surf != live_bridge::kNoSurface) api.egl_destroy_surface(dpy, surf);
            api.egl_destroy_context(dpy, ctx);
            goto cleanup_early;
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
            "precision mediump float;\n"
            "varying vec2 vTex;\n"
            "uniform sampler2D uTex;\n"
            "void main() {\n"
            "  gl_FragColor = vec4(texture2D(uTex, vTex).rgb, 1.0);\n"
            "}\n";

        GLuint vs = live_bridge::compile_shader(live_bridge::kGlVertexShader, kVs);
        GLuint fs = live_bridge::compile_shader(live_bridge::kGlFragmentShader, kFs);
        GLuint prog = api.gl_create_program();
        api.gl_attach_shader(prog, vs);
        api.gl_attach_shader(prog, fs);
        api.gl_link_program(prog);
        api.gl_delete_shader(vs);
        api.gl_delete_shader(fs);

        GLint linked = 0;
        api.gl_get_programiv(prog, live_bridge::kGlLinkStatus, &linked);
        if (!linked) {
            LB_LOGE("SwBridge: shader link failed win=%p", b->win);
            api.gl_delete_program(prog);
            api.egl_make_current(dpy, live_bridge::kNoSurface, live_bridge::kNoSurface, live_bridge::kNoContext);
            api.egl_destroy_surface(dpy, surf);
            api.egl_destroy_context(dpy, ctx);
            goto cleanup_early;
        }

        GLint a_pos = api.gl_get_attrib_location(prog, "aPos");
        GLint a_tex = api.gl_get_attrib_location(prog, "aTex");
        GLint u_tex = api.gl_get_uniform_location(prog, "uTex");

        GLuint tex_id = 0;
        api.gl_gen_textures(1, &tex_id);
        api.gl_bind_texture(live_bridge::kGlTexture2D, tex_id);
        api.gl_tex_parameteri(live_bridge::kGlTexture2D, live_bridge::kGlTextureMinFilter, live_bridge::kGlLinear);
        api.gl_tex_parameteri(live_bridge::kGlTexture2D, live_bridge::kGlTextureMagFilter, live_bridge::kGlLinear);
        api.gl_tex_parameteri(live_bridge::kGlTexture2D, live_bridge::kGlTextureWrapS, live_bridge::kGlClampToEdge);
        api.gl_tex_parameteri(live_bridge::kGlTexture2D, live_bridge::kGlTextureWrapT, live_bridge::kGlClampToEdge);
        api.gl_bind_texture(live_bridge::kGlTexture2D, 0);

        static const GLfloat kQuadPos[8] = {
            -1.0f, -1.0f,
             1.0f, -1.0f,
            -1.0f,  1.0f,
             1.0f,  1.0f
        };
        // Row 0 of CPU buffer is top of image -> maps to GL top (+1.0)
        static const GLfloat kQuadTex[8] = {
            0.0f, 1.0f,
            1.0f, 1.0f,
            0.0f, 0.0f,
            1.0f, 0.0f
        };

        int32_t tex_w = 0, tex_h = 0, tex_fmt = 0;
        int32_t geom_w = 0, geom_h = 0;
        LB_LOGI("SwBridge: GL worker ready win=%p surf=%p", b->win, surf);

        while (true) {
            pthread_mutex_lock(&b->lock);
            bool timed_out = false;
            while (!b->stop_flag && !b->has_new_frame) {
                struct timespec ts{};
                clock_gettime(b->cond_monotonic ? CLOCK_MONOTONIC : CLOCK_REALTIME, &ts);
                ts.tv_sec += 1;
                ts.tv_nsec += 500000000L; // 1.5s idle timeout
                if (ts.tv_nsec >= 1000000000L) {
                    ts.tv_sec += 1;
                    ts.tv_nsec -= 1000000000L;
                }
                int wrc = pthread_cond_timedwait(&b->cond, &b->lock, &ts);
                if (wrc == ETIMEDOUT && !b->has_new_frame && !b->stop_flag) {
                    if (!b->locked) {
                        timed_out = true;
                        break;
                    }
                }
            }
            if (b->stop_flag || timed_out) {
                if (timed_out) {
                    // Atomically detach under global lock only if still idle and unlocked
                    pthread_mutex_unlock(&b->lock);
                    pthread_mutex_lock(&g_sw_lock);
                    pthread_mutex_lock(&b->lock);
                    if (!b->has_new_frame && !b->locked) {
                        b->stop_flag = true;
                        remove_sw_locked(b);
                        pthread_mutex_unlock(&b->lock);
                        pthread_mutex_unlock(&g_sw_lock);
                        LB_LOGI("SwBridge: idle timeout auto-detaching win=%p frames=%llu",
                                b->win, (unsigned long long)b->rendered_frames);
                        break;
                    }
                    pthread_mutex_unlock(&b->lock);
                    pthread_mutex_unlock(&g_sw_lock);
                    continue;
                }
                pthread_mutex_unlock(&b->lock);
                break;
            }

            int ridx = b->ready_idx;
            int32_t fw = b->ready_w;
            int32_t fh = b->ready_h;
            int32_t ffmt = b->ready_fmt;
            uint8_t *pixels = b->buf[ridx];
            b->has_new_frame = false;
            b->gl_reading_idx = ridx;
            pthread_mutex_unlock(&b->lock);

            if (pixels && fw > 0 && fh > 0 && surf != live_bridge::kNoSurface) {
                if (fw != geom_w || fh != geom_h) {
                    call_orig_set_geom(b->win, fw, fh, live_bridge::WINDOW_FMT_RGBA_8888);
                    geom_w = fw;
                    geom_h = fh;
                    LB_LOGI("SwBridge: setBuffersGeometry %dx%d fmt=%d win=%p", fw, fh, ffmt, b->win);
                }

                GLenum gl_fmt = (ffmt == kFmtRgb565) ? live_bridge::kGlRgb : live_bridge::kGlRgba;
                GLenum gl_type = (ffmt == kFmtRgb565) ? live_bridge::kGlUnsignedShort565 : live_bridge::kGlUnsignedByte;
                GLint unpack_align = (ffmt == kFmtRgb565) ? 2 : 4;

                api.gl_active_texture(live_bridge::kGlTexture0);
                api.gl_bind_texture(live_bridge::kGlTexture2D, tex_id);
                if (api.gl_pixel_storei) api.gl_pixel_storei(live_bridge::kGlUnpackAlignment, unpack_align);

                if (fw != tex_w || fh != tex_h || ffmt != tex_fmt) {
                    api.gl_tex_image_2d(live_bridge::kGlTexture2D, 0, (GLint)gl_fmt, fw, fh, 0, gl_fmt, gl_type, pixels);
                    tex_w = fw;
                    tex_h = fh;
                    tex_fmt = ffmt;
                } else {
                    api.gl_tex_sub_image_2d(live_bridge::kGlTexture2D, 0, 0, 0, fw, fh, gl_fmt, gl_type, pixels);
                }

                // Release read lock on CPU staging buffer immediately after GL upload
                pthread_mutex_lock(&b->lock);
                b->gl_reading_idx = -1;
                pthread_mutex_unlock(&b->lock);

                EGLint sw = fw, sh = fh;
                if (api.egl_query_surface) {
                    EGLint qw = 0, qh = 0;
                    if (api.egl_query_surface(dpy, surf, live_bridge::kEglWidth, &qw) && qw > 0) sw = qw;
                    if (api.egl_query_surface(dpy, surf, live_bridge::kEglHeight, &qh) && qh > 0) sh = qh;
                }

                api.gl_viewport(0, 0, sw, sh);
                api.gl_use_program(prog);
                api.gl_uniform1i(u_tex, 0);
                api.gl_enable_vertex_attrib_array((GLuint)a_pos);
                api.gl_vertex_attrib_pointer((GLuint)a_pos, 2, live_bridge::kGlFloat, 0, 0, kQuadPos);
                api.gl_enable_vertex_attrib_array((GLuint)a_tex);
                api.gl_vertex_attrib_pointer((GLuint)a_tex, 2, live_bridge::kGlFloat, 0, 0, kQuadTex);
                api.gl_draw_arrays(live_bridge::kGlTriangleStrip, 0, 4);

                EGLBoolean ok = api.egl_swap_buffers(dpy, surf);
                api.gl_bind_texture(live_bridge::kGlTexture2D, 0);

                b->rendered_frames++;
                if (b->rendered_frames == 1 || b->rendered_frames == 60) {
                    LB_LOGI("SwBridge: RENDER#%llu win=%p out=%dx%d src=%dx%d fmt=%d ok=%u",
                            (unsigned long long)b->rendered_frames, b->win, sw, sh, fw, fh, ffmt, ok);
                }
                if (!ok) {
                    LB_LOGE("SwBridge: eglSwapBuffers failed on frame %llu, detaching win=%p",
                            (unsigned long long)b->rendered_frames, b->win);
                    // Mark stop_flag first and keep b in g_sw_bridges until EGLSurface is fully destroyed
                    // in cleanup_early, preventing a rapid recreate storm on the tearing-down window.
                    pthread_mutex_lock(&b->lock);
                    b->stop_flag = true;
                    pthread_mutex_unlock(&b->lock);
                    break;
                }
            } else {
                pthread_mutex_lock(&b->lock);
                b->gl_reading_idx = -1;
                pthread_mutex_unlock(&b->lock);
            }
        }

        api.gl_delete_textures(1, &tex_id);
        api.gl_delete_program(prog);
        api.egl_make_current(dpy, live_bridge::kNoSurface, live_bridge::kNoSurface, live_bridge::kNoContext);
        if (surf != live_bridge::kNoSurface) api.egl_destroy_surface(dpy, surf);
        api.egl_destroy_context(dpy, ctx);
    }

cleanup_early:
    bool self_free = false;
    pthread_mutex_lock(&g_sw_lock);
    remove_sw_locked(b);
    pthread_mutex_lock(&b->lock);
    // If stop_by_win is joining us, let stop_by_win free b; otherwise detach & self-free
    bool joined_externally = b->exited;
    b->exited = true;
    self_free = !joined_externally;
    pthread_mutex_unlock(&b->lock);
    pthread_mutex_unlock(&g_sw_lock);

    ANativeWindow *win_to_rel = b->win;
    uint64_t total = b->rendered_frames;
    if (win_to_rel && api.nw_release) api.nw_release(win_to_rel);
    LB_LOGI("SwBridge: GL worker exited win=%p total_frames=%llu self_free=%d",
            win_to_rel, (unsigned long long)total, self_free ? 1 : 0);
    if (self_free) {
        pthread_detach(pthread_self());
        free_sw_bridge_resources(b);
    }
    return nullptr;
}

static void stop_bridge_sync(SwBridge *b) {
    if (!b) return;
    pthread_mutex_lock(&b->lock);
    b->stop_flag = true;
    bool already_exited = b->exited;
    b->exited = true; // mark that we own join+free if thread hasn't self-freed yet
    pthread_cond_broadcast(&b->cond);
    pthread_mutex_unlock(&b->lock);

    if (!already_exited && b->thread_started) {
        pthread_join(b->gl_tid, nullptr);
        free_sw_bridge_resources(b);
    }
}

// Called externally when another path (e.g. MediaCodec or EGL) takes over a window
static void detach_by_win(void *win) {
    if (!win || t_in_sw_egl_create > 0) return;
    SwBridge *found = nullptr;
    pthread_mutex_lock(&g_sw_lock);
    for (int i = 0; i < kMaxSwBridges; i++) {
        if (g_sw_bridges[i] && g_sw_bridges[i]->win == (ANativeWindow *)win) {
            found = g_sw_bridges[i];
            g_sw_bridges[i] = nullptr;
            break;
        }
    }
    pthread_mutex_unlock(&g_sw_lock);
    if (found) {
        LB_LOGI("SwBridge: external takeover detaching win=%p", win);
        stop_bridge_sync(found);
    }
}

static SwBridge *get_or_create_sw_bridge(ANativeWindow *win) {
    if (!live_bridge::init_apis()) return nullptr;
    if (!live_bridge::g_api.gl_tex_image_2d || !live_bridge::g_api.gl_tex_sub_image_2d) {
        LB_LOGE("SwBridge: missing glTexImage2D/glTexSubImage2D");
        return nullptr;
    }

    SwBridge *evict_old = nullptr;
    pthread_mutex_lock(&g_sw_lock);
    SwBridge *existing = find_sw_locked(win);
    if (existing) {
        pthread_mutex_unlock(&g_sw_lock);
        return existing;
    }

    // Stop any previous SW bridge for a different live room so only 1 SW bridge runs
    for (int i = 0; i < kMaxSwBridges; i++) {
        if (g_sw_bridges[i] && g_sw_bridges[i]->win != win) {
            evict_old = g_sw_bridges[i];
            g_sw_bridges[i] = nullptr;
            break;
        }
    }
    pthread_mutex_unlock(&g_sw_lock);

    if (evict_old) {
        stop_bridge_sync(evict_old);
    }

    auto *b = (SwBridge *)calloc(1, sizeof(SwBridge));
    if (!b) return nullptr;
    b->win = win;
    b->gl_reading_idx = -1;
    pthread_mutex_init(&b->lock, nullptr);
    pthread_condattr_t cattr;
    pthread_condattr_init(&cattr);
    if (pthread_condattr_setclock(&cattr, CLOCK_MONOTONIC) == 0) {
        b->cond_monotonic = true;
    }
    pthread_cond_init(&b->cond, &cattr);
    pthread_condattr_destroy(&cattr);

    live_bridge::g_api.nw_acquire(win);

    pthread_mutex_lock(&g_sw_lock);
    bool inserted = false;
    for (int i = 0; i < kMaxSwBridges; i++) {
        if (!g_sw_bridges[i]) {
            g_sw_bridges[i] = b;
            inserted = true;
            break;
        }
    }
    pthread_mutex_unlock(&g_sw_lock);

    if (!inserted) {
        live_bridge::g_api.nw_release(win);
        free_sw_bridge_resources(b);
        return nullptr;
    }

    if (pthread_create(&b->gl_tid, nullptr, sw_gl_thread, b) != 0) {
        pthread_mutex_lock(&g_sw_lock);
        remove_sw_locked(b);
        pthread_mutex_unlock(&g_sw_lock);
        live_bridge::g_api.nw_release(win);
        free_sw_bridge_resources(b);
        return nullptr;
    }
    b->thread_started = true;
    LB_LOGI("SwBridge: ACTIVE win=%p (CPU->GL2D->EGL bridge started)", win);
    return b;
}

static int32_t hook_nw_set_geom(ANativeWindow *win, int32_t w, int32_t h, int32_t fmt) {
    void *ret_addr = __builtin_return_address(0);
    if (win && is_player_caller(ret_addr)) {
        record_geom_hint(win, w, h, fmt);
        // If SwBridge already owns this window, don't let player thread race geometry changes
        pthread_mutex_lock(&g_sw_lock);
        bool bridged = (find_sw_locked(win) != nullptr);
        pthread_mutex_unlock(&g_sw_lock);
        if (bridged) {
            return 0;
        }
    }
    return call_orig_set_geom(win, w, h, fmt);
}

static int32_t hook_nw_lock(ANativeWindow *win, ANativeWindow_Buffer *outBuffer, ARect *inOutDirtyBounds) {
    void *ret_addr = __builtin_return_address(0);
    if (!win || !outBuffer || !is_sw_bridge_enabled() || !is_player_caller(ret_addr)) {
        return call_orig_lock(win, outBuffer, inOutDirtyBounds);
    }

    int cur_w = -1, cur_h = -1, usage = 0, cur_fmt = 0;
    if (!live_bridge::is_direct_screen_surface(win, &cur_w, &cur_h, &usage)) {
        return call_orig_lock(win, outBuffer, inOutDirtyBounds);
    }
    live_bridge::query_anw_int(win, kNwFormat, &cur_fmt);

    int32_t rw = 0, rh = 0, rfmt = 0;
    lookup_geom_hint(win, &rw, &rh, &rfmt);
    if (rw <= 0) rw = cur_w;
    if (rh <= 0) rh = cur_h;
    if (rfmt <= 0) rfmt = cur_fmt;
    if (rfmt <= 0) rfmt = kFmtRgbx8888;

    int bpp = fmt_bpp(rfmt);
    if (rw < 240 || rh < 240 || rw > 4096 || rh > 4096 || bpp == 0) {
        return call_orig_lock(win, outBuffer, inOutDirtyBounds);
    }

    SwBridge *b = get_or_create_sw_bridge(win);
    if (!b) {
        return call_orig_lock(win, outBuffer, inOutDirtyBounds);
    }

    pthread_mutex_lock(&b->lock);
    if (b->stop_flag) {
        pthread_mutex_unlock(&b->lock);
        return call_orig_lock(win, outBuffer, inOutDirtyBounds);
    }

    int widx = 0;
    int busy_ready = b->has_new_frame ? b->ready_idx : -1;
    for (int i = 0; i < 3; i++) {
        if (i != b->gl_reading_idx && i != busy_ready) {
            widx = i;
            break;
        }
    }
    size_t need = (size_t)rw * (size_t)rh * (size_t)bpp;
    if (b->buf_cap[widx] < need) {
        uint8_t *nb = (uint8_t *)realloc(b->buf[widx], need);
        if (!nb) {
            pthread_mutex_unlock(&b->lock);
            return -ENOMEM;
        }
        b->buf[widx] = nb;
        b->buf_cap[widx] = need;
    }

    b->locked = true;
    b->locked_idx = widx;
    b->locked_w = rw;
    b->locked_h = rh;
    b->locked_fmt = rfmt;

    outBuffer->width = rw;
    outBuffer->height = rh;
    outBuffer->stride = rw;
    outBuffer->format = rfmt;
    outBuffer->bits = b->buf[widx];
    if (inOutDirtyBounds) {
        inOutDirtyBounds->left = 0;
        inOutDirtyBounds->top = 0;
        inOutDirtyBounds->right = rw;
        inOutDirtyBounds->bottom = rh;
    }
    pthread_mutex_unlock(&b->lock);
    return 0;
}

static int32_t hook_nw_unlock_and_post(ANativeWindow *win) {
    if (!win) return -EINVAL;

    pthread_mutex_lock(&g_sw_lock);
    SwBridge *b = find_sw_locked(win);
    if (!b) {
        pthread_mutex_unlock(&g_sw_lock);
        return call_orig_unlock_and_post(win);
    }
    pthread_mutex_lock(&b->lock);
    pthread_mutex_unlock(&g_sw_lock);

    if (!b->locked) {
        pthread_mutex_unlock(&b->lock);
        return call_orig_unlock_and_post(win);
    }

    b->ready_idx = b->locked_idx;
    b->ready_w = b->locked_w;
    b->ready_h = b->locked_h;
    b->ready_fmt = b->locked_fmt;
    b->has_new_frame = true;
    b->locked = false;
    pthread_cond_signal(&b->cond);
    pthread_mutex_unlock(&b->lock);
    return 0;
}

static bool install_hooks() {
    static bool installed = false;
    if (installed) return true;

    void *la = dlopen("libandroid.so", RTLD_NOLOAD | RTLD_NOW);
    if (!la) la = dlopen("/system/lib64/libandroid.so", RTLD_NOW);
    if (!la) {
        LB_LOGE("SwBridge: failed to open libandroid.so");
        return false;
    }

    void *p_geom   = dlsym(la, "ANativeWindow_setBuffersGeometry");
    void *p_lock   = dlsym(la, "ANativeWindow_lock");
    void *p_unlock = dlsym(la, "ANativeWindow_unlockAndPost");
    if (!p_geom || !p_lock || !p_unlock) {
        LB_LOGE("SwBridge: missing libandroid symbols geom=%p lock=%p unlock=%p", p_geom, p_lock, p_unlock);
        return false;
    }

    bool ok = true;
    ok &= live_bridge::install_inline_hook(p_geom, (void *)hook_nw_set_geom, (void **)&g_orig_set_geom,
                                           "ANativeWindow_setBuffersGeometry");
    ok &= live_bridge::install_direct_jump_hook(p_lock, (void *)hook_nw_lock, "ANativeWindow_lock");
    ok &= live_bridge::install_direct_jump_hook(p_unlock, (void *)hook_nw_unlock_and_post, "ANativeWindow_unlockAndPost");
    installed = ok;
    return ok;
}

} // namespace sw_bridge
