#include <android/log.h>
#include <dlfcn.h>
#include <elf.h>
#include <errno.h>
#include <fcntl.h>
#include <jni.h>
#include <pthread.h>
#include <stdint.h>
#include <stdio.h>
#include <stdlib.h>
#include <string.h>
#include <sys/mman.h>
#include <sys/stat.h>
#include <time.h>
#include <unistd.h>

#define LOG_TAG "LybFgFix"
#define LOGI(...) __android_log_print(ANDROID_LOG_INFO, LOG_TAG, __VA_ARGS__)
#define LOGE(...) __android_log_print(ANDROID_LOG_ERROR, LOG_TAG, __VA_ARGS__)

#include "live_bridge.h"
#include "sw_bridge.h"

// Minimal EGL types
typedef void *EGLDisplay;
typedef void *EGLConfig;
typedef void *EGLSurface;
typedef void *EGLContext;
typedef unsigned int EGLBoolean;
typedef int32_t EGLint;
#define EGL_NO_SURFACE ((EGLSurface)0)
#define EGL_WIDTH 0x3057
#define EGL_HEIGHT 0x3056

// Android ANativeWindow query constants (stable ABI)
#define NW_WIDTH 0
#define NW_HEIGHT 1
#define NW_FORMAT 2
#define NW_DEFAULT_WIDTH 6
#define NW_DEFAULT_HEIGHT 7
#define NW_CONSUMER_USAGE_BITS 10
#define GRALLOC_USAGE_HW_COMPOSER 0x00000800

// Standard Zygisk API v4 structures (matches official zygisk.hpp)
struct AppSpecializeArgs {
    jint *uid;
    jint *gid;
    jintArray *gids;
    jint *runtime_flags;
    jobjectArray *rlimits;
    jint *mount_external;
    jstring *se_info;
    jstring *nice_name;
    jstring *instruction_set;
    jstring *app_data_dir;
};

struct ApiTable {
    void *impl;
    bool (*registerModule)(ApiTable *table, struct module_abi *module);
    void (*hookJniNativeMethods)(JNIEnv *, const char *, JNINativeMethod *, int);
    void (*pltHookRegister)(dev_t, ino_t, const char *, void *, void **);
    bool (*exemptFd)(int);
    bool (*pltHookCommit)();
    int  (*connectCompanion)(void *impl);
    void (*setOption)(void *impl, int);
    int  (*getModuleDir)(void *impl);
    uint32_t (*getFlags)(void *impl);
};

struct module_abi {
    long api_version;
    void *impl;
    void (*preAppSpecialize)(void *impl, AppSpecializeArgs *args);
    void (*postAppSpecialize)(void *impl, const AppSpecializeArgs *args);
    void (*preServerSpecialize)(void *impl, void *args);
    void (*postServerSpecialize)(void *impl, const void *args);
};

enum TargetApp {
    APP_NONE = 0,
    APP_DOUYIN = 1,
    APP_BILI_MAIN = 2,
    APP_BILI_IJK = 3,
    APP_TELEGRAM = 4,
    APP_DYNAMIC = 5,
};

enum AppFlags : uint32_t {
    FLAG_NONE = 0,
    FLAG_EGL  = 1u << 0,
    FLAG_LIVE = 1u << 1,
    FLAG_LATE = 1u << 2,
    FLAG_SW   = 1u << 3,
    FLAG_OFF  = 1u << 4,
};

static JNIEnv *g_env = nullptr;
static ApiTable *g_table = nullptr;
static TargetApp g_target_app = APP_NONE;
static uint32_t g_app_flags = FLAG_NONE;
static char g_pkg_name[128] = {0};

static inline bool is_bili_app() {
    return g_target_app == APP_BILI_MAIN || g_target_app == APP_BILI_IJK;
}

static inline bool is_bili_bypass_caller(const char *caller) {
    if (!caller) return false;
    // Bilibili Chronos OpenGL danmaku engine (185fps translucent SurfaceView)
    return strcmp(caller, "libchronos.so") == 0;
}

// Function pointer typedefs
using FnCreateWindowSurface = EGLSurface (*)(EGLDisplay, EGLConfig, void *, const EGLint *);
using FnDestroySurface = EGLBoolean (*)(EGLDisplay, EGLSurface);
using FnMakeCurrent = EGLBoolean (*)(EGLDisplay, EGLSurface, EGLSurface, EGLContext);
using FnSwapBuffers = EGLBoolean (*)(EGLDisplay, EGLSurface);
using FnQuerySurface = EGLBoolean (*)(EGLDisplay, EGLSurface, EGLint, EGLint *);

static FnCreateWindowSurface g_orig_create = nullptr;
static FnDestroySurface g_orig_destroy = nullptr;
static FnMakeCurrent g_orig_make_current = nullptr;
static FnSwapBuffers g_orig_swap = nullptr;
static FnQuerySurface g_egl_query_surface = nullptr;

static FnCreateWindowSurface g_lyb_create = nullptr;
static FnDestroySurface g_lyb_destroy = nullptr;
static FnMakeCurrent g_lyb_make_current = nullptr;
static FnSwapBuffers g_lyb_swap = nullptr;

static uint8_t *g_tramp_pool = nullptr;
static size_t g_tramp_used = 0;

struct SurfRecord {
    bool used;
    EGLSurface surf;
    void *win;
    int w;
    int h;
    int def_w;
    int def_h;
    int fmt;
    int usage;
    bool is_composer;
    bool bypass_lyb;
    bool dyn_conflict_logged;
    int last_qw;
    int last_qh;
    uint64_t swap_cnt;
    uint64_t last_swap_ms;
    uint64_t create_seq;
};

static constexpr int MAX_SURFS = 128;
static SurfRecord g_surfs[MAX_SURFS];
static pthread_mutex_t g_surf_lock = PTHREAD_MUTEX_INITIALIZER;
static uint64_t g_create_seq = 0;
static EGLSurface g_latest_composer_surf = EGL_NO_SURFACE;
static EGLSurface g_active_fg_surf = EGL_NO_SURFACE;
static uint64_t g_active_fg_ms = 0;
static int64_t g_active_fg_area = 0;
static int g_active_fg_fmt = 0;
static thread_local int t_in_lyb_swap = 0;

static uint64_t now_ms() {
    struct timespec ts{};
    clock_gettime(CLOCK_MONOTONIC, &ts);
    return (uint64_t)ts.tv_sec * 1000ULL + (uint64_t)(ts.tv_nsec / 1000000L);
}

static int read_mode() {
    struct stat st;
    if (stat("/data/local/tmp/lybfg_fix.off", &st) == 0) {
        return -1; // disabled -> pure passthrough to lyb
    }
    if (g_target_app == APP_TELEGRAM && stat("/data/local/tmp/lybfg_tg.off", &st) == 0) {
        return -1; // Telegram-specific kill switch
    }
    if (g_target_app == APP_DYNAMIC && stat("/data/local/tmp/lybfg_dyn.off", &st) == 0) {
        return -1; // Dynamic packages kill switch
    }
    int fd = open("/data/local/tmp/lybfg_fix.mode", O_RDONLY);
    if (fd < 0) return 1; // default mode=1: bypass offscreen (!HW_COMPOSER) and small surfaces
    char buf[16] = {0};
    ssize_t n = read(fd, buf, sizeof(buf) - 1);
    close(fd);
    if (n <= 0) return 1;
    return atoi(buf);
}

static bool query_anw(void *win, int what, int *out) {
    if (!win || !out) return false;
    // Verified on device /system/lib64/libandroid.so <ANativeWindow_getWidth>:
    // ldr x8, [x0, #0x90] -> int (*query)(const ANativeWindow*, int, int*)
    using QueryFn = int (*)(const void *, int, int *);
    QueryFn fn = *(QueryFn *)((const uint8_t *)win + 0x90);
    if (!fn) return false;
    int val = 0;
    int rc = fn(win, what, &val);
    if (rc != 0) return false;
    *out = val;
    return true;
}

static const char *caller_so_name(void *ret_addr) {
    Dl_info info{};
    if (dladdr(ret_addr, &info) && info.dli_fname) {
        const char *slash = strrchr(info.dli_fname, '/');
        return slash ? slash + 1 : info.dli_fname;
    }
    return "unknown";
}

static SurfRecord *find_surf_locked(EGLSurface s) {
    for (int i = 0; i < MAX_SURFS; i++) {
        if (g_surfs[i].used && g_surfs[i].surf == s) return &g_surfs[i];
    }
    return nullptr;
}

static SurfRecord *alloc_surf_locked(EGLSurface s) {
    SurfRecord *old = find_surf_locked(s);
    if (old) return old;
    for (int i = 0; i < MAX_SURFS; i++) {
        if (!g_surfs[i].used) {
            memset(&g_surfs[i], 0, sizeof(g_surfs[i]));
            g_surfs[i].used = true;
            g_surfs[i].surf = s;
            return &g_surfs[i];
        }
    }
    // Evict oldest
    int oldest = 0;
    for (int i = 1; i < MAX_SURFS; i++) {
        if (g_surfs[i].create_seq < g_surfs[oldest].create_seq) oldest = i;
    }
    memset(&g_surfs[oldest], 0, sizeof(g_surfs[oldest]));
    g_surfs[oldest].used = true;
    g_surfs[oldest].surf = s;
    return &g_surfs[oldest];
}

static EGLSurface route_create_window_surface(EGLDisplay dpy, EGLConfig cfg, void *win, const EGLint *attribs) {
    void *ret_addr = __builtin_return_address(0);
    const char *caller = caller_so_name(ret_addr);
    int mode = read_mode();
    if (mode < 0 || !g_orig_create || !g_lyb_create) {
        return g_lyb_create ? g_lyb_create(dpy, cfg, win, attribs) : g_orig_create(dpy, cfg, win, attribs);
    }

    if ((g_app_flags & FLAG_SW) != 0 && win) {
        sw_bridge::detach_by_win(win);
    }

    int w = -1, h = -1, dw = -1, dh = -1, fmt = -1, usage = 0;
    query_anw(win, NW_WIDTH, &w);
    query_anw(win, NW_HEIGHT, &h);
    query_anw(win, NW_DEFAULT_WIDTH, &dw);
    query_anw(win, NW_DEFAULT_HEIGHT, &dh);
    query_anw(win, NW_FORMAT, &fmt);
    query_anw(win, NW_CONSUMER_USAGE_BITS, &usage);

    bool is_composer = (usage & GRALLOC_USAGE_HW_COMPOSER) != 0;
    bool is_small = (w > 0 && w < 320) || (h > 0 && h < 320);
    bool is_danmaku = is_bili_app() && is_bili_bypass_caller(caller);
    bool bypass = false;
    if (mode >= 1) {
        if (!is_composer || is_small || is_danmaku) {
            bypass = true;
        }
    }
    if (mode == 3 && !bypass && dw > 0 && dh > 0 && (w != dw || h != dh)) {
        bypass = true;
    }

    EGLSurface surf = bypass
        ? g_orig_create(dpy, cfg, win, attribs)
        : g_lyb_create(dpy, cfg, win, attribs);

    if (surf != EGL_NO_SURFACE) {
        pthread_mutex_lock(&g_surf_lock);
        SurfRecord *rec = alloc_surf_locked(surf);
        rec->win = win;
        rec->w = w;
        rec->h = h;
        rec->def_w = dw;
        rec->def_h = dh;
        rec->fmt = fmt;
        rec->usage = usage;
        rec->is_composer = is_composer;
        rec->bypass_lyb = bypass;
        rec->swap_cnt = 0;
        rec->create_seq = ++g_create_seq;
        if (is_composer && !is_small && !is_danmaku) {
            g_latest_composer_surf = surf;
        }
        pthread_mutex_unlock(&g_surf_lock);
    }

    LOGI("CREATE app=%d surf=%p win=%p %dx%d(def %dx%d) fmt=%d usage=0x%x composer=%d danmaku=%d bypass=%d mode=%d caller=%s",
         (int)g_target_app, surf, win, w, h, dw, dh, fmt, usage,
         is_composer ? 1 : 0, is_danmaku ? 1 : 0, bypass ? 1 : 0, mode, caller);
    return surf;
}

static EGLBoolean route_destroy_surface(EGLDisplay dpy, EGLSurface surf) {
    void *ret_addr = __builtin_return_address(0);
    bool bypass = false;
    bool known = false;
    pthread_mutex_lock(&g_surf_lock);
    SurfRecord *rec = find_surf_locked(surf);
    if (rec) {
        known = true;
        bypass = rec->bypass_lyb;
        LOGI("DESTROY app=%d surf=%p %dx%d composer=%d bypass=%d swaps=%llu",
             (int)g_target_app, surf, rec->w, rec->h, rec->is_composer ? 1 : 0, bypass ? 1 : 0,
             (unsigned long long)rec->swap_cnt);
        rec->used = false;
        if (g_latest_composer_surf == surf) {
            g_latest_composer_surf = EGL_NO_SURFACE;
        }
        if (g_active_fg_surf == surf) {
            g_active_fg_surf = EGL_NO_SURFACE;
            g_active_fg_ms = 0;
            g_active_fg_area = 0;
            g_active_fg_fmt = 0;
        }
    }
    pthread_mutex_unlock(&g_surf_lock);

    if (!known && is_bili_app() && read_mode() >= 1 && is_bili_bypass_caller(caller_so_name(ret_addr))) {
        bypass = true;
    }

    if (bypass && g_orig_destroy) {
        return g_orig_destroy(dpy, surf);
    }
    return g_lyb_destroy ? g_lyb_destroy(dpy, surf) : g_orig_destroy(dpy, surf);
}

static EGLBoolean route_make_current(EGLDisplay dpy, EGLSurface draw, EGLSurface read, EGLContext ctx) {
    void *ret_addr = __builtin_return_address(0);
    int mode = read_mode();
    if (mode >= 1) {
        bool bypass = false;
        bool known = false;
        if (draw != EGL_NO_SURFACE) {
            pthread_mutex_lock(&g_surf_lock);
            SurfRecord *rec = find_surf_locked(draw);
            if (rec) {
                known = true;
                bypass = rec->bypass_lyb;
            }
            pthread_mutex_unlock(&g_surf_lock);
        }
        if ((!known || draw == EGL_NO_SURFACE) && is_bili_app() &&
            is_bili_bypass_caller(caller_so_name(ret_addr))) {
            bypass = true;
        }
        if (bypass && g_orig_make_current) {
            return g_orig_make_current(dpy, draw, read, ctx);
        }
    }
    return g_lyb_make_current ? g_lyb_make_current(dpy, draw, read, ctx) : g_orig_make_current(dpy, draw, read, ctx);
}

static EGLBoolean route_swap_buffers(EGLDisplay dpy, EGLSurface surf) {
    void *ret_addr = __builtin_return_address(0);
    int mode = read_mode();

    // Hard re-entrancy guard: never allow nested lyb_swap on same thread
    if (t_in_lyb_swap > 0) {
        static int reent_logs = 0;
        if (reent_logs < 20) {
            reent_logs++;
            LOGI("REENTRANT_SWAP bypassed surf=%p depth=%d caller=%s", surf, t_in_lyb_swap, caller_so_name(ret_addr));
        }
        return g_orig_swap(dpy, surf);
    }

    bool bypass = false;
    bool known = false;
    bool is_composer = true;
    bool dyn_conflict_just_logged = false;
    uint64_t cnt = 0;
    int rw = -1, rh = -1;
    uint64_t tnow = now_ms();

    pthread_mutex_lock(&g_surf_lock);
    SurfRecord *rec = find_surf_locked(surf);
    if (rec) {
        known = true;
        bypass = rec->bypass_lyb;
        is_composer = rec->is_composer;
        cnt = ++rec->swap_cnt;
        rec->last_swap_ms = tnow;
        rw = rec->w;
        rh = rec->h;
        if (mode == 2 && is_composer && g_latest_composer_surf != EGL_NO_SURFACE && surf != g_latest_composer_surf) {
            bypass = true;
        }
        // Single Active FrameGen Guard: lybfghook is single-channel; feeding two active surfaces
        // simultaneously causes ~75ms alternating stalls and corrupted optical flow.
        if (mode >= 1 && !bypass) {
            int64_t ew = (rec->last_qw > 0) ? rec->last_qw : (rec->def_w > 0 ? rec->def_w : (rec->w > 0 ? rec->w : 0));
            int64_t eh = (rec->last_qh > 0) ? rec->last_qh : (rec->def_h > 0 ? rec->def_h : (rec->h > 0 ? rec->h : 0));
            int64_t area = ew * eh;
            bool cur_is_sub_fmt = (g_target_app == APP_DOUYIN && rec->fmt == 4);
            bool active_is_sub_fmt = (g_target_app == APP_DOUYIN && g_active_fg_fmt == 4);
            if (g_active_fg_surf == EGL_NO_SURFACE || g_active_fg_surf == surf) {
                g_active_fg_surf = surf;
                g_active_fg_ms = tnow;
                if (area > 0) g_active_fg_area = area;
                g_active_fg_fmt = rec->fmt;
            } else if (tnow > g_active_fg_ms + 350ULL) {
                // Previous active video stopped updating -> hand off seamlessly to new room/video
                g_active_fg_surf = surf;
                g_active_fg_ms = tnow;
                g_active_fg_area = area;
                g_active_fg_fmt = rec->fmt;
            } else if (active_is_sub_fmt && !cur_is_sub_fmt) {
                // Primary RGBX/RGBA stream reclaims slot from a secondary RGB_565 (fmt=4) sub-window
                g_active_fg_surf = surf;
                g_active_fg_ms = tnow;
                g_active_fg_area = area;
                g_active_fg_fmt = rec->fmt;
            } else if (!cur_is_sub_fmt && area > 0 && g_active_fg_area > 0 && area * 10 > g_active_fg_area * 12) {
                // Clearly larger primary surface takes over from a smaller secondary surface
                g_active_fg_surf = surf;
                g_active_fg_ms = tnow;
                g_active_fg_area = area;
                g_active_fg_fmt = rec->fmt;
            } else {
                // Secondary concurrent surface -> dynamically bypass lybfghook
                bypass = true;
                if (!rec->dyn_conflict_logged) {
                    rec->dyn_conflict_logged = true;
                    dyn_conflict_just_logged = true;
                }
            }
        }
    }
    pthread_mutex_unlock(&g_surf_lock);

    if (dyn_conflict_just_logged) {
        LOGI("SWAP_CONFLICT_BYPASS app=%d surf=%p (%dx%d) yielded to active=%p caller=%s",
             (int)g_target_app, surf, rw, rh, g_active_fg_surf, caller_so_name(ret_addr));
    }

    // Fallback for surfaces created before hijack completed (e.g. libchronos.so danmaku)
    if (!known && mode >= 1 && is_bili_app()) {
        const char *caller = caller_so_name(ret_addr);
        if (is_bili_bypass_caller(caller)) {
            bypass = true;
            pthread_mutex_lock(&g_surf_lock);
            SurfRecord *new_rec = alloc_surf_locked(surf);
            new_rec->is_composer = true;
            new_rec->bypass_lyb = true;
            new_rec->swap_cnt = 1;
            new_rec->create_seq = ++g_create_seq;
            cnt = 1;
            pthread_mutex_unlock(&g_surf_lock);
            LOGI("SWAP_LATE_BYPASS app=%d surf=%p caller=%s", (int)g_target_app, surf, caller);
        }
    }

    if (mode < 0) {
        bypass = false;
    }

    if (cnt == 1 || cnt == 60 || !known) {
        EGLint qw = -1, qh = -1;
        if (g_egl_query_surface) {
            g_egl_query_surface(dpy, surf, EGL_WIDTH, &qw);
            g_egl_query_surface(dpy, surf, EGL_HEIGHT, &qh);
            if (known && qw > 0 && qh > 0) {
                pthread_mutex_lock(&g_surf_lock);
                SurfRecord *r2 = find_surf_locked(surf);
                if (r2) {
                    r2->last_qw = qw;
                    r2->last_qh = qh;
                }
                pthread_mutex_unlock(&g_surf_lock);
            }
        }
        static int unk_logs = 0;
        if (known || unk_logs < 30) {
            if (!known) unk_logs++;
            LOGI("SWAP#%llu app=%d surf=%p known=%d q=%dx%d rec=%dx%d composer=%d bypass=%d mode=%d caller=%s",
                 (unsigned long long)cnt, (int)g_target_app, surf, known ? 1 : 0, qw, qh, rw, rh,
                 is_composer ? 1 : 0, bypass ? 1 : 0, mode, caller_so_name(ret_addr));
        }
    }

    if (bypass && g_orig_swap) {
        return g_orig_swap(dpy, surf);
    }

    t_in_lyb_swap++;
    EGLBoolean res = g_lyb_swap ? g_lyb_swap(dpy, surf) : g_orig_swap(dpy, surf);
    t_in_lyb_swap--;
    return res;
}

// Read original 16 prologue bytes directly from /system/lib64/libEGL.so ELF on disk
static bool read_orig_16_from_elf(const char *path, uintptr_t vaddr_off, uint8_t out16[16]) {
    int fd = open(path, O_RDONLY);
    if (fd < 0) return false;

    Elf64_Ehdr ehdr{};
    if (pread(fd, &ehdr, sizeof(ehdr), 0) != sizeof(ehdr)) {
        close(fd);
        return false;
    }
    bool ok = false;
    for (int i = 0; i < ehdr.e_phnum; i++) {
        Elf64_Phdr ph{};
        if (pread(fd, &ph, sizeof(ph), ehdr.e_phoff + (off_t)i * ehdr.e_phentsize) != sizeof(ph)) break;
        if (ph.p_type == PT_LOAD && vaddr_off >= ph.p_vaddr && vaddr_off + 16 <= ph.p_vaddr + ph.p_filesz) {
            off_t file_off = (off_t)(ph.p_offset + (vaddr_off - ph.p_vaddr));
            if (pread(fd, out16, 16, file_off) == 16) {
                ok = true;
            }
            break;
        }
    }
    close(fd);
    return ok;
}

// Build trampoline executing original 16 bytes then jumping to fn + 16
static void *build_orig_trampoline(void *fn_addr, const char *elf_path, uintptr_t lib_base) {
    if (!g_tramp_pool) {
        g_tramp_pool = (uint8_t *)mmap(nullptr, 4096, PROT_READ | PROT_WRITE | PROT_EXEC,
                                       MAP_PRIVATE | MAP_ANONYMOUS, -1, 0);
        if (g_tramp_pool == MAP_FAILED) {
            g_tramp_pool = nullptr;
            return nullptr;
        }
    }
    if (g_tramp_used + 32 > 4096) return nullptr;

    uint8_t orig16[16];
    uintptr_t off = (uintptr_t)fn_addr - lib_base;
    if (!read_orig_16_from_elf(elf_path, off, orig16)) {
        // Fallback: copy from memory if not yet hooked by Dobby (0x58000051)
        uint32_t first = *(uint32_t *)fn_addr;
        if (first == 0x58000051u) return nullptr;
        memcpy(orig16, fn_addr, 16);
    }
    uint32_t bad_insn = 0;
    if (live_bridge::has_pc_relative_arm64(orig16, &bad_insn)) {
        LOGE("refuse trampoline for %s+0x%lx (PC-relative insn 0x%08x)",
             elf_path, (unsigned long)off, bad_insn);
        return nullptr;
    }

    uint8_t *slot = g_tramp_pool + g_tramp_used;
    g_tramp_used += 32;

    memcpy(slot, orig16, 16);
    // ldr x16, #8; br x16; .quad (fn_addr + 16)
    uint32_t insn_ldr = 0x58000050u; // ldr x16, .+8
    uint32_t insn_br  = 0xd61f0200u; // br x16
    uint64_t cont = (uint64_t)((uintptr_t)fn_addr + 16);
    memcpy(slot + 16, &insn_ldr, 4);
    memcpy(slot + 20, &insn_br, 4);
    memcpy(slot + 24, &cont, 8);
    __builtin___clear_cache((char *)slot, (char *)(slot + 32));
    return slot;
}

// Atomically hijack the 8-byte target pointer inside lybfghook's Dobby jump stub:
//   +0: 58000051  ldr x17, #8
//   +4: d61f0220  br x17
//   +8: <8-byte target address>
static bool hijack_lyb_slot(void *fn_addr, void *router_fn, void **out_lyb_target, const char *name) {
    uint32_t i0 = *(volatile uint32_t *)fn_addr;
    uint32_t i1 = *(volatile uint32_t *)((uint8_t *)fn_addr + 4);
    if (i0 != 0x58000051u || i1 != 0xd61f0220u) {
        return false; // lybfghook has not hooked this function yet
    }
    uint64_t cur_target = *(volatile uint64_t *)((uint8_t *)fn_addr + 8);
    if (cur_target == (uint64_t)router_fn) {
        return true; // already hijacked by us
    }
    *out_lyb_target = (void *)cur_target;

    long pagesz = sysconf(_SC_PAGESIZE);
    uintptr_t pstart = ((uintptr_t)fn_addr + 8) & ~(uintptr_t)(pagesz - 1);
    uintptr_t pend = (((uintptr_t)fn_addr + 16) + (uintptr_t)pagesz - 1) & ~(uintptr_t)(pagesz - 1);
    if (mprotect((void *)pstart, pend - pstart, PROT_READ | PROT_WRITE | PROT_EXEC) != 0) {
        LOGE("mprotect RWX failed for %s: %s", name, strerror(errno));
        return false;
    }
    *(volatile uint64_t *)((uint8_t *)fn_addr + 8) = (uint64_t)router_fn;
    __builtin___clear_cache((char *)fn_addr, (char *)((uint8_t *)fn_addr + 16));
    mprotect((void *)pstart, pend - pstart, PROT_READ | PROT_EXEC);
    LOGI("HIJACKED %s @ %p: lyb=%p -> router=%p", name, fn_addr, *out_lyb_target, router_fn);
    return true;
}

static void *monitor_thread(void *) {
    LOGI("monitor_thread started in pid=%d pkg=%s app=%d flags=0x%x",
         getpid(), g_pkg_name, (int)g_target_app, g_app_flags);

    void *libegl = nullptr;
    for (int i = 0; i < 100 && !libegl; i++) {
        libegl = dlopen("libEGL.so", RTLD_NOLOAD | RTLD_NOW);
        if (!libegl) usleep(100000);
    }
    if (!libegl) {
        libegl = dlopen("/system/lib64/libEGL.so", RTLD_NOW);
    }
    if (!libegl) {
        LOGE("failed to open libEGL.so");
        return nullptr;
    }

    void *p_create  = dlsym(libegl, "eglCreateWindowSurface");
    void *p_destroy = dlsym(libegl, "eglDestroySurface");
    void *p_makecur = dlsym(libegl, "eglMakeCurrent");
    void *p_swap    = dlsym(libegl, "eglSwapBuffers");
    g_egl_query_surface = (FnQuerySurface)dlsym(libegl, "eglQuerySurface");

    if (!p_create || !p_destroy || !p_makecur || !p_swap) {
        LOGE("missing EGL symbols");
        return nullptr;
    }

    Dl_info dli{};
    if (!dladdr(p_swap, &dli) || !dli.dli_fname || !dli.dli_fbase) {
        LOGE("dladdr failed for eglSwapBuffers");
        return nullptr;
    }
    const char *egl_path = dli.dli_fname;
    uintptr_t egl_base = (uintptr_t)dli.dli_fbase;
    LOGI("libEGL resolved: %s base=%p", egl_path, (void *)egl_base);

    g_orig_create       = (FnCreateWindowSurface)build_orig_trampoline(p_create,  egl_path, egl_base);
    g_orig_destroy      = (FnDestroySurface)     build_orig_trampoline(p_destroy, egl_path, egl_base);
    g_orig_make_current = (FnMakeCurrent)        build_orig_trampoline(p_makecur, egl_path, egl_base);
    g_orig_swap         = (FnSwapBuffers)        build_orig_trampoline(p_swap,    egl_path, egl_base);

    if (!g_orig_create || !g_orig_destroy || !g_orig_make_current || !g_orig_swap) {
        LOGE("failed to build original trampolines");
        return nullptr;
    }
    LOGI("original trampolines built successfully");

    // Wait for lybfghook to patch libEGL.so, then hijack and keep watching
    bool h_create = false, h_destroy = false, h_makecur = false, h_swap = false;
    bool live_hooks_installed = false;
    bool sw_hooks_installed = false;
    while (true) {
        h_create  = hijack_lyb_slot(p_create,  (void *)route_create_window_surface, (void **)&g_lyb_create,       "eglCreateWindowSurface");
        h_destroy = hijack_lyb_slot(p_destroy, (void *)route_destroy_surface,       (void **)&g_lyb_destroy,      "eglDestroySurface");
        h_makecur = hijack_lyb_slot(p_makecur, (void *)route_make_current,          (void **)&g_lyb_make_current, "eglMakeCurrent");
        h_swap    = hijack_lyb_slot(p_swap,    (void *)route_swap_buffers,          (void **)&g_lyb_swap,         "eglSwapBuffers");

        if (h_create && h_destroy && h_makecur && h_swap) {
            if ((g_app_flags & FLAG_LIVE) != 0 && !live_hooks_installed) {
                live_bridge::g_allow_late_setsurf_bridge = (g_app_flags & FLAG_LATE) != 0;
                live_bridge::g_check_tg_off = (g_target_app == APP_TELEGRAM);
                live_bridge::g_check_dyn_off = (g_target_app == APP_DYNAMIC);
                live_hooks_installed = live_bridge::install_hooks();
            }
            if ((g_app_flags & FLAG_SW) != 0 && !sw_hooks_installed) {
                sw_hooks_installed = sw_bridge::install_hooks();
            }
            usleep(2000000); // re-verify every 2s in case lybfghook re-patches
        } else {
            usleep(20000);   // 20ms poll until lybfghook activates
        }
    }
    return nullptr;
}

static uint32_t parse_rule_flags(const char *opts) {
    if (!opts || !*opts) return FLAG_EGL;
    uint32_t flags = FLAG_NONE;
    char tmp[128];
    strncpy(tmp, opts, sizeof(tmp) - 1);
    tmp[sizeof(tmp) - 1] = '\0';
    char *saveptr = nullptr;
    for (char *tok = strtok_r(tmp, ",|", &saveptr); tok; tok = strtok_r(nullptr, ",|", &saveptr)) {
        while (*tok == ' ' || *tok == '\t') tok++;
        if (strcmp(tok, "off") == 0) return FLAG_OFF;
        if (strcmp(tok, "egl") == 0) flags |= FLAG_EGL;
        else if (strcmp(tok, "live") == 0) flags |= FLAG_EGL | FLAG_LIVE;
        else if (strcmp(tok, "late") == 0) flags |= FLAG_EGL | FLAG_LIVE | FLAG_LATE;
        else if (strcmp(tok, "sw") == 0) flags |= FLAG_EGL | FLAG_SW;
    }
    return flags;
}

// Read optional /data/adb/lybfg_douyin_fix/packages.txt via Zygisk root companion.
// Line format: <package_name> [egl,live,late,sw|off]  (# starts comment, last matching line wins)
static bool lookup_dynamic_rule(const char *pkg, uint32_t *out_flags) {
    int fd = open("/data/adb/lybfg_douyin_fix/packages.txt", O_RDONLY);
    if (fd < 0) return false;
    static constexpr size_t kMaxCfgBytes = 16384;
    char buf[kMaxCfgBytes];
    size_t total = 0;
    while (total < kMaxCfgBytes - 1) {
        ssize_t n = read(fd, buf + total, kMaxCfgBytes - 1 - total);
        if (n < 0) {
            if (errno == EINTR) continue;
            break;
        }
        if (n == 0) break;
        total += (size_t)n;
    }
    close(fd);
    if (total == 0) return false;
    buf[total] = '\0';

    bool matched = false;
    uint32_t flags = FLAG_NONE;
    char *line = buf;
    while (line && *line) {
        char *nl = strchr(line, '\n');
        if (nl) *nl = '\0';
        char *hash = strchr(line, '#');
        if (hash) *hash = '\0';
        size_t len = strlen(line);
        while (len > 0 && (line[len - 1] == '\r' || line[len - 1] == ' ' || line[len - 1] == '\t')) {
            line[--len] = '\0';
        }
        while (*line == ' ' || *line == '\t') line++;
        if (*line != '\0') {
            char *sep = line;
            while (*sep && *sep != ' ' && *sep != '\t') sep++;
            const char *opts = "";
            if (*sep) {
                *sep = '\0';
                opts = sep + 1;
                while (*opts == ' ' || *opts == '\t') opts++;
            }
            if (strcmp(line, pkg) == 0) {
                uint32_t parsed = parse_rule_flags(opts);
                if (parsed != FLAG_NONE) {
                    flags = parsed;
                    matched = true;
                }
            }
        }
        line = nl ? (nl + 1) : nullptr;
    }
    if (matched && out_flags) *out_flags = flags;
    return matched;
}

static bool read_all(int fd, void *buf, size_t len) {
    uint8_t *p = (uint8_t *)buf;
    size_t got = 0;
    while (got < len) {
        ssize_t n = read(fd, p + got, len - got);
        if (n < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        if (n == 0) return false;
        got += (size_t)n;
    }
    return true;
}

static bool write_all(int fd, const void *buf, size_t len) {
    const uint8_t *p = (const uint8_t *)buf;
    size_t sent = 0;
    while (sent < len) {
        ssize_t n = write(fd, p + sent, len - sent);
        if (n < 0) {
            if (errno == EINTR) continue;
            return false;
        }
        if (n == 0) return false;
        sent += (size_t)n;
    }
    return true;
}

// Query /data/adb/lybfg_douyin_fix/packages.txt through the root Zygisk companion
// (Android 17 SELinux blocks u:r:zygote:s0 from reading adb_data_file / shell_data_file directly).
static bool query_dynamic_rule_via_companion(const char *pkg, uint32_t *out_flags) {
    if (!g_table || !g_table->connectCompanion || !pkg) return false;
    size_t plen = strlen(pkg);
    if (plen == 0 || plen >= 128) return false;

    int fd = g_table->connectCompanion(g_table->impl);
    if (fd < 0) return false;

    uint16_t nlen = (uint16_t)plen;
    uint8_t matched = 0;
    uint32_t flags = 0;
    bool ok = write_all(fd, &nlen, sizeof(nlen)) &&
              write_all(fd, pkg, plen) &&
              read_all(fd, &matched, sizeof(matched)) &&
              read_all(fd, &flags, sizeof(flags));
    close(fd);
    if (ok && matched && out_flags) {
        *out_flags = flags;
        return true;
    }
    return false;
}

static void on_pre_app(void *, AppSpecializeArgs *args) {
    g_target_app = APP_NONE;
    g_app_flags = FLAG_NONE;
    g_pkg_name[0] = '\0';
    if (!g_env || !args || !args->nice_name || !(*args->nice_name)) return;
    const char *name = g_env->GetStringUTFChars(*args->nice_name, nullptr);
    if (name) {
        const char *src = "builtin";
        if (strcmp(name, "com.ss.android.ugc.aweme") == 0) {
            g_target_app = APP_DOUYIN;
            g_app_flags = FLAG_EGL | FLAG_LIVE | FLAG_SW;
        } else if (strcmp(name, "tv.danmaku.bili") == 0) {
            g_target_app = APP_BILI_MAIN;
            g_app_flags = FLAG_EGL;
        } else if (strcmp(name, "tv.danmaku.bili:ijkservice") == 0) {
            g_target_app = APP_BILI_IJK;
            g_app_flags = FLAG_EGL;
        } else if (strcmp(name, "org.telegram.messenger") == 0) {
            g_target_app = APP_TELEGRAM;
            g_app_flags = FLAG_EGL | FLAG_LIVE | FLAG_LATE;
        }

        uint32_t dyn_flags = FLAG_NONE;
        if (query_dynamic_rule_via_companion(name, &dyn_flags)) {
            src = "packages.txt";
            if ((dyn_flags & FLAG_OFF) != 0) {
                LOGI("preAppSpecialize disabled by packages.txt: %s", name);
                g_target_app = APP_NONE;
                g_app_flags = FLAG_NONE;
            } else if (dyn_flags != FLAG_NONE) {
                if (g_target_app == APP_NONE) g_target_app = APP_DYNAMIC;
                g_app_flags = dyn_flags;
            }
        }

        if (g_target_app != APP_NONE) {
            strncpy(g_pkg_name, name, sizeof(g_pkg_name) - 1);
            LOGI("preAppSpecialize matched target: %s (app=%d flags=0x%x src=%s)",
                 name, (int)g_target_app, g_app_flags, src);
        }
        g_env->ReleaseStringUTFChars(*args->nice_name, name);
    }
}

static void on_pre_server(void *, void *) {}
static void on_post_server(void *, const void *) {}

static void on_post_app(void *, const AppSpecializeArgs *) {
    if (g_target_app == APP_NONE) return;

    pthread_t tid;
    if (pthread_create(&tid, nullptr, monitor_thread, nullptr) == 0) {
        pthread_detach(tid);
    }
}

static module_abi g_abi = {
    .api_version = 4,
    .impl = nullptr,
    .preAppSpecialize = on_pre_app,
    .postAppSpecialize = on_post_app,
    .preServerSpecialize = on_pre_server,
    .postServerSpecialize = on_post_server,
};

extern "C" [[gnu::visibility("default")]] void zygisk_companion_entry(int client) {
    uint16_t plen = 0;
    char pkg[128] = {0};
    if (!read_all(client, &plen, sizeof(plen)) || plen == 0 || plen >= sizeof(pkg)) {
        close(client);
        return;
    }
    if (!read_all(client, pkg, plen)) {
        close(client);
        return;
    }
    pkg[plen] = '\0';

    uint32_t flags = FLAG_NONE;
    uint8_t matched = lookup_dynamic_rule(pkg, &flags) ? 1 : 0;
    write_all(client, &matched, sizeof(matched));
    write_all(client, &flags, sizeof(flags));
    close(client);
}

extern "C" [[gnu::visibility("default")]] void zygisk_module_entry(ApiTable *table, JNIEnv *env) {
    g_env = env;
    g_table = table;
    if (!table || !table->registerModule) return;
    g_abi.impl = table;
    table->registerModule(table, &g_abi);
}
