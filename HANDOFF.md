# LYB FrameGen 抖音补帧故障排查与根治交接包（Agent Handoff）

> **当前状态**：`v1.0.0` 已在真机（红米 K100 Pro Max / `songyuan`，Android 17 / HyperOS V816）完成根因定位、原生 Zygisk 伴侣模块落地与 12+ 条连刷验收，用户侧已正常使用。  
> **交接目标**：让接手的 Agent 在无需重新踩坑的前提下，快速理解底层根因、已部署改动、本机工具链，并可直接推进 `v1.1.0` 跨机型/跨 Android 版本通用化或适配其他 App。

---

## 1. 环境与工具链速查

| 项目 | 实测值 / 路径 |
| :--- | :--- |
| 测试设备 | `M098FE` / `songyuan`（红米 K100 Pro Max），高通 `canoe`，Android 17，HyperOS `V816`，屏幕 `1200x2608`（支持 `60/90/120/144/165/185 Hz`） |
| Root / Zygisk | KernelSU (`32680`) + Zygisk Next `1.5.2 (864-a4a72ce-release)` + `hybrid_mount` |
| 目标补帧模块 | `lybfghook` `v0.6.4300_public`（`/data/adb/modules/lybfghook/zygisk/arm64-v8a.so`），配套 App `com.lybxlpsv.framegen` |
| 目标应用 | 抖音 `com.ss.android.ugc.aweme`（测试版本 `41.0.0`，arm64-v8a） |
| 刷新率控制 | `RRS` `1.4.9`（`/data/adb/RRS/config`、`/data/adb/RRS/AppList`、`RRS_Daemon`） |
| 本机 ADB | `C:\Android\sdk\platform-tools\adb.exe`（不在默认 `PATH` 中，调用需写绝对路径） |
| 本机 NDK | `C:\Android\sdk\ndk\28.2.13676358\toolchains\llvm\prebuilt\windows-x86_64\bin\`（`aarch64-linux-android30-clang++.cmd` / `llvm-readelf.exe` / `llvm-objdump.exe`） |
| 手机备份路径 | `/data/local/tmp/lyb_diag_backup_20261212/`（含原版 `lyb_cfg.orig`、`rrs_config.orig`、`AppList.orig`、`99-fg-guard.sh.orig`） |

---

## 2. 实锤根因（含反证排错记录）

### 2.1 主因：抖音二段式超分渲染 + `lybfghook` 全局劫持 `libEGL.so` 导致双重补帧与双层 OSD

通过反汇编设备 `/system/lib64/libEGL.so` 与实时 `/proc/<pid>/mem` 读取，确认 `lybfghook` 使用 Dobby 对进程内全局 `/system/lib64/libEGL.so` 的 **4 个函数**打了 16 字节绝对跳 inline hook：

- `eglCreateWindowSurface`（本机偏移 `0x21e48`）
- `eglDestroySurface`（本机偏移 `0x2205c`）
- `eglMakeCurrent`（本机偏移 `0x222dc`）
- `eglSwapBuffers`（本机偏移 `0x226c0`）

每个入口均被覆写为固定 16 字节跳板：
```text
+0x00: 58000051  ldr x17, #8
+0x04: d61f0220  br  x17
+0x08: <8-byte target address in lybfghook arm64-v8a.so>
```

在抖音播放视频时，存在三条渲染路径：

```mermaid
flowchart LR
    subgraph P1["路径 A：单级 GL 渲染（1467x2608 / 1200x675）"]
        A1["MediaCodec 硬解 -> SurfaceTexture"] --> A2["eglSwapBuffers 1次 -> [BBQ] ttPlayer (usage=0x900)"]
        A2 --> A3["lybfghook 拦截 1次：单层 OSD + 满速 120fps"]
    end

    subgraph P2["路径 B：二段超分渲染（720p -> 1080x1920 / 1080x2340 / 864x1152）— 原故障路径"]
        B1["libttmplayer.so -> 离屏 SurfaceTexture (usage=0x100, composer=0, 720p)"]
        B1 -->|"第1次 eglSwapBuffers (被 lyb 拦截：画大号 OSD + 1次光流补帧)"| B2["libandroid_runtime.so / TextureRender 1.5x 超分"]
        B2 -->|"第2次 eglSwapBuffers -> [BBQ] ttPlayer (usage=0x900, composer=1, 1080p)"| B3["lyb 再次拦截：画小号 OSD + 2次光流补帧 -> 叠层 + 鬼影 + 60~104ms 暴卡"]
    end

    subgraph P3["路径 C：硬解直通（1440x2560 等）"]
        C1["MediaCodec 直接 queueBuffer -> SurfaceView"] --> C2["不经过 EGL，原生 30/60fps 直通"]
    end
```

`LybFgFix` 实时日志实锤（同一视频播放期间）：
```text
CREATE surf=0x72770a2be0 win=0x721784f500 720x1560  usage=0x100 composer=0 bypass=1 caller=libttmplayer.so
CREATE surf=0x72770dcff0 win=0x72178501e0 1200x2600 usage=0x900 composer=1 bypass=0 caller=libandroid_runtime.so
SWAP#60 surf=0x72770a2be0 q=720x1560  composer=0 bypass=1 caller=libttmplayer.so
SWAP#60 surf=0x72770dcff0 q=1080x2340 composer=1 bypass=0 caller=libandroid_runtime.so
```

- **为什么左下角 OSD 大小错位叠层（甚至出现底层 `60|GL` 叠上层 `120|GL`）**：第 1 级离屏 720p 上画的 OSD 被第 2 级超分放大 1.35x~1.5x 铺底（且离屏 Surface 拿不到真实刷新率有时显示 `60`），第 2 级在 1080p 上再叠画一层小号 OSD（`120`）。
- **为什么部分视频补帧严重重影/鬼影**：第 1 级光流中间帧（含已烧录 OSD）被送进第 2 级二次做光流估算，运动向量彻底失真。
- **为什么视频周期性卡顿（源帧率跌到 12~14fps，每 4 帧停顿 60~104ms）**：两级 `lybfghook` 串联互相阻塞队列并双倍争抢 GPU。

> [!IMPORTANT]
> **重要反证（避坑记录）**：此前设备上存在脚本 `/data/adb/service.d/99-fg-guard.sh`，其注释误判问题源于 `bytehook-plt-trampolines` 累积。本次对照实验已证伪该归因：`bytehook-plt-trampolines` 是抖音自带 `libbytehook.so` 分配的；在 `tramp=3/4` 状态下，单级渲染视频（`1467x2608` / `1200x675`）依然保持单层 OSD + `120.0fps` 满速；而在 `tramp=2` 时只要撞到二段超分视频（`864x1152` / `1080x1920`），无论 `method=0/3`、`fiwa=0/1`、`glhookpresent=0/1` 均 100% 必现双层 OSD 与卡顿。

### 2.2 次因：参数与刷新率双重冲突

1. **旧 `lybfghook` 配置写死 `30 -> 120`**：原配置 `fgcount=3;fpslimit=30;framepace=4` 导致 24/25fps 视频周期顿挫、60fps 视频被强行限速、低帧率/图文误补帧。
2. **屏幕刷新率冲突**：`/data/adb/RRS/AppList` 原先将抖音放在 `# 游戏` 段并锁定 `185Hz`，而 `lybfghook` 全局配置 `screenrefresh=120.0`（`185 / 120 = 1.542`，导致约 23% 帧节奏错位抖动）；此外 `RRS/config` 的 `anim_boost=cap` 会在启动抖音时触发 `anim boost 185Hz` 并卡在 185Hz 无法回落 `120Hz`。

---

## 3. 已落地的完整解决方案

### 3.1 原生 Zygisk 伴侣模块 `lybfg_douyin_fix`（`v1.0.0`）

- 手机部署位置：`/data/adb/modules/lybfg_douyin_fix/`（`module.prop` + `zygisk/arm64-v8a.so`，权限 `0755/0644`，SELinux `u:object_r:system_file:s0`）。
- 完整源码位于交接包 [src/main.cpp](src/main.cpp)。
- **核心机制**：
  1. **精准进程过滤**：在 Zygisk API v4 `preAppSpecialize` 中通过 `AppSpecializeArgs::nice_name` 精确匹配 `com.ss.android.ugc.aweme`；非目标进程直接返回，零开销零风险。
  2. **原始函数跳板还原**：直接从磁盘 `/system/lib64/libEGL.so` 解析 `PT_LOAD` 读出 4 个函数的前 16 字节原始指令，在 `mmap` RWX 页构建未 hook 跳板（`orig_*`），不受与 `lybfghook` 加载先后顺序影响。
  3. **原子接管 Dobby 槽位**：后台线程每 20ms 轮询（接管后降频至 2s 巡检），检测到 `lybfghook` 写入 `58000051 d61f0220` 后，保存原 `lyb` 目标地址并原子覆写 `fn + 8` 的 8 字节跳转目标为路由函数 `route_*`。
  4. **离屏 Surface 识别与旁路**：在 `route_create_window_surface` 中通过 `ANativeWindow::query`（arm64 偏移 `0x90`，已在设备 `libandroid.so` `<ANativeWindow_getWidth>` 实测核验）读取 `NATIVE_WINDOW_CONSUMER_USAGE_BITS (10)`：
     - 不含 `GRALLOC_USAGE_HW_COMPOSER (0x800)` 的离屏 `SurfaceTexture` 或 `< 320px` 小尺寸 Surface：标记 `bypass_lyb = true`，全生命周期（Create / MakeCurrent / SwapBuffers / Destroy）直接走 `orig_*`，彻底绕过 `lybfghook`。
     - 含 `0x800` 的主屏窗口（`[BBQ] ttPlayer`）：正常放行给 `lyb_*`，并叠加 `thread_local int t_in_lyb_swap` 重入守卫。
  5. **热开关与多模式支持（无需重启）**：
     - 存在 `/data/local/tmp/lybfg_fix.off` -> 纯旁路直通给 `lybfghook`（一键还原）。
     - `/data/local/tmp/lybfg_fix.mode`：
       - `0`：纯观测模式（只打 `LybFgFix` 日志，全放行给 `lyb`）
       - `1`（默认）：绕过非 `HW_COMPOSER` 离屏 Surface 与 `< 320px` 小窗
       - `2`：在 `1` 基础上仅允许最新创建的 `HW_COMPOSER` Surface 走 `lyb`
       - `3`：在 `1` 基础上额外绕过 `w != def_w || h != def_h` 的 Surface

### 3.2 `lybfghook` 抖音推荐配置

文件路径：`/data/data/com.lybxlpsv.framegen/files/cfg/30d8f6f4fe22b1e8ee0ef883669d35aeb12978fb4a50a8ce606a6986c9520eb3`  
（注意：首行 `key;...` 为用户授权密钥，**严禁删除、覆盖或外传**；修改后必须恢复 `chown u0_a446:u0_a446` 与 `chmod 600`。）

```text
key;<REDACTED_USER_LICENSE_KEY>
global;screenrefresh=120.0
com.mxtech.videoplayer.pro;method=0;debugui=1;a640q=10;a640b=7;framepace=-1000;vk_flight=3;libname=libmxvp.so;fgcount=-1
com.ss.android.ugc.aweme;method=3;debugui=13;a640c=0;framepace=-1000;skipfg=50;libname=libttmplayer.so;fgcount=-3
```

关键参数释义（源自设备完整 schema `b208f9fe...`）：
- `fgcount=-3`：官方 `Auto Uncapped (For Video Player)` 预设，取消 `fpslimit=30` 硬限速；
- `framepace=-1000`：`Auto v3` 帧步调；
- `skipfg=50`：低于 `20fps` 自动跳过补帧，避免图文/低帧率画面卡顿；
- `a640c=0`：关闭易引起伪影和性能损耗的 `Refining Mode`；
- `debugui=13`：显示 `FPS | Refresh Rate | API`（验证无误后可按需改为 `debugui=0` 隐藏）。

### 3.3 RRS 原生刷新率联动与旧脚本清理

- `/data/adb/RRS/AppList`：将 `com.ss.android.ugc.aweme 抖音 120` 移至 `# 应用（单独刷新率）` 段，实现抖音前台稳定 `120.00 Hz`、退出桌面自动回 `185.00 Hz`。
- `/data/adb/RRS/config`：将 `anim_boost=cap` 改为 `anim_boost=ladder`、`log=0`。
- `/data/adb/service.d/99-fg-guard.sh`：已重命名为 `99-fg-guard.sh.disabled`（不再切后台强杀抖音）。

---

## 4. 验收对比数据（开机后 12 条连刷实测）

| 指标 | 修复前 | 修复后（`v1.0.0` + `120Hz` + 自适应配置） |
| :--- | :--- | :--- |
| 抖音前台 / 桌面刷新率 | 全程 `185.00 Hz` | 抖音全程 `120.00 Hz`，回桌面自动 `185.00 Hz` |
| `1080x1920` / `1080x2340` 二段超分视频 | 源帧率跌至 `12~14fps`（输出 `49~55fps`），`maxgap=60~104.5ms`，严重重影 | **`out=120.0fps`**、**`maxgap=8.8~10.1ms`**、`big(>30ms)=0`、画面无鬼影 |
| 左下角 OSD | 双层大小/刷新率错位叠层 | 全部单层清晰（`30\|120\|120\|GL` / `31\|124\|120\|GL`） |
| `1440x2560` 60fps 硬解直通 | 受固定 `fpslimit=30` 干扰 | 原生稳定 `60.0fps`，`maxgap=17.6ms` |

---

## 5. 后续 Agent 必读避坑指南

1. **Zygisk Next 模块热更新陷阱**：Zygisk Next 1.5.2 会在开机时打开各模块 `.so` 并缓存 fd（见 `/data/adb/zygisksu/modules_info`）。直接覆盖磁盘上的 `/data/adb/modules/lybfg_douyin_fix/zygisk/arm64-v8a.so` 后重启抖音，进程仍会映射旧的 `(deleted)` inode，**必须重启手机一次**才会加载新 `.so`；验证逻辑微调建议优先利用 `/data/local/tmp/lybfg_fix.mode` 热切换。
2. **不要在 `postAppSpecialize` 里用 `/proc/self/cmdline` 判包名**：此时进程名尚未切换完毕，会漏匹配；必须保持在 `preAppSpecialize` 用 `args->nice_name` 匹配。
3. **绝对禁止引入 `libc++_shared.so` 依赖**：编译必须带 `-nostdlib++`，并始终用 `llvm-readelf -d` 核验 `NEEDED` 仅含 `liblog.so / libdl.so / libm.so / libc.so`；一旦依赖 `libc++_shared.so`，Zygote `dlopen` 必静默失败。
4. **Windows PowerShell 5.1 截屏坑**：不要用 `adb exec-out screencap -p > a.png`（PS 5.1 重定向会转码成 UTF-16LE 损坏 PNG），务必 `adb shell screencap -p /data/local/tmp/a.png` 后再 `adb pull`。
5. **查看日志语法**：不要用 `logcat -d -s LybFgFix:I LybFgFix:E`，直接用 `logcat -d -b all | grep LybFgFix`。

---

## 6. 下一阶段待办 Backlog（可直接接手执行）

### P0：升级 `v1.1.0` 跨机型 / 跨 Android 版本通用发布版
当前 `v1.0.0` 在测试机 Android 17 上 100% 稳定，但外发给其他机型/旧版 Android 前建议完成以下 4 项加固：
1. **ARM64 原指令跳板安全检测 / 重定位（`build_orig_trampoline`）**：
   - 在拷贝 `libEGL.so` 函数前 16 字节前，解码检查 4 条指令是否包含 PC 相对指令（`adr`、`adrp`、`b`、`bl`、`b.cond`、`cbz/cbnz`、`tbz/tbnz`、`ldr literal`）。
   - 若包含 PC 相对指令，要么做指令重定位（推荐用小型 ARM64 指令修复或静态链接 Dobby/ShadowHook），要么安全返回 `nullptr` 放弃接管并打 `LOGE`（确保绝不导致任何机型抖音闪退）。
2. **兼容 Dobby 4 字节短跳与不同寄存器**：
   - 当前 `hijack_lyb_slot` 仅匹配 `0x58000051 d61f0220`（`ldr x17, #8; br x17`）；在部分 ROM/地址布局下 Dobby 可能生成 4 字节 `b imm26`（`(i0 & 0xfc000000) == 0x14000000`）或使用 `x16`（`0x58000050 d61f0200`）。建议兼容这三种跳转格式。
3. **`ANativeWindow` 查询健壮性（`query_anw`）**：
   - `w/h/fmt` 优先通过 `dlsym("ANativeWindow_getWidth/Height/Format")` 获取，仅 `usage` 走 `query(win, 10, &usage)`，并在调用前做基本指针范围校验；若 `query` 失败回退为不绕过。
4. **使用标准刷机包结构打包**：
   - 本交接包已提供标准 [module/customize.sh](module/customize.sh) 与一键编译打包脚本 [build_and_pack.ps1](build_and_pack.ps1)，取代爱玩机工具箱的旧式 `install.sh` 模板，确保 Magisk / KernelSU / KernelSU-Next / APatch 全兼容。

### P1：扩展与验证增强
1. **多 App 支持**：支持读取配置文件（如 `/data/adb/lybfg_douyin_fix/packages.txt`，默认包含 `com.ss.android.ugc.aweme`），方便后续快速适配快手、B站、小红书等同样使用二段超分 GL 管线的视频 App。
2. **补充专项回归场景**：验证画中画（PiP）、小窗模式、抖音直播间内切回推荐流、横屏全屏播放（`1200x675` / `1920x1080`）时的 `LybFgFix` 行为。

---

## 7. 交接包目录清单与常用命令

```text
Frame gen Fix/
├── HANDOFF.md                  # 本交接文档
├── src/
│   └── main.cpp                # v1.0.0 完整模块源码（与真机运行的 12920B .so 一致）
├── module/
│   ├── module.prop             # 模块元信息
│   ├── customize.sh            # 标准 Magisk/KSU/APatch 安装脚本
│   ├── META-INF/...            # 兼容 Magisk 的标准 update-binary / updater-script
│   └── zygisk/arm64-v8a.so     # 编译验证通过的二进制产物
├── build_and_pack.ps1          # 一键编译、ELF 依赖自检、生成标准刷机 zip
├── verify_douyin.sh            # 推到手机执行的连刷帧率 & LybFgFix 验收脚本
└── LYBFGDouyinGuard_lybfg_douyin_fix_v1.0.0.zip  # 打包好的标准刷机包（可由 build_and_pack.ps1 重新生成）
```

### 常用命令速查
- **一键编译并打包标准模块 zip**（PowerShell）：
  ```powershell
  powershell -ExecutionPolicy Bypass -File "F:\AI\Projects\Frame gen Fix\build_and_pack.ps1"
  ```
- **手机端查看实时分流日志**：
  ```sh
  su -c "logcat -d -b all | grep LybFgFix | tail -n 30"
  ```
- **热开关模块（无需重启）**：
  ```sh
  su -c "touch /data/local/tmp/lybfg_fix.off"   # 停用旁路
  su -c "rm -f /data/local/tmp/lybfg_fix.off"   # 恢复启用
  ```
- **手机端一键全量回滚到本次排查前状态**：
  ```sh
  su -c "cp /data/local/tmp/lyb_diag_backup_20261212/lyb_cfg.orig /data/data/com.lybxlpsv.framegen/files/cfg/30d8f6f4fe22b1e8ee0ef883669d35aeb12978fb4a50a8ce606a6986c9520eb3 && chown u0_a446:u0_a446 /data/data/com.lybxlpsv.framegen/files/cfg/30d8f6f4fe22b1e8ee0ef883669d35aeb12978fb4a50a8ce606a6986c9520eb3 && chmod 600 /data/data/com.lybxlpsv.framegen/files/cfg/30d8f6f4fe22b1e8ee0ef883669d35aeb12978fb4a50a8ce606a6986c9520eb3 && cp /data/local/tmp/lyb_diag_backup_20261212/AppList.orig /data/adb/RRS/AppList && cp /data/local/tmp/lyb_diag_backup_20261212/rrs_config.orig /data/adb/RRS/config && rm -rf /data/adb/modules/lybfg_douyin_fix"
  ```
