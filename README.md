# LYB FG Douyin Guard (`lybfg_douyin_fix`)

解决 **LYB FrameGen (`lybfghook`)** 在刷抖音（`com.ss.android.ugc.aweme`）时出现的三类典型故障的轻量级 Zygisk 伴侣模块：

1. **左下角帧率 OSD 叠层**：同一画面上叠加一大一小两层错位 OSD（甚至底层显示 `60 | GL`、上层显示 `120 | GL`）。
2. **部分视频补帧错乱 / 严重重影鬼影**：特定分辨率视频（常见 `1080x1920`、`1080x2340`、`864x1152`）出现双影或画面异常。
3. **周期性卡顿与帧率腰斩**：视频源帧率跌至 `12~14fps`，每输出 4 帧后停顿 `60~100ms`。

---

## 问题根因

`lybfghook` 对进程内全局 `/system/lib64/libEGL.so`（`eglCreateWindowSurface` / `eglDestroySurface` / `eglMakeCurrent` / `eglSwapBuffers`）执行了 Dobby inline hook。

抖音在播放触发超分 / 后处理管线的视频时，会串联使用 **两级 `EGLSurface`**：

```mermaid
flowchart LR
    A["libttmplayer.so<br/>离屏 SurfaceTexture (usage=0x100, 720p)"]
    -->|"第 1 次 eglSwapBuffers"| B["TextureRender / libandroid_runtime.so<br/>1.5x 超分到 [BBQ] ttPlayer (usage=0x900, 1080p)"]
    -->|"第 2 次 eglSwapBuffers"| C["SurfaceFlinger 上屏"]
```

- **修复前**：`lybfghook` 未区分离屏 `SurfaceTexture` 与主屏窗口，对两级 `eglSwapBuffers` **各做了一次光流补帧并各画了一遍 OSD**，导致前级 OSD 被超分放大垫底、前级插帧被二次光流算炸、两级队列互相阻塞暴卡。
- **本模块做法**：
  - 仅在 `preAppSpecialize` 精确匹配 `com.ss.android.ugc.aweme` 时激活（其他应用与系统服务零注入、零影响）；
  - 还原 `/system/lib64/libEGL.so` 原始 16 字节指令跳板，并在 `lybfghook` 挂钩后接管其跳转槽位；
  - 通过 `ANativeWindow::query(NATIVE_WINDOW_CONSUMER_USAGE_BITS)` 识别不含 `GRALLOC_USAGE_HW_COMPOSER (0x800)` 的离屏 `SurfaceTexture` 及小尺寸 Surface，将其直接路由至原始未 hook 的 `libEGL.so`，**仅让真正上屏的主视频窗口进入 `lybfghook`**，同时加线程级重入保护。

---

## 适用环境

- **架构**：`arm64-v8a`（64 位抖音）
- **Root 框架**：Magisk / KernelSU / KernelSU-Next / APatch（需开启 Zygisk / Zygisk Next / ReZygisk）
- **补帧模块**：已安装并启用 `lybfghook`（LYB FrameGen）
- **实测机型**：Redmi K100 Pro Max（`songyuan`，高通 `canoe`，Android 17 / HyperOS V816，Zygisk Next 1.5.2，`lybfghook v0.6.4300_public`）

> **跨版本提示（v1.0.0）**：本版本跳板直接复用 `/system/lib64/libEGL.so` 4 个函数前 16 字节（Android 15~17 含 PAC 机型通常无 PC 相对指令，运行稳定）。个别旧版 Android（如 Android 13/14）若前 16 字节含 PC 相对指令可能不兼容；如遇抖音闪退，用下方热开关命令即可秒关，不会导致变砖。跨机型通用加固已在 `v1.1.0` 计划中（见 [HANDOFF.md](HANDOFF.md)）。

---

## 安装与使用（傻瓜式步骤）

### 第一步：刷入模块
1. 前往本仓库右侧 **[Releases](../../releases)** 页面，下载 `LYBFGDouyinGuard_lybfg_douyin_fix_v1.0.0.zip`。
2. 打开 **Magisk / KernelSU / APatch** ->「模块」->「从本地安装」，选中刚下载的 zip 刷入。
3. **重启手机**一次使 Zygisk 模块生效。

### 第二步：调整 LYB FrameGen 中的抖音配置（非常重要）
不要在抖音里写死 `30 -> 120`（`fpslimit=30;fgcount=3`）或固定 `framepace=4`，否则 24/25/60fps 视频和图文仍会卡顿。推荐配置：

- **Mode（模式）**：`GPU (Recommended)`（`method=3`）
- **Preset（预设）**：`Auto Uncapped (For Video Player)`（`fgcount=-3`，不要开 FPS Limit）
- **Frame Pacing**：`Auto v3`（`framepace=-1000`）
- **FPS Threshold（跳过阈值）**：`20fps`（`skipfg=50`，防止图文/低帧率画面误补帧卡顿）
- **Refining Mode**：`Disabled`（`a640c=0`，减少伪影与算力开销）
- **Library Name**：`libttmplayer.so`
- **Overlay（OSD）**：先开启 `Show FPS, Refresh Rate, API`（`debugui=13`）确认单层无叠层、满帧流畅后，日常可按喜好改为 `Disabled`（`debugui=0`）

### 第三步：屏幕刷新率建议
如果你的屏幕支持 `144Hz / 165Hz / 185Hz`，建议用刷新率工具（如 RRS 单应用刷新率）将**抖音前台设为 `120Hz`**、退出后恢复最高刷新率，与 `24/30/60 -> 120fps` 完美整除，避免非整数分频抖动。

---

## 热开关、调试与兜底命令（无需重启手机）

```sh
# 临时停用本模块旁路（恢复 lybfghook 原始行为，重开抖音生效）
su -c "touch /data/local/tmp/lybfg_fix.off"

# 重新启用
su -c "rm -f /data/local/tmp/lybfg_fix.off"

# 查看实时 EGLSurface 分流日志（确认 composer=0 已被 bypass=1）
su -c "logcat -d -b all | grep LybFgFix | tail -n 30"

# 切换运行模式（默认 1）
# 0 = 纯观测日志（不拦截）
# 1 = 绕过非 HW_COMPOSER 离屏 Surface 与小窗（推荐默认）
# 2 = 在 1 基础上仅允许最新活跃主屏窗口走 lybfghook
su -c "echo 1 > /data/local/tmp/lybfg_fix.mode"
```

---

## 从源码构建

本机配置好 Android NDK（默认脚本路径指向 NDK r28）后，在项目根目录执行：

```powershell
powershell -ExecutionPolicy Bypass -File .\build_and_pack.ps1
```

脚本会自动使用 `-nostdlib++` 编译 `arm64-v8a.so`、校验 `NEEDED` 不包含 `libc++_shared.so`、校验 `zygisk_module_entry` 导出符号，并打包生成标准刷机 zip。

更多底层排查细节、实测对比数据、避坑记录与 `v1.1.0` 开发计划请参阅 [HANDOFF.md](HANDOFF.md)。

---

## License

[MIT](LICENSE)
