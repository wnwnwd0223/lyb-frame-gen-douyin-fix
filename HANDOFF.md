# LYB FG Video Guard (`lybfg_douyin_fix`) — 完整交接文档（Agent Handoff v1.4.0）

> **当前状态**：**`v1.4.0`** 已完成开发、真机实测验证，并已合并回 `main`、推送至 GitHub（tag `v1.4.0`）。  
> **覆盖能力**：抖音短视频防双重补帧/叠层 + 官方 B 站（非视频/弹幕 185Hz + 视频 120fps）+ 抖音直播全路径（硬解 `MediaCodec` + ByteVC2/ByteVC1 CPU 软解 + 双屏/连麦防互卡）+ 官方 Telegram 全屏视频（`120fps`，聊天/控制栏 `185Hz`）+ **智能省电轮询 + Zygisk Companion 动态包名（`packages.txt`）+ KernelSU 极简 WebUI**。  
> **交接目标**：让新会话的 Agent 在 **0 重复踩坑** 的前提下，3 分钟内完整接手项目、遵守用户偏好与安全底线，并直接推进下一阶段功能（新 App 适配或跨机型通用加固）。

---

## 0. 用户偏好、授权与协作约定（必读！）

1. **沟通风格**：始终使用**通俗易懂、简洁的中文**；用户是编程新手但点子丰富，需用户手动操作时给出傻瓜式分步指引。
2. **手机操作授权**：用户已明确授权 Agent 直接通过 `adb` 切换 App、滑动视频/直播间、截屏和检查日志；**重启手机前仍需先征得用户同意**，锁屏不绕过（请用户手动解锁）。
3. **肉眼验收习惯**：每次改完刷机并重启测试后，**将测试中的视频或直播画面留在手机屏幕上继续播放**，方便用户直接肉眼观察补帧效果。
4. **遇卡点立刻沟通**：如果遇到卡住的阻塞点（如必须点 App UI 设置、找不到某个直播类型），**及时直接问用户**，不要原地打转。
5. **用户明确保留的个性化设置（切勿误当成 Bug 修改！）**：
   - **抖音 OSD 是用户刻意关闭的**（`debugui` 关），不要提示“抖音没显示 OSD”也不要帮他打开。
   - **B 站非视频界面与弹幕必须保持 `185Hz`**（不要把 B 站降锁到 120Hz），视频主体补帧到 **120fps** 是用户期望的效果。
6. **分支开发习惯**：以后每适配一个新 App 或大功能，先从 `main` 拉新分支开发（例如 `feat/xxx-support`），真机验收无误后再合并回 `main` 并打 tag 推送，保持 `main` 随时可用。
7. **手机模块安全底线**：严禁动系统分区、高危开机脚本或清数据；保留手机备份与秒级热开关；严禁覆盖或外泄 LYB 配置文件首行 `key;` 授权密钥。
8. **模块刷机包存放规范**：本项目所有编译打包产出的模块 `.zip`（含正式版与 beta 测试版）**统一存放在 `F:\AI\Projects\Frame gen Fix\Releases\`**（`build_and_pack.ps1` 已自动输出至该目录，`.gitignore` 自动忽略 `*.zip` 不入库）。
9. **个人隐私与上传红线（绝对遵守！）**：**严禁把手机里的任何截图、视频或个人内容上传到 GitHub**（含仓库、Issue、Release 说明与附件）；验证用临时截图用完即删；今后任何可能上传个人内容的操作，**必须先征得用户明确同意**。

---

## 1. 当前项目与真机状态快照

| 项目 | 当前值 / 路径 |
| :--- | :--- |
| 项目根目录 | `F:\AI\Projects\Frame gen Fix` |
| 模块包输出目录 | `F:\AI\Projects\Frame gen Fix\Releases\`（所有历史与新版模块 `.zip` 统一归档在此） |
| GitHub 仓库 | `https://github.com/wnwnwd0223/lyb-frame-gen-douyin-fix` |
| 当前分支与版本 | `main`（已合并 `feat/bilibili-support`、`feat/douyin-live`、`feat/telegram-support`、`feat/smart-poll-and-dynamic-pkg`，tag `v1.4.0`，`versionCode=150`） |
| 手机端模块状态 | 当前运行 `v1.4.0-beta.3`（与 `v1.4.0` 代码完全一致，已真机验过智能轮询 + Companion 热重载 + 零 AVC 拒绝），正式版 `v1.4.0` 已预刷至 `/data/adb/modules_update/lybfg_douyin_fix/` 下次重启无感同步版本号 |
| 测试设备 | `ee71926` / 红米 K100 Pro Max（`M098FE` / `songyuan`，SoC `SM8850` / `canoe`，`arm64-v8a`），Android 17 (SDK 37)，HyperOS `OS4.0.9.0.XGNCNXM`，屏幕 `1200x2608`（支持 `60/90/120/144/165/185 Hz`） |
| Root / Zygisk | KernelSU (`32680`) + Zygisk Next `1.5.2 (864-a4a72ce-release)` + Hybrid Mount `6.2.6` (`602006999`) |
| 宿主补帧模块 | `lybfghook` `v0.6.4300_public`（`fgappver=7`, `vulkan=2`；`/data/adb/modules/lybfghook/zygisk/arm64-v8a.so`），配套 App `com.lybxlpsv.framegen` `0.5.55` (`versionCode=8`) |
| 刷新率控制 | `RRS`（全局/动态高刷）模块 `1.5.0` (`versionCode=150`)（配置文件头注释仍写 `1.4.9`，路径 `/data/adb/RRS/config`、`/data/adb/RRS/AppList`） |
| 本机 ADB | `C:\Android\sdk\platform-tools\adb.exe`（不在默认 `PATH`，调用请用绝对路径） |
| 本机 NDK | `C:\Android\sdk\ndk\28.2.13676358\toolchains\llvm\prebuilt\windows-x86_64\bin\`（`aarch64-linux-android30-clang++.cmd` / `llvm-readelf.exe` / `llvm-objdump.exe`） |
| 手机备份路径 | `/data/local/tmp/lyb_bak_20261025/`、`/data/local/tmp/lyb_diag_backup_20261212/`、`/data/local/tmp/lyb_bili_backup_20261222/` |
| LYB 配置文件 | `/data/data/com.lybxlpsv.framegen/files/cfg/30d8f6f4fe22b1e8ee0ef883669d35aeb12978fb4a50a8ce606a6986c9520eb3`（**严禁泄露/覆盖第 1 行 `key;`**） |

### 1.1 实机配置备份快照（更新于：2026-12-23）

> 以后更新 App、模块或重装后如果忘记原配置，直接对照这里在 **LYB FrameGen App UI / RRS WebUI** 里恢复即可（注意：LYB 配置不要用 shell 直接覆盖，请在 App UI 里改完点保存）。

**已验证 App 版本清单：**

| 应用 | 包名 | versionName | versionCode | 安装/最后更新 |
| :--- | :--- | :--- | :--- | :--- |
| 抖音 | `com.ss.android.ugc.aweme` | `41.0.0` | `410001` | `2026-12-08 16:58:37` |
| 哔哩哔哩（官方） | `tv.danmaku.bili` | `7.14.1` | `7141100` | `2026-10-22 11:59:41` |
| Telegram（官方） | `org.telegram.messenger` | `13.4.6` | `74211` | — |
| LYB FrameGen App | `com.lybxlpsv.framegen` | `0.5.55` | `8` | `2026-11-08 20:28:36` |
| MX Player Pro | `com.mxtech.videoplayer.pro` | `3.2.1` | `2001003531` | — |
| PureBilibili（备用/对照） | `com.android.purebilibili` | `0.12.8` | `660` | — |

**LYB 主配置全文（第 1 行 `key;` 授权密钥已脱敏）：**
```text
key;<REDACTED>
global;screenrefresh=120.0
com.ss.android.ugc.aweme;method=3;a640q=10;a640b=7;a640c=0;framepace=4;libname=libttmplayer.so;fgcount=3;fpslimit=30
tv.danmaku.bili;method=3;a640c=0;libname=libchronos.so;fgcount=3;fpslimit=30
com.android.purebilibili;method=3;debugui=13;libname=Vulkan;fgcount=-1
org.telegram.messenger;method=3;debugui=13;a640q=10;a640b=7;libname=libEGL.so;fgcount=3;fpslimit=30
```

**关键参数备忘（对照 LYB App UI 恢复）：**
- **全局**：`screenrefresh=120.0`
- **抖音 (`com.ss.android.ugc.aweme`)**：`method=3`、`a640q=10`、`a640b=7`、`a640c=0`、`framepace=4`、Game Lib = `libttmplayer.so`、`fgcount=3`、`fpslimit=30`、**OSD 关闭**（无 `debugui` 字段，用户刻意偏好）
- **官方 B 站 (`tv.danmaku.bili`)**：`method=3`、`a640c=0`、Game Lib = **`(GL) libchronos.so`**（切勿选回 Vulkan）、`fgcount=3`、`fpslimit=30`、OSD 关闭
- **官方 Telegram (`org.telegram.messenger`)**：`method=3`、`debugui=13`、`a640q=10`、`a640b=7`、Game Lib = **`(GL) libEGL.so`**、`fgcount=3`、`fpslimit=30`
- **PureBilibili (`com.android.purebilibili`)**：`method=3`、`debugui=13`、`libname=Vulkan`、`fgcount=-1`
- **自定义预设**：`24 -> 144;fpslimit=24;fgcount=5`（其余预设名：`preset_30_120`、`preset_auto_uncapped_full`；语言：`simplified_cn`）

**RRS 当前关键配置（`/data/adb/RRS/config`）：**
```ini
fps_cap=0
bright_low=0
anim_boost=cap
bright_low_mode=lock
bright_low_cap=185
aod_fps=1
log=0
auto_gamelist=1
smart_tiers=185
smart_delays=1000,2000
game_fps=top
thp_report_rate_normal=480
thp_report_rate_game=480
sampling_node=/sys/class/touch/touch_dev/touch_thp_ic_cmd
sampling_cmd=8 3007 %d 1
```

**RRS 应用名单（`/data/adb/RRS/AppList`）：**
```text
# 应用（单独刷新率）
com.mubei.android 墓碑 game

# 游戏（本机识别 / 手动加入）
com.kiminonawa.HyperLight
com.miHoYo.Yuanshen
com.ss.android.ugc.aweme
tv.danmaku.bili
```

**热开关与历史脚本状态（2026-12-22）：**
- `/data/local/tmp/lybfg_*.off`：无（全部功能正常开启）
- `/data/adb/service.d/99-fg-guard.sh.disabled`：已禁用（旧误判脚本，勿恢复）
- 手机端其他已装模块清单（参考兼容性排查）：`Automatic_brick_rescue`、`RRS`、`Surfing`、`VibratSet`、`WorkSettingPro`、`adguardhome`、`art_time_based_gc`、`hanfy_sota`、`hybrid_mount`、`k100pm_audio_plus`、`ksu_sentinel`、`lybfg_douyin_fix`、`lybfghook`、`mubei`、`navflow`、`ram`、`scene_systemless`、`zygisk_lsposed`、`zygisksu`

---

## 2. 源码架构地图

```text
F:\AI\Projects\Frame gen Fix\
├── README.md                  # 面向用户的中文安装与配置说明
├── HANDOFF.md                 # 本交接文档（跨会话核心上下文）
├── build_and_pack.ps1         # 一键编译 arm64-v8a.so（-nostdlib++）、ELF 校验、自动输出 zip 到 Releases\
├── Releases\                  # 统一存放所有编译好的模块刷机包 .zip（被 .gitignore 忽略）
├── verify_douyin.sh           # 抖音连刷帧率与日志验收脚本
├── src/
│   ├── main.cpp               # Zygisk API v4 入口 + Companion 动态包名查询 + libEGL.so 4 槽位路由 + 单主视频互斥护栏
│   ├── live_bridge.h          # 硬解 MediaCodec 零拷贝桥（智能省电轮询 EMA + 迟到接入 + CFI 安全）
│   └── sw_bridge.h            # 抖音软解直播三缓冲桥（ANativeWindow_lock/unlockAndPost -> GL2D Texture -> eglSwapBuffers）
└── module/
    ├── module.prop            # 模块元信息（id=lybfg_douyin_fix，version=v1.4.0，versionCode=150）
    ├── customize.sh           # 标准安装脚本（首次自动释放 packages.example.txt 至 /data/adb/lybfg_douyin_fix/packages.txt）
    ├── packages.example.txt   # 动态包名配置注释模板
    ├── webroot/index.html     # KernelSU 极简单页 WebUI（开关 / packages.txt 编辑 / 最近日志）
    ├── META-INF/...           # 标准刷机包脚本
    └── zygisk/arm64-v8a.so    # 编译产物（.gitignore 忽略，仅发 Releases）
```

---

## 3. 已完成适配的三大场景与底层原理

### 3.1 抖音短视频（`com.ss.android.ugc.aweme`，v1.0.0）
- **根因**：`lybfghook` 对全局 `/system/lib64/libEGL.so` 4 个函数（`eglCreateWindowSurface` / `eglDestroySurface` / `eglMakeCurrent` / `eglSwapBuffers`）打了 Dobby 16 字节 inline hook。抖音超分管线会串联两级 `EGLSurface`（`libttmplayer.so` 离屏 `SurfaceTexture` `usage=0x100` → `TextureRender` 1.5x 超分到 `[BBQ] ttPlayer` `usage=0x900`），两级都被补帧导致双层 OSD 叠层、鬼影和 `60~104ms` 周期暴卡。
- **解法**：在 `preAppSpecialize` 匹配目标包名后，从磁盘 `/system/lib64/libEGL.so` 还原 16 字节原始跳板并原子接管 `lybfghook` 的 8 字节跳转槽位；通过 `ANativeWindow::query(NW_CONSUMER_USAGE_BITS)` 识别不含 `GRALLOC_USAGE_HW_COMPOSER (0x800)` 的离屏 `SurfaceTexture` 与 `<320px` 小窗，直接路由给原版 `libEGL.so`，仅让主视频上屏窗口进入 `lybfghook`。
- **历史反证（避免误判）**：旧脚本 `99-fg-guard.sh`（已禁用为 `.disabled`）曾误判问题源于 `bytehook-plt-trampolines`，已实测证伪，真正根因就是二段超分离屏 `SurfaceTexture`。

### 3.2 官方 B 站（`tv.danmaku.bili` & `tv.danmaku.bili:ijkservice`，v1.1.0-beta.1）
- **根因 1**：LYB App 默认对 B 站配的是 `Vulkan`，导致 `lybfghook` 根本没挂钩 `libEGL.so`，而 B 站播放器和弹幕全走 OpenGL ES。必须在 LYB App UI 里把 B 站 Game Lib 改为 **`(GL) libchronos.so`** 并保存，`lybfghook` 才会挂钩主进程与 `:ijkservice` 的 `libEGL.so`。
- **根因 2**：挂钩 `libEGL.so` 后，B 站 `libchronos.so` 185fps 弹幕引擎与 `:ijkservice` 离屏 `SurfaceTexture` 都会误入 `lybfghook`（被内部 `clock_nanosleep` 拖死，弹幕暴跌至 `0~60fps / 302.4ms` 卡顿，视频也跟着抖动）。
- **解法**：在 `src/main.cpp` 中识别 `APP_BILI_MAIN` / `APP_BILI_IJK`，将 `caller == "libchronos.so"` 的全部 EGL 调用（Create / MakeCurrent / SwapBuffers / Destroy，含 late-bypass 兜底）以及 `:ijkservice` 的非 HWC 离屏 Surface 全部旁路至原版 `libEGL.so`。
- **实测结果**：主页/非视频/弹幕恢复 **184.6~185Hz（`maxgap=5.4ms`）**，横竖屏多视频主体稳跑 **120.1~122.6fps（`>30ms=0`）**。

### 3.3 抖音直播全路径（`LivePlayActivity`，v1.2.0）
抖音直播实测存在 **3 种完全不同的渲染形态**，现已全部打通：
1. **绝大多数直播间（H.264/H.265 硬件解码直出，`src/live_bridge.h`）**：
   - **根因**：直播播放器把 `[BBQ] live-player-surface-*` 直接交给 `MediaCodec`（`c2.qti.hevc.decoder`，`NATIVE_WINDOW_API_MEDIA = 3`），零拷贝输出 `Y_CBCR_420_VENUS_UBWC` 直达 SurfaceFlinger，全程不经过 `eglSwapBuffers`。
   - **解法**：Inline hook `libstagefright.so` 的 5 参 `MediaCodec::configure`、`setSurface`、`stop`、`reset`、`release`。仅对 `APP_DOUYIN` 的解码器 + `GRALLOC_USAGE_HW_COMPOSER` 屏幕窗口启用代理，用 `AImageReader` 接住 `MediaCodec` 输出的 `AHardwareBuffer`，专职 GL 线程通过 `EGLImageKHR` + `GL_TEXTURE_EXTERNAL_OES` 零拷贝绘制到真 `Surface` 并调 `eglSwapBuffers` 进入 `lybfghook`（同时同步 `setBuffersGeometry` 为视频实际裁剪分辨率，由 HWC 硬件缩放省 4 倍 GPU）。
2. **极个别直播间（ByteVC2 / H.266 或 ByteVC1 CPU 软解直出，`src/sw_bridge.h`）**：
   - **根因**：高通硬件解码器不支持字节自研 ByteVC2（`ByteVC2_dec`，线程 `bvc2dec_routine` + `VOutle2-L20`），`libttmplayer.so` 改用 CPU 软解并通过 `libandroid.so` 的 `ANativeWindow_lock` + `ANativeWindow_unlockAndPost`（`NATIVE_WINDOW_API_CPU = 2`）直接往屏幕写 `RGBX_8888` 30fps 像素，绕过了 `MediaCodec` 和 `EGL`。
   - **解法**：Inline hook `libandroid.so` 的 `ANativeWindow_setBuffersGeometry`、`ANativeWindow_lock`、`ANativeWindow_unlockAndPost`，**仅匹配调用方为 `libttmplayer.so` / `libliveplayer2.so`** 的 HWC 屏幕窗口（绝不碰 `libanimax.so` / GIF / `Canvas.lockCanvas`）。返回三缓冲零撕裂 CPU 内存槽，在专职 GL 线程 `glTexSubImage2D` 上传并 `eglSwapBuffers` 进入 `lybfghook`；支持 1.5 秒空闲自动回收退出 + 外部接管即刻释放。实测 ByteVC2 连麦直播间稳跑 **120.0fps（每帧 8.33ms）**，方向/色彩/比例 100% 正确。
3. **双屏 / 分屏游戏+主播 / 连麦直播间（`src/main.cpp` Single Active FrameGen Guard）**：
   - **根因**：例如“上游戏（`1280x1206 fmt=2`）+ 下主播（`1200x675 fmt=4`）”在同一渲染线程里交替对两个真屏幕 `SurfaceView` 调 `eglSwapBuffers`，双双进入单通道的 `lybfghook` 导致每帧互相阻塞 **~75ms** 交替抽搐卡顿且光流互相污染。
   - **解法**：在 `route_swap_buffers` 加入单主视频动态互斥护栏：同一 350ms 活跃窗口内只允许 1 个主画面进入 `lybfghook`（优先级：`fmt != 4` 高于 `fmt == 4`，同级时面积显著大者胜出），副画面自动动态旁路至原版 `eglSwapBuffers` 原生流畅播放；切房间或旧窗口销毁/停更 >350ms 后无缝交接，且单画面永不误伤。

### 3.4 官方 Telegram（`org.telegram.messenger`，v1.3.0）
- **根因**：Telegram 13.4.6 主窗口 UI 走 `Skia (Vulkan)`，而全屏播放器 `PhotoViewer` 使用 `ExoPlayer` + `MediaCodec`（`c2.qti.av1.decoder` / `c2.qti.avc.decoder`），**先用离屏 dummy `SurfaceTexture`（`1x1 usage=0x100`）调 `configure`，约 50~180ms 后再调 `setOutputSurface`（C++ 层即 `MediaCodec::setSurface`）切换到原生 `SurfaceView`（`1200x2608 usage=0x900`）直出 SurfaceFlinger**，全程不经过 `eglSwapBuffers`，所以 LYB 配 `libname=libEGL.so` 完全收不到帧。
- **解法**：**无需任何 LSPosed 插件**，直接在 `src/main.cpp` 匹配 `APP_TELEGRAM`，并在 `src/live_bridge.h` 的 `hook_mc_set_surface` 增加 `g_allow_late_setsurf_bridge` 迟到接入逻辑（当 `configure` 未建桥、但 `setSurface` 切换到 `HW_COMPOSER` 屏幕 `SurfaceView` 时热切创建 `Bridge` 并接入 `AImageReader` 代理）。
- **Android 17 CFI 关键避坑**：Zygisk 匿名内存映射 `.so` 的函数指针被系统 `libmediandk.so`（`AImageReader::CallbackHandler::onMessageReceived`）回调时，会触发 `bionic/libdl.so __cfi_slowpath` 读取 `cfi_shadow` 崩溃（`SIGSEGV SEGV_ACCERR`）。现已**彻底移除 `AImageReader_setImageListener` 跨库回调**，改为 `bridge_gl_thread` 内自适应 `pthread_cond_timedwait` 轮询（有帧立即追平、无帧休眠 3~8ms），**抖音硬解直播 + Telegram 双双 100% 免疫 CFI 崩溃**。
- **实测结果**：连续切换 AV1 / AVC 的 `1080x1920`、`1080x1912`、`720x1216`、`1920x1080`（含 8px 裁剪）视频全部零崩溃、零黑屏；视频层实测 **`avg=8.30ms (120.5fps)`、`>30ms=0`**（OSD 显示 `31 | 124 | 185 | GL`），屏幕保持 **185Hz**，进度条/快进提示/聊天界面完全不受补帧干扰。

### 3.5 智能省电轮询 + 动态包名 + KernelSU WebUI（v1.4.0）
- **智能省电轮询（`src/live_bridge.h`）**：基于帧间隔 EMA 自动估计帧率（适配 24/25/30/60fps），刚画完一帧先睡 ~55% 周期（clamp 4..20ms），暂停/缓冲 `>250ms` 退避至 `16ms`、`>2s` 退避至 `80ms`，每 300 帧打印一次 `PACING` 统计。Telegram 实测：`ema=32.3ms empty_polls/frame=5.21`（空轮询砍半以上）。
- **动态包名配置（`src/main.cpp`）**：路径 `/data/adb/lybfg_douyin_fix/packages.txt`，支持 `egl / live / late / sw / off`，可追加新 App 或覆盖/禁用内置规则；**强停重开对应 App 即热生效，无需重启手机**。
- **Android 17 SELinux 避坑（关键！）**：`u:r:zygote:s0` 被系统禁止直接读取 `adb_data_file`（`/data/adb/`）和 `shell_data_file`（`/data/local/tmp/`）。通过实现官方 **`zygisk_companion_entry` + `connectCompanion`** 由 root 守护端代读 `packages.txt`，零 SELinux 策略改动、实测 **零 `avc: denied`**。
- **KernelSU 极简 WebUI（`module/webroot/index.html`）**：无外部依赖单文件 HTML（自动适配深浅色模式），支持 5 个独立开关、Base64 安全保存 `packages.txt`、一键刷新最近 60 条 `LybFgFix` 日志。

---

## 4. 已验证的 Android 17 / ARM64 系统 ABI 速查表

> 所有偏移均直接反汇编自本机 `/system/lib64/` 二进制文件（此前反汇编检查过的库曾缓存在上一会话 scratch 目录；如新会话需再次查看，直接 `adb pull /system/lib64/<lib>.so` 即可）。

| 目标 | 验证结论 |
| :--- | :--- |
| `ANativeWindow::query` | 偏移 **`+0x90`**（`libandroid.so <ANativeWindow_getWidth>`） |
| `ANativeWindow::perform` | 偏移 **`+0x98`**（`libandroid.so <ANativeWindow_lock/unlockAndPost>`） |
| `android::Surface*` ↔ `ANativeWindow*` | **`+0x10`** 偏移！（`libgui.so <Surface::hook_query>` 有 `sub x21, x0, #0x10`）。必须使用 `surface_to_anw(s) = (uint8_t*)s + 0x10` 与 `anw_to_surface(w) = (uint8_t*)w - 0x10`，**切忌直接强转，否则必在 `hook_lockBuffer_DEPRECATED` 触发 SIGSEGV**！ |
| `libstagefright.so` `MediaCodec` 5 个 Hook 目标 | 5 参 `configure` (`_ZN7android10MediaCodec9configureERKNS_2spINS_8AMessageEEERKNS1_INS_7SurfaceEEERKNS1_INS_7ICryptoEEERKNS1_INS_8hardware3cas6native4V1_012IDescramblerEEEj`)、`setSurface`、`stop`、`reset`、`release` 前 16 字节均以 `paciasp` 开头，**0 条 PC 相对指令**；`const sp<T>&` 为指向 `T*` 的 8 字节指针。 |
| `libandroid.so` `ANativeWindow_lock` / `unlockAndPost` | `ANativeWindow_lock` 仅 24B、`ANativeWindow_unlockAndPost` 仅 16B，无法做 `+16` 跳板；它们逐指令等价于 `win->perform(win, 11, buf, bounds)` 与 `win->perform(win, 12)`，因此采用 16B 直跳 Hook + 原生调用 `perform(11/12)`。`ANativeWindow_setBuffersGeometry` 为 144B，前 16B 无 PC 相对指令，可用标准跳板。 |

---

## 5. 高价值避坑黑名单（新会话必看！）

1. **LYB 配置文件不能用 shell 直接改**：直接修改 `/data/data/com.lybxlpsv.framegen/files/cfg/30d8f6f4...` 不会同步到 `lybfghook`（`zn-zygisk-companion64` 仅在 LYB FrameGen App UI 点击保存时生效）。如需改某 App 的 Game Lib 或开关，**直接请用户在 LYB App UI 里选择并保存**。
2. **Zygisk Next 1.5.2 必须重启手机才加载新 `.so`**：开机时 Zygisk Next 会缓存模块 `.so` 的 fd，只覆盖 `.so` 重开 App 仍会映射到旧 `(deleted)` inode。标准更新流程：`build_and_pack.ps1` → `adb push` → `ksud module install` → 征得用户同意后 `adb reboot`。
3. **绝对禁止依赖 `libc++_shared.so`**：编译参数必须保留 `-nostdlib++`，且每次都核验 `llvm-readelf -d` 的 `NEEDED` 仅有 `liblog.so / libdl.so / libm.so / libc.so` 和导出符号 `zygisk_module_entry`。
4. **不要在 `postAppSpecialize` 用 `/proc/self/cmdline` 判包名**：此时进程名可能未切完，必须坚持在 `preAppSpecialize` 用 `args->nice_name` 匹配。
5. **Zygisk 模块禁用跨 DSO 回调给开启 CFI 的系统库**：如 `libmediandk.so` 的 `AImageReader_setImageListener` 会触发 `libdl.so __cfi_slowpath` 访问 `cfi_shadow` 崩死（`SEGV_ACCERR`）；统一改用工作线程自适应轮询。
6. **Android 17 `u:r:zygote:s0` 禁读 `/data/adb/` 和 `/data/local/tmp/`**：在 `preAppSpecialize` 里如需读取模块配置文件，必须走官方 Zygisk `connectCompanion` + `zygisk_companion_entry`（root 守护端），否则必触发 `avc: denied`。
7. **Windows PowerShell 5.1 & ADB 命令坑**：
   - Shell 是 Windows PowerShell 5.1，**不能用 `&&` / `||`**（用 `;` 并检查 `$LASTEXITCODE`）。
   - 多行 root 命令请用 `@' ... '@ | & $adb shell su` 管道，不要写 `su -c "a; b"`（`;` 会在 `su` 外裂开）。
   - 截屏请 `screencap -p /data/local/tmp/x.png` 后 `adb pull`，不要用 `exec-out > x.png`（会被 PS 5.1 转成 UTF-16LE 损坏）。
   - NDK r28 的 `llvm-objdump` 请用 `--start-address` / `--stop-address`，不要用 `--disassemble=<sym>`。
   - 抖音冷启动刚进 `SplashActivity` 时深链 `snssdk1128://live` 可能被开屏广告拦住，等 4 秒热启动后再发一次即可稳定进 `LivePlayActivity`。
   - 测 SurfaceFlinger 层帧率时，层名常含空格（如 `[BBQ] live-player-surface-13#331#332`），shell 变量务必加双引号 `"$LAYER"`。

---

## 6. 常用命令速查（编译 / 刷入 / 调试 / 热开关）

- **一键编译并打包（自动读取 `module/module.prop` 版本号）**：
  ```powershell
  Set-Location 'F:\AI\Projects\Frame gen Fix'
  powershell -ExecutionPolicy Bypass -File .\build_and_pack.ps1
  ```
- **刷入测试机（需随后重启生效）**：
  ```powershell
  $adb = 'C:\Android\sdk\platform-tools\adb.exe'
  & $adb push 'F:\AI\Projects\Frame gen Fix\Releases\LYBFGVideoGuard_lybfg_douyin_fix_v1.4.0.zip' /data/local/tmp/lybfg.zip
  @'
  ksud module install /data/local/tmp/lybfg.zip
  '@ | & $adb shell su
  ```
- **查看模块实时日志**：
  ```sh
  su -c "logcat -d -b all | grep LybFgFix | tail -n 50"
  ```
- **独立热开关（无需重启，重开 App 即生效）**：
  ```sh
  su -c "touch /data/local/tmp/lybfg_fix.off"   # 关总模块（纯透传给 lybfghook）
  su -c "touch /data/local/tmp/lybfg_live.off"  # 仅关抖音直播桥（硬解+软解）
  su -c "touch /data/local/tmp/lybfg_sw.off"    # 仅关抖音 ByteVC2 软解桥
  su -c "touch /data/local/tmp/lybfg_tg.off"    # 仅关 Telegram 补帧适配
  su -c "touch /data/local/tmp/lybfg_dyn.off"   # 仅关 packages.txt 动态包名规则
  su -c "rm -f /data/local/tmp/lybfg_fix.off /data/local/tmp/lybfg_live.off /data/local/tmp/lybfg_sw.off /data/local/tmp/lybfg_tg.off /data/local/tmp/lybfg_dyn.off" # 全部恢复
  ```

---

## 7. 后续可推进方向（Backlog）

1. **WebUI 可视化 App 选择器（下次更新优先做！）**：
   - 在 `module/webroot/index.html` 中优化 `packages.txt` 动态包名添加体验：**自动扫描手机已安装第三方 App，展示真实应用图标、原始应用名和包名**（支持搜索筛选、点选勾选/切换 `egl` / `live` / `late` / `sw` / `off` 规则并一键保存写入 `/data/adb/lybfg_douyin_fix/packages.txt`）。
   - 实现思路：优先使用 KernelSU WebUI 原生 API（`listPackages` / `getPackagesInfo` / `ksu://icon/<pkg>` 图标加载，如当前 KSU 版本不支持再走 shell `pm list packages -3` + 图标提取兜底），免安装独立 App。
2. **适配更多视频 / 直播 App**（如小红书、快手、腾讯视频、爱奇艺、虎牙/斗鱼等）：
   - 先用纯观测调查（查 LYB 配置是否挂钩了 `libEGL.so`、查 `dumpsys SurfaceFlinger` 图层格式是 `RGBA_8888_UBWC` 还是 `VENUS_UBWC` 还是 `RGBX_8888`、查有没有离屏 Surface / 弹幕引擎 / 副屏冲突），再从 `main` 开 `feat/<app>-support` 分支开发。
2. **跨机型 / 跨 Android 版本通用加固（适合对外公开发布）**：
   - 在 `build_orig_trampoline` 和 `install_inline_hook` 拷贝前 16 字节前，做 ARM64 指令检查（检测是否含 `adr`/`adrp`/`b`/`bl`/`cbz`/`ldr literal` 等 PC 相对指令，发现则安全回退不崩溃）；
   - 兼容 Dobby 4 字节短跳（`b imm26`）与 `x16` 跳板；
   - 运行期自动探测 `Surface* <-> ANativeWindow*` 偏移量（而非硬编码 `+0x10`）以兼容不同 Android 大版本。
3. **动态包名配置**：支持从 `/data/adb/lybfg_douyin_fix/packages.txt` 读取自定义目标包名与规则，减少改代码重编译成本。
