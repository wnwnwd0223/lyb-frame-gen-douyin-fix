# LYB FG Video Guard (`lybfg_douyin_fix`)

配合 **LYB FrameGen (`lybfghook`)** 使用的轻量级 Zygisk API v4 伴侣模块，当前版本 **`v1.5.0`**，全面适配 **抖音短视频 + 抖音直播（硬解 / ByteVC2 软解 / 双屏分屏）+ 官方 B 站（哔哩哔哩）+ 官方 Telegram（全屏视频）+ 自定义动态包名**，并自带 **KernelSU 可视化 App 选择器 WebUI** 与 **智能省电轮询**，解决视频补帧场景下的核心痛点：

- **抖音短视频（`com.ss.android.ugc.aweme`）**：消除离屏 `SurfaceTexture` 引发的双重补帧、左下角双层 OSD 叠层、部分分辨率重影鬼影以及 `60~104ms` 周期性卡顿。
- **抖音直播（`LivePlayActivity`）**：
  - **硬解直播间（`LiveBridge`）**：将 `MediaCodec` 直出零拷贝硬件流通过 `AImageReader -> AHardwareBuffer -> EGLImage -> GLES OES -> eglSwapBuffers` 无缝送入 `lybfghook`，实现稳定 **120fps** 补帧；
  - **ByteVC2 / ByteVC1 软解直播间（`SwBridge`）**：拦截 `libttmplayer.so` 对屏幕窗口的 `ANativeWindow_lock / unlockAndPost` CPU 直写路径，通过三缓冲零撕裂中转到 GPU 纹理 + `eglSwapBuffers`，同样稳跑 **120fps**；
  - **双屏 / 分屏 / 连麦直播间护栏**：单主视频互斥机制，防止“上游戏 + 下主播”或双人连麦时双路抢占单通道补帧引擎导致的 `75ms` 交替冻结卡顿，主画面独占 120fps 补帧、副画面原生流畅渲染。
- **官方 B 站（`tv.danmaku.bili` & `tv.danmaku.bili:ijkservice`）**：
  - 旁路 B 站 `libchronos.so` 弹幕渲染引擎与 `:ijkservice` 离屏 `SurfaceTexture`，**保留非视频页面与弹幕 185Hz（原生高刷）满帧流畅**，同时让视频主体稳定补帧至 **120fps**。
- **官方 Telegram（`org.telegram.messenger`）**：
  - 接管全屏播放器（`PhotoViewer`）从离屏 dummy `SurfaceTexture` 动态 `setSurface` 切换到 `SurfaceView` 的 `MediaCodec` 硬解流，通过 **CFI 安全的自适应轮询 `AImageReader` → `EGLImage` → `GLES OES` → `eglSwapBuffers`** 送入 `lybfghook`，**仅全屏视频稳定补帧至 120fps**，聊天列表、控制栏与进度条保持原生 **185Hz** 且零干扰。
- **动态包名配置 + 智能省电轮询 + KernelSU 可视化 WebUI（v1.4.0 ~ v1.5.0）**：
  - **智能省电轮询**：`LiveBridge` 按视频帧间隔（EMA）动态休眠约 `55%` 周期（暂停 >2s 自动退避到 `80ms`），有效减少一半以上无效 CPU 唤醒；
  - **动态包名（`packages.txt`）**：通过官方 **Zygisk Companion** 读取 `/data/adb/lybfg_douyin_fix/packages.txt`（16KB 循环读取 + 行内 `#` 注释 + 同名后写覆盖，兼容 Android 17 SELinux），**加/改/关自定义 App 规则无需改代码重编译、无需重启手机**；
  - **KernelSU 可视化 App 选择器 WebUI**：3 标签页（**应用规则 / 开关与日志 / 原文编辑**），自动扫描手机第三方/系统应用并加载**真实图标、原始应用名、包名与版本号**，支持搜索、一键预设、非破坏性保留注释原子保存与日志筛选复制。
- **跨机型与打包加固（v1.5.0）**：
  - ARM64 Hook 序言新增 PC 相对指令安全检查（`ADR`/`ADRP`/`B`/`BL`/`B.cond`/`CBZ`/`TBZ`/`LDR literal`），遇到不安全序言自动拒绝并记录日志不崩溃；`MC_CFG` 表满零泄漏回退；打包自动校验双导出符号、拦截误夹带媒体文件并自动转 LF 换行。

---

## 工作原理概览

```mermaid
flowchart TD
    A["应用启动 (preAppSpecialize 精准匹配目标包名)"]
    A --> B["接管 lybfghook 对 libEGL.so 的 4 个 Hook 槽位"]
    B --> C{"EGLSurface 智能分流"}
    C -->|"离屏 SurfaceTexture (!HW_COMPOSER)<br/>小尺寸窗口 / B站 libchronos.so 弹幕"| D["直走原版 libEGL.so 跳板<br/>(原生 185Hz，不进补帧)"]
    C -->|"屏幕主视频 Surface (HW_COMPOSER)<br/>单主视频互斥护栏"| E["进入 lybfghook 光流补帧<br/>(稳跑 120fps)"]
    C -->|"双屏/连麦并发副画面"| D

    A -->|"抖音 / Telegram"| F["LiveBridge: MediaCodec 直出/迟到接入桥<br/>(CFI 安全轮询 AImageReader -> EGLImage OES)"]
    A -->|"仅抖音进程"| G["SwBridge: ByteVC2/CPU 软解桥<br/>(ANativeWindow_lock -> 三缓冲 GL2D)"]
    F -->|"eglSwapBuffers"| C
    G -->|"eglSwapBuffers"| C
```

- **精准作用域**：内置支持 `com.ss.android.ugc.aweme`、`tv.danmaku.bili`、`tv.danmaku.bili:ijkservice`、`org.telegram.messenger`，并可通过 `/data/adb/lybfg_douyin_fix/packages.txt` 按需扩展或覆写，其他应用与系统服务零干扰。
- **零外部库依赖**：`-nostdlib++` 编译，动态依赖仅 `liblog.so` / `libdl.so` / `libm.so` / `libc.so`，所有 NDK / EGL / GLES2 API 运行期动态解析。

---

## 适用环境

- **架构**：`arm64-v8a`
- **Root 框架**：Magisk / KernelSU / KernelSU-Next / APatch（需开启 Zygisk / Zygisk Next / ReZygisk）
- **补帧模块**：已安装并启用 `lybfghook`（LYB FrameGen）
- **实测机型**：Redmi K100 Pro Max（`songyuan`，高通 `canoe`，Android 17 / HyperOS 4，Zygisk Next 1.5.2，`lybfghook v0.6.4300_public`）

> **安全与兼容提示**：本模块不修改任何系统分区与开机脚本，自带秒级热开关；跨版本旧版 Android 若遇不兼容或异常，用下方热开关命令即可即时停用，绝不会导致变砖。

---

## 安装与配置（傻瓜式步骤）

### 第一步：刷入模块
1. 前往本仓库右侧 **[Releases](../../releases)** 页面，下载最新版 `LYBFGVideoGuard_lybfg_douyin_fix_v1.5.0.zip`。
2. 打开 **Magisk / KernelSU / APatch** →「模块」→「从本地安装」，选择下载的 zip 刷入。
3. **重启手机**一次使 Zygisk 模块生效。

### 第二步：在 LYB FrameGen App 中配置目标应用（重要）

> **注意**：请务必直接在 **LYB FrameGen App 界面** 中修改并点击保存，直接改底层配置文件可能不会同步到 `lybfghook`。

1. **抖音（`com.ss.android.ugc.aweme`）**：
   - **开启帧生成**：勾选
   - **Game Lib**：`(GL) libttmplayer.so`
   - **Mode**：`GPU (Recommended)`
   - **Refining Mode**：`Disabled`
   - **OSD**：可按个人喜好开启或关闭
2. **哔哩哔哩（`tv.danmaku.bili`）**：
   - **开启帧生成**：勾选
   - **Game Lib**：**必须选择 `(GL) libchronos.so`**（切勿保持默认 `Vulkan`，否则 `lybfghook` 不会挂钩 `libEGL.so`；本模块会自动把 `libchronos.so` 弹幕分流回原生 185Hz，同时让视频走 120fps 补帧）
   - **Mode**：`GPU (Recommended)`
   - **Refining Mode**：`Disabled`
3. **Telegram（`org.telegram.messenger`）**：
   - **开启帧生成**：勾选
   - **Game Lib**：`(GL) libEGL.so`
   - **Mode**：`GPU (Recommended)`
   - **Refining Mode**：`Disabled`
   - **帧率参考**：`fpslimit=30`、`fgcount=3`（30fps → 120fps）

---

## 热开关与排障命令（无需重启，重开 App 即生效）

```sh
# 1. 一键停用整个保护模块（恢复 lybfghook 原始行为）
su -c "touch /data/local/tmp/lybfg_fix.off"

# 2. 仅停用抖音直播桥（保留抖音短视频与 B 站保护）
su -c "touch /data/local/tmp/lybfg_live.off"

# 3. 仅停用抖音 ByteVC2 CPU 软解桥（保留硬解直播桥）
su -c "touch /data/local/tmp/lybfg_sw.off"

# 4. 仅停用 Telegram 补帧适配
su -c "touch /data/local/tmp/lybfg_tg.off"

# 5. 仅停用 packages.txt 中的自定义动态包名规则
su -c "touch /data/local/tmp/lybfg_dyn.off"

# 恢复全部功能
su -c "rm -f /data/local/tmp/lybfg_fix.off /data/local/tmp/lybfg_live.off /data/local/tmp/lybfg_sw.off /data/local/tmp/lybfg_tg.off /data/local/tmp/lybfg_dyn.off"

# 查看模块实时工作日志
su -c "logcat -d -b all | grep LybFgFix | tail -n 40"
```

---

## 从源码构建

本机配置好 Android NDK（默认脚本指向 NDK r28）后，在项目根目录执行：

```powershell
powershell -ExecutionPolicy Bypass -File .\build_and_pack.ps1
```

脚本会自动使用 `-nostdlib++` 编译 `arm64-v8a.so`，自动校验 ELF `NEEDED`（不含 `libc++_shared.so`）与 `zygisk_module_entry` 导出符号，并按 `module/module.prop` 版本号打包输出至 `Releases/` 目录。

---

## License

[MIT](LICENSE)
