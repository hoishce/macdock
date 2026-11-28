# PATCH_NOTES.md — MacDock v3.2 补丁版改动说明

基线：上游 MacDock v3.2.0（MIT，commit `81bf134`，1 个提交）。
本补丁只改 v3.2 源码，**没有** v3.4.3 的任何代码/二进制，
也没有从 macdock-win.pages.dev 下载过任何东西。
编译方法见 [BUILD.md](BUILD.md)。

> ⚠️ 重要：本补丁在 Linux 环境下只做了**文本核对**，没有在 Windows 真机上
> 编译、运行过（Win32 / DirectComposition 代码在 Linux 上编不了，见“已知限制”）。
> 反向漏斗、显示器跟随、镜像调起、电源修复四项都**必须在用户真机上验证**，
> 验证方法各节末尾都写了。

---

## 1. 改动清单（按文件）

| 文件 | 改动 |
|---|---|
| `src/ui/GenieMinimizeOverlay.h` | 新增 `RestoreWindowWithGenie(hwnd, dockX, dockY, monitor)`；`StartAnimation` 增加 `reverse` / `hwndToRestoreAfterAnimation` 参数；新增 `m_reverse`、`m_hwndToRestoreAfterAnimation` 成员；**卡顿修复（见第 9 节）**：`StartAnimation` 改按 `const&` 传位图 + `snapTickMs`/`snapHwnd` 复用参数；新增表面尺寸跟踪（`m_surfaceW/H`）、GPU 位图身份（`m_gpuBmpHwnd/TickMs/W/H`）、钳制计时（`m_clampedElapsedSec`/`m_prevStepQpc`）；新增 `InvalidateGpuResources()` |
| `src/ui/GenieMinimizeOverlay.cpp` | 反向漏斗实现：反向渲染、动画结束才 `SW_RESTORE`、GPU 上传失败时立即恢复窗口防卡死；`StopAnimation` 清理反向状态；**卡顿修复（见第 9 节）**：最小化缓存优先 + 点击路径禁 PrintWindow、位图零复制、表面与 GPU 位图跨动画复用、每帧时间钳制 33ms |
| `src/dock/DockWindow.h` | 声明 `RestoreHwndFromDockWithGenie(HWND)`；全局菜单命令 ID 新增 `kGlobalCmdMirrorAndroid = 2020`、`kGlobalCmdMirrorIPhone = 2021`、`kGlobalCmdMirrorStop = 2022`（2019 是此前最后一个已用 ID） |
| `src/dock/DockWindow.cpp` | 两条恢复路径接反向漏斗（最小化槽位点击、运行中图标点击）；全局右键菜单新增三项手机镜像；析构时 `StopMirrors()` 清理子进程；`followMouseMonitor` / `menuBarReserveTop` 的配套逻辑不变，见第 3 节；**卡顿修复（见第 9 节）**：`Step()` 第二遍 `DockLayout::Compute` 只在 `shiftX` 真变时重算；`HandleDeviceLost()` 调 `m_genie.InvalidateGpuResources()` |
| `src/app/Config.h` | 默认值改动：`followMouseMonitor` false → **true**，`menuBarReserveTop` false → **true**；新增镜像配置 `androidMirrorExePath`、`iPhoneMirrorExePath`、`androidMirrorTcpIp`、`iPhoneMirrorServerName`（默认 `L"MacDock"`） |
| `src/app/Config.cpp` | 四个镜像字段的读/写（路径与 IP 只在非空时写；服务器名始终写，空值回落 `MacDock`） |
| `src/ui/MenuBarWindow.cpp` | `Configure()`：换显示器时先 `UnregisterTopAppBar()` 释放旧显示器的 28px 工作区预留，再在新显示器上重注册；**§13**：新增 `SetMaximized(bool)` + `m_maximized`，顶栏玻璃着色按最大化状态切换（纯桌面 0.05 / 有最大化 0.28/0.36），`Configure()`/`ApplyTheme()` 都走该成员 |
| `src/render/GlassSurfaceWindow.cpp` | **§13**：`RebuildBackdropBrush()` 全屏窗口路径的 tint 钳制下限 0.12 → 0.05，否则顶栏纯桌面态要的 0.05 会被钳回 0.12，透明出不来 |
| `src/shell/FullscreenDetector.h/.cpp` | **§13**：新增 `HasMaximizedWindow(monitor)`（IsZoomed 或盖满整屏；跳过最小化/cloaked/工具窗口/桌面/任务栏/MacDock 自身），Dock 一直隐藏与顶栏透明切换共用 |
| `src/dock/DockWindow.h` | **§13**：新增 `m_menuBarMaximized`（上一次节拍的最大化状态，顶栏切换只在变化时触发） |
| `src/dock/DockWindow.cpp` | **§13**：`CheckOcclusion()` 每 260ms 算最大化状态并推给顶栏；`wantHide` 增加 `dockAutoHide && maximized`；`ApplyLiveConfig()` 的 `hideChanged` 增加 `dockAutoHide`；全局菜单新增“Dock 一直隐藏”项；贴底唤出在 `dockAutoHide` 开时不再被 `m_fullscreenActive` 挡住 |
| `src/app/Config.h/.cpp` | **§13**：新增 `dockAutoHide`（默认 false）的读/写 |
| `src/ui/SettingsWindow.cpp` | **§13**：设置 → 程序坞与美化新增开关“Dock 一直隐藏（仅桌面时显示，鼠标移到屏幕底部再出现）”（`kCtrlDockAutoHide = 343`） |
| `src/ui/GenieMinimizeOverlay.h/.cpp` | **§13**：时长 0.90s → **0.50s**；`RenderFrame` 两阶段时序重写（先收窄到 1/4 宽、后滑动，顶部 t<0.55 不动）；新增 `IsBlankSnapshot()` 空白快照检查（新鲜缓存/现采/陈旧缓存/恢复四处）；`CaptureHwndFast` 极速路径放宽为 Z 序无遮挡检查（前台窗口，或其上无相交窗口） |
| `src/shell/MirrorLauncher.h`（新增） | 镜像最小集成设计：只调起现成开源引擎子进程，不实现任何 AirPlay/ADB 协议；引擎查找顺序与返回值约定 |
| `src/shell/MirrorLauncher.cpp`（新增） | scrcpy / uxplay 的查找、启动（`CreateProcessW`）、进程跟踪、`StopMirrors()` 清理 |
| `src/shell/SystemAudio.h` | 五个电源函数 `void` → `bool`（失败时记日志，见第 5 节） |
| `src/shell/SystemAudio.cpp` | 新增 `EnableShutdownPrivilege()`（`OpenProcessToken` + `AdjustTokenPrivileges` 开 `SE_SHUTDOWN_NAME`）；睡眠/注销先开特权再调；五个函数全部检查返回值并用 `LOG` 写 `GetLastError()`；**睡眠修复 v2**：`SetSuspendState` 失败且错误码为 50（`ERROR_NOT_SUPPORTED`，现代待机无 S1–S3）时，兜底 `SendMessage(HWND_BROADCAST, WM_SYSCOMMAND, SC_MONITORPOWER, 2)` 触发 S0 待机并记日志，其它错误仍返回 false |
| `.github/workflows/build-windows.yml`（新增） | windows-latest + MSVC + CMake + Ninja 编 Release，跑 `ctest`，上传 `MacDock.exe` 为 artifact；无 secret，不下载 v3.4.3 |
| `BUILD.md`（新增） | 本地/云端编译说明 + 镜像引擎安装位置 |
| `PATCH_NOTES.md`（本文件） | 改动说明 |

`CMakeLists.txt` **不用改**：`file(GLOB_RECURSE ... CONFIGURE_DEPENDS src/*.cpp)`
会自动收录新增的 `MirrorLauncher.cpp`。

---

## 2. 反向漏斗（Restore Genie）

**问题**：v3.2 最小化到 Dock 有 0.30s 漏斗动画，点 Dock 恢复时却是直接
`SW_RESTORE`，没有反向动画。

**做法**：

- `GenieMinimizeOverlay::RestoreWindowWithGenie(hwnd, dockX, dockY, monitor)`：
  只有窗口当前是最小化（iconic）、没有正在跑的动画、且 `m_cache` 里有该窗口
  最小化时的快照（`lastRect` + 位图）时才返回 true；任一条件不满足返回 false，
  调用方走原来的直接恢复——**绝不因为快照缺失就卡住恢复**。
- 渲染与最小化共用同一套切片渲染（`RenderFrame`），只是把时间参数反过来：
  `Step()` 里 `RenderFrame(1.0f - t)`，从 Dock 图标颈部开始、0.30s 内展开到
  缓存的完整窗口矩形；首帧直接画 `RenderFrame(1.0f)`（收在 Dock 颈部），
  而不是先画一帧完整窗口再缩回去。
- 真实窗口只在动画结束时才出现：`Step()` 完成时先隐藏 overlay，
  再 `SW_RESTORE` + `BringWindowToTop` + `SetForegroundWindow`。
  点击瞬间看不到窗口“闪现”再被动画盖住。
- 动画与 VSync 共用同一条驱动：`DockWindow::Step()` 里
  `animating |= m_genie.Step()`，反向播放复用同一计时器。
- `enableMinimizeAnim` 关 = 直接恢复（与原来一致）。
- 失败兜底：GPU 位图上传失败时立即恢复窗口，不让窗口卡在最小化状态。

**接线位置**（`DockWindow.cpp`）：

1. 最小化槽位点击（`DockSlotKind::Minimized` 分支）：先试反向漏斗，
   失败再走原来的恢复。
2. 运行中应用图标点击、且该应用只有一个最小化窗口时：先试反向漏斗，
   成功则跳过 `ActivateOrToggleApp`；前景窗口点一下最小化的路径、
   多窗口应用的行为**原样保留**。

**已知限制**：

- 快照取自最小化那一刻（或最近约 2s 的前台缓存），窗口最小化期间内容变了，
  动画最后一帧可能与真实窗口略有出入。
- 一个应用有多个最小化窗口时仍走直接恢复，不做反向动画。
- 动画中途再点一次没有特别防护。
- 动画结束时的 `SetForegroundWindow` 可能受前台窗口限制影响（无线程输入附加），
  极端情况下窗口恢复后可能不在最前。

**真机验证**：最小化任意窗口 → 点 Dock 上该应用图标/最小化槽位，
看窗口是否从 Dock 颈部 0.30s 展开；再试 `enableMinimizeAnim` 关掉后是否
恢复为直接弹出；多窗口应用、动画中途重复点击各试一次。

---

## 3. 显示器适配（顶栏盖桌面图标 / Dock 只在一块屏上）

### 已做的

- **默认值**（`Config.h`）：`followMouseMonitor` false → **true**，
  `menuBarReserveTop` false → **true**。
  原因：Dock + MenuBar 目前只活在一块 `m_monitor` 上；跟随鼠标能让它们
  跟着鼠标走到当前屏；顶部预留 28px 让最大化窗口从菜单栏下方开始，
  不被顶栏盖住。
- **换屏重注册**（`MenuBarWindow::Configure()`）：先记下旧 `m_monitor`，
  显示器变了且已注册 AppBar 时，先 `UnregisterTopAppBar()` 释放旧屏的
  28px 工作区预留，再在新屏上重注册。修的是“切到副屏后主屏的工作区
  还被占着”的隐患。
- **每屏 DPI**：核对过——`CheckMultiMonitorFollow()`（`kTimerOcclusion`
  定时器驱动）换屏时调 `UpdateMonitorMetrics(curMon)`，
  里面用 `GetDpiForMonitor` 重算 `m_dpiScale`，再 `RebuildPlate()` /
  `ApplyTaskbarMode()` / `ApplySuiteModules()`；
  `MenuBarWindow::Configure()` 的高度是 28 DIP × `m_dpiScale`；
  `TaskbarController::Apply()` 换屏时重注册 AppBar；
  `MenuBarWindow` 收到 `ABN_POSCHANGED` 会重调 `RegisterTopAppBar()`。
  未发现换屏后还用旧屏 `dpiScale` 的地方。

### ⚠️ 明确没做到的两件事（不要误以为已修好）

1. **已摆好的桌面图标不会被顶栏预留推开。**
   AppBar 预留只改“工作区”，只影响**最大化窗口**的摆放；
   Explorer 桌面图标是早已摆好的位置，顶栏盖住第一行图标的问题，
   预留修不了。**第一次仍需手动把第一行图标往下拖一次**，
   或者把菜单栏关掉。这是 Windows 工作区机制的限制，不是本补丁能绕过的，
   也没有尝试用程序去动 Explorer 图标位置。
2. **完整“每块屏一套顶栏”没做。**
   当前 `DockWindow` 只有一个 `m_menuBar` 成员 / 一个顶栏 HWND /
   一次 AppBar 注册；要每屏一套，需要：每个显示器一个 `MenuBarWindow`
   实例、各自的 AppBar 注册与回调、托盘/图标按屏枚举、
   显示器插拔（`WM_DISPLAYCHANGE`）时增删实例。
   这是一次多 Dock 架构重构，工作量与回归风险都大，本次**没做**，
   只做了上面“跟随 + 预留 + DPI + 换屏重注册”这一套。
   下一步：先在真机上验证跟随+预留是否已够用；如仍要每屏顶栏，
   再按上面列出的四点单独开一次重构，不要与本次补丁混在一起发。

### 默认值生效范围（重要）

改 `Config.h` 默认值只影响**全新安装**。已有 `%APPDATA%\MacDock\config.json`
里存的是旧值（`false` / `false`），`Config.cpp` 加载时会用存的值覆盖默认值。
老用户请在设置里手动打开“跟随鼠标切换显示器”和“顶部预留”，
或删掉 `config.json` 后重开一次。不要以为装上新版就自动生效。

**真机验证**：外接显示器设为主屏 → 鼠标移到副屏，看 Dock 与顶栏是否跟过去；
最大化一个窗口，看是否从顶栏下方开始；第一行桌面图标仍被盖住是**预期内**的，
手动拖下去一次即可。

---

## 4. 手机镜像（最小集成：只调起现成引擎，不写协议）

v3.2 源码里**完全没有**镜像功能；v3.4.3 便携包是以外挂引擎带的
（MirrorDock / AndroidMirror）。本补丁不从零写 AirPlay 服务器，
也不下载 v3.4.3 的包，只做“Dock 菜单/设置入口 → 调起现成开源引擎子进程”。

### 入口

Dock 空白处右键 → 全局菜单新增三项：

- “手机镜像：安卓 (scrcpy)”
- “手机镜像：iPhone (AirPlay)”
- “停止手机镜像”

退出 MacDock 时（`DockWindow` 析构）自动 `StopMirrors()`，
只结束由 MacDock 拉起的这两个子进程，不动用户自己开的 scrcpy/uxplay。

### 引擎查找顺序（`MirrorLauncher.cpp`）

设置里配的完整路径 → `MacDock.exe` 旁 `engines\scrcpy\scrcpy.exe` /
`engines\uxplay\uxplay.exe` → 系统 PATH。
三处都没有 → 返回 false，**只写日志，不弹假窗口、不写“已启动”**。
引擎安装位置与步骤见 [BUILD.md 第 3 节](BUILD.md)。

### 安卓 — scrcpy（Genymobile，Apache-2.0）

- USB 默认：`scrcpy --max-size 1920`，手机开 USB 调试插线即可。
- Wi-Fi：设置里填 `androidMirrorTcpIp`（如 `192.168.1.50:5555`）后，
  改调 `scrcpy --max-size 1920 --tcpip=<ip>:5555`。
  Android 11+ 无线调试需先在手机上配对一次（`adb pair` 或先 USB 跑
  `adb tcpip 5555`），scrcpy 本身不做配对。
- scrcpy 画面是独立窗口（H.264 流 + 键鼠控制），不是嵌进 Dock 里的子窗口；
  “嵌窗口/调起”做到“调起”这一步，窗口内嵌不在本次范围。

### iPhone — UxPlay（FDH2，GPL-3.0），仅 Wi-Fi AirPlay

- 电脑做 AirPlay 接收器，服务器名默认 `MacDock`（设置 `iPhoneMirrorServerName`
  可改），调起命令 `uxplay -n "MacDock"`；iPhone 在控制中心 → 屏幕镜像里选它。
- 条件：同一 Wi-Fi、防火墙放行 `uxplay.exe`、Wi-Fi 为“专用”网络。
- Windows 上 UxPlay 没有官方一键安装包，需按官方 README 用 MSYS2 UCRT64 +
  GStreamer 自行编译，或用原生移植 AirPlay-Windows；两种都没在本环境验证过。
- **USB 直连 AirPlay：UxPlay 不支持，MacDock 也不另写一套。这是明确的未实现项，
  不是“点了没反应”的 bug。** iPhone 想用线，只能等有可用的开源 USB AirPlay
  方案，或走 v3.4.3 自带的 MirrorDock 引擎（不在本补丁内）。

### 需要用户提供的

- 安卓机型 + 连接方式（USB 还是 Wi-Fi）：决定 `androidMirrorTcpIp` 填不填、
  以及无线调试配对是否已做过。
- iPhone 已确认是 iPhone 16 Pro Max，走 Wi-Fi AirPlay；USB 方向目前无解，
  见上一条。

**真机验证**：按 BUILD.md 装好引擎 → 点菜单 → 看 scrcpy 窗口 / iPhone 屏幕镜像
列表里是否出现 `MacDock`；再点“停止手机镜像”与退出 MacDock，看子进程是否
被清理（任务管理器里不应残留）。

---

## 5. 电源选项点了报错（本次新增）

### 用户定位（2026-11-27 晚，已确认）

图标和菜单都没问题：电源图标在、菜单能弹出来，**只有睡眠点了报错，关机是好的**。
报错框原文（MacDock v3.4.3 弹出）：「无法执行「睡眠」操作。原因：不支持该请求。（错误码 50）」，
错误码 50 = `ERROR_NOT_SUPPORTED`。

### 睡眠根因：现代待机，不是权限（睡眠修复 v2）

`SetSuspendState()` 是老式 S1–S3 睡眠调用。现代待机（Modern Standby，
S0 Low Power Idle）笔记本上 S1/S2/S3 根本不可用，只有 S0，所以
`SetSuspendState` 直接返回 FALSE + `ERROR_NOT_SUPPORTED`（50）。
一台新的 HP Omen 9 + Windows 11 几乎肯定是现代待机机型。
这**不是**权限问题——权限不足会是错误码 1314
（`ERROR_PRIVILEGE_NOT_HELD`）。开始菜单的“睡眠”能用，是因为
Windows 走自己的电源按钮路径进 S0，不走 `SetSuspendState`。
上一版只加特权的做法修不了这个错误码，所以改成下面的兜底。

### 本次修法（`src/shell/SystemAudio.{h,cpp}`）

- 五个函数 `void` → `bool`，失败必记日志（`LOG`，错误码用 `GetLastError()`），
  不再静默吞掉。调用方（Dock 电源菜单、顶栏苹果菜单）忽略返回值也能编译，
  不用改调用处。
- 新增 `EnableShutdownPrivilege()`：`OpenProcessToken` +
  `AdjustTokenPrivileges` 开 `SE_SHUTDOWN_NAME`，睡眠与注销先开特权再调。
  注意 `AdjustTokenPrivileges` 即使部分失败也可能返回 TRUE，
  要用 `GetLastError() == ERROR_NOT_ALL_ASSIGNED` 判断。
- **睡眠（v2）**：先按老路试（开特权 → `SetSuspendState`）；
  若失败且错误码是 `ERROR_NOT_SUPPORTED` (50)，走现代待机兜底：
  `SendMessage(HWND_BROADCAST, WM_SYSCOMMAND, SC_MONITORPOWER, 2)` 关显示器，
  触发 S0 低功耗待机（微软文档记载的现代待机模拟做法），并记日志
  `Power: SetSuspendState not supported (50), falling back to SC_MONITORPOWER (Modern Standby)`。
  其它错误码仍返回 false + 记日志。
  兜底是 best-effort：需要正常的用户会话与显示器访问（MacDock 本来就有），
  效果是进 S0 待机而非 S3，唤醒方式与原生睡眠一致（按电源键/动鼠标）。
  **不要**把睡眠改成 `shutdown.exe /h`——那是休眠（hibernate），不是睡眠，
  行为不一样，绝不用作兜底。
- 重启/关机仍走 `shutdown.exe /r /s /t 0`（`shutdown.exe` 自己会在进程内开
  `SE_SHUTDOWN_NAME`，这里不另开特权）；返回值只覆盖“`shutdown.exe` 本身
  起不来”（`ShellExecuteW` 返回 ≤ 32）。**锁定/注销/重启/关机都没动**，
  用户已确认关机是好的。

### 按项排查

| 项 | 调用 | 失败常见原因 | 本次修法 |
|---|---|---|---|
| 睡眠 | `SetSuspendState(FALSE, FALSE, FALSE)`，错误码 50 时兜底 `SC_MONITORPOWER` | **已确认：现代待机机型无 S1–S3，`SetSuspendState` 报 ERROR_NOT_SUPPORTED (50)**；其它：① 特权不足（错误码 1314）；② 驱动/设备阻止睡眠（可跑 `powercfg /energy` 看阻止方）；③ 组策略/电源策略禁止睡眠 | 先开特权再调；错误码 50 走 S0 兜底并记日志；其它错误返回 false + 记错误码 |
| 重启 | `shutdown.exe /r /t 0` | ① 已有挂起的关机计划（先 `shutdown /a` 取消再试）；② 组策略禁止关机/重启；③ `shutdown.exe` 启动失败 | 检查 `ShellExecuteW` 返回值并记日志；`shutdown.exe` 已启动但 Windows 拒绝时，拒绝信息由 Windows 自己弹出，不经过这里 |
| 关机 | `shutdown.exe /s /t 0` | 同重启 | 同重启（用户已确认关机正常） |
| 注销 | `ExitWindowsEx(EWX_LOGOFF, 0)` | ① 有程序阻止注销（未保存文档等）；② 特权不足 | 先开特权再调；失败记错误码 |
| 锁定 | `LockWorkStation()` | ① 当前会话没有交互式桌面（如已在锁屏界面/远程会话里重复锁定）；② 有程序独占输入 | 检查返回值并记错误码 |

### 两边定位

Dock 右侧电源菜单与顶栏苹果菜单走的是**同一套** `SystemAudio` 函数
（共享层）。如果两边点了都报错，就是 `SystemAudio` 层的问题，
本次修法覆盖两边；如果只有 Dock 里报错、顶栏里正常，
那才是 Dock 菜单/点击链的问题，需再查 `ShowPowerMenu()` 的调用链。

### 状态：诊断已确认，待真机验证

**验证步骤（请用户在电脑上跑）**：
1. 在命令提示符里跑 `powercfg /a`，看是否显示“待机 (S0 低功耗待机)”
   可用、而 S3 不可用——这就是本诊断的直接证据。
2. 点 Dock 电源 → 睡眠：屏幕应黑屏进 S0 待机，按电源键/动鼠标唤醒；
   日志 `%APPDATA%\MacDock\` 里应出现
   `Power: SetSuspendState not supported (50), falling back to SC_MONITORPOWER (Modern Standby)`，
   而不是再弹“不支持该请求”的报错框。
3. 如果兜底后屏幕黑了但机器没进待机（风扇/灯还全开、动鼠标立刻亮屏且
   像没睡过），说明这台机器的 S0 触发方式与兜底不匹配，需再看
   `powercfg /a` 的输出和日志，再定下一步——不要直接改成休眠。

---

## 6. 没改的东西

- **手机镜像引擎本身**：scrcpy / UxPlay 都没捆绑、没改源码，只调起。
- **v3.4.3 的功能**：Dock 红点、启动台回收站、240Hz 灵动岛、通知滑动等
  都没做；v3.4.3 源码未开源，本补丁只在 v3.2 基础上改。
- **多 Dock / 每屏顶栏重构**：见第 3 节，没做，只列了下一步。
- **桌面图标位置**：没有用程序移动 Explorer 图标（见第 3 节）。
- **电源的调用路径**：锁定/注销/重启/关机仍走原来的 API/`shutdown.exe`，
  只加了特权与返回值检查，没有换实现。睡眠在 v2 里加了现代待机兜底
  （错误码 50 时 `SC_MONITORPOWER` 触发 S0 待机），见第 5 节。

---

## 7. 已知限制与验证情况

- **没有在 Windows 上编译/运行过。** 本环境是 Linux，Win32 /
  DirectComposition 代码在 Linux 上用 `g++/clang++` 编不了
  （没有 Windows 头文件），也没有尝试。不要声称“编译通过”。
  第一次编译请在 Windows VS2022 或 GitHub Actions 上跑，报错原样发回。
- **工作流 YAML 只做了文本核对**（缩进、无 Tab、actions 版本号），
  没在 GitHub 上实际跑过；第一次 push 后请看 Actions 运行结果。
- **反向漏斗、显示器跟随、镜像调起、电源修复、漏斗卡顿修复都需真机验证**，
  方法见各节末尾。尤其是反向漏斗的 0.30s 展开与 `SetForegroundWindow`
  的前台限制，只有真机能确认。
- `git diff` 摘要：本环境因安全限制未在仓库内执行 git 命令，
  改动文件以第 1 节表格为准（9 个修改文件 + 4 个新增文件）。

---

## 8. 待用户确认 / 待提供

1. 电源：已确认只有睡眠报错，错误码 50（现代待机无 S1–S3），关机正常。
   待真机验证：`powercfg /a` 是否显示 S0 待机可用、S3 不可用；
   点睡眠后是否黑屏进 S0 待机、日志里是否有 `falling back to SC_MONITORPOWER` 那行
   （见第 5 节）。
2. 顶栏苹果菜单里的同一电源项是否也报错（定位共享层还是 Dock 单侧）。
3. 安卓机型 + 连接方式（USB / Wi-Fi），以及无线调试是否已配对。
4. 反向漏斗、跟随+预留、镜像调起三项的真机验证结果。
5. 是否走 GitHub Actions 云端编译出包，还是在自己 Windows 上用 VS2022 编。

---

## 9. 漏斗收回 / 打开卡顿修复（本次新增）

### 用户反馈

最小化（收回）和恢复（打开）的漏斗动画在**老版本 v3.2 和新版本 v3.4.3 都会卡顿**，
不是反向漏斗独有的问题。下面 6 个原因都是在代码里逐项核对过的，
不是猜的；其中 1、2、3 是点击/恢复路径上的同步开销（首帧卡），
4、6 是播放中的跳帧（中途卡），5 是核对结论（VSync 本身没封顶）。

### 原因 1（首帧卡，主因）：点击最小化时先全新捕获，被遮挡就同步走 PrintWindow

- 证据：`GenieMinimizeOverlay::MinimizeWindowWithGenie()`（旧代码）第一行就是
  `CaptureHwndFast(hwnd, wr, true)`，`allowPrintWindowFallback=true`，
  用完才看缓存。`CaptureHwndFast()` 里极速路径只在窗口是未遮挡前台窗口时才走
  `StretchBlt`；一旦窗口非前台/被遮挡，就回退到 `PrintWindow`，
  注释自己写着“阻塞目标进程 80~200ms”，全屏大窗口还要先分配一张
  全分辨率位图（2560×1440 ≈ 14.7MB）再缩小。这一切都发生在 UI 线程、
  `StartAnimation` 画第一帧之前，所以点下去先僵一下、动画再开始。
  而 `PollBackgroundFeeds()`（260ms 定时器，每 8 次 ≈ 2.08s）本来就用
  `<1.5ms` 极速 BitBlt 给前台窗口采了快照放 `m_cache` 里，旧代码却不用。
- 修法：顺序改成**新鲜缓存（<2s 且窗口矩形没变）-> 仅极速 BitBlt 现采
  （`allowPrintWindowFallback=false`）-> 陈旧缓存兜底 -> 都没有才返回 false
  走直接最小化**。点击路径上再也不调 `PrintWindow`。
  代价：窗口内容在缓存后 2s 内变过、且矩形没变时，动画用的是 2s 内的旧画面，
  0.30s 一晃而过，肉眼基本看不出；换来的是点击不再僵 80~200ms。
  `CaptureHwndFast` 的 PrintWindow 回退代码本身还留着（函数参数还在），
  只是现在没有任何调用方传 `true`。

### 原因 2（首帧卡）：快照位图在动画启动时被完整复制两次

- 证据：`PlayGenieForMinimizedHwnd()` / `RestoreWindowWithGenie()`（旧代码）
  都是 `const CachedSnap copy = it->second;`（整张 BGRA 向量复制一次，
  480 边快照约 0.5~0.9MB），再把 `copy.bmp` 按值传进
  `StartAnimation(IconBitmap bmp, ...)`（又复制一次）。
  `MinimizeWindowWithGenie()`（旧代码）也是先 `snap = it->second.bmp` 复制，
  再 `m_cache[hwnd] = CachedSnap{snap, ...}` 又复制。
  而 `StartAnimation` 只读 `bmp.bgra.data()` 做一次 `CreateBitmap`，
  根本不需要拥有这份位图。
- 修法：`StartAnimation` 改按 `const IconBitmap&` 传参；三个调用点直接传
  缓存里的引用（`StartAnimation` 不改 `m_cache`，引用在调用期间有效）；
  最小化现采路径是 `StartAnimation(snap, ...)` 用完后再
  `m_cache[hwnd] = CachedSnap{std::move(snap), ...}`，只 move、不复制。

### 原因 3（首帧卡）：每次动画都新建绘制表面 + 重新上传 GPU 位图

- 证据：`StopAnimation()`（旧代码）把 `m_frameGpuBmp` 和 `m_surface` 都置空，
  还把画布 Brush 清掉；`StartAnimation()` 里 `!m_surface` 就
  `CreateDrawingSurface`（一次同步合成器分配），否则无条件 `Resize`，
  哪怕尺寸没变；`CreateBitmap` 每次都从 CPU 像素重新上传。
  恢复动画用的恰恰就是最小化时那张快照，完全可以复用。
- 修法：`StopAnimation()` 不再释放表面和 GPU 位图（只藏窗口、清状态）；
  表面只在尺寸变化时才 `Resize`（新增 `m_surfaceW/H` 跟踪当前尺寸），
  尺寸不变直接复用；GPU 位图按（窗口句柄 + 快照 tick + 宽高）做身份复用
  （新增 `m_gpuBmpHwnd/TickMs/W/H`），同一窗口同一快照跳过 `CreateBitmap`，
  新快照才上传。新增 `InvalidateGpuResources()`，设备丢失时
  `DockWindow::HandleDeviceLost()` 调它统一丢弃重建，避免往失效表面上画。

### 原因 4（中途卡）：Step() 用原始 QPC 时间算进度，慢帧直接跳帧

- 证据：`GenieMinimizeOverlay::Step()`（旧代码）是
  `t = (now - m_startQpc) / 0.30s`。一帧慢了（Dock 布局、消息泵、DWM 抖动），
  t 一次跳 0.1+，肉眼就是一卡一卡。`App::Run()` 里 Dock 弹簧的 dt
  本来就有 50ms 钳制，漏斗之前没做这一步。
- 修法：新增 `m_clampedElapsedSec` / `m_prevStepQpc`，每帧只累进
  `clamp(真实间隔, 0, 33ms)`，`t = 累计 / 0.30s`。慢帧只会让动画总时长
  略超 0.30s，不会跳帧。反向漏斗行为不变：0.30s、首帧在 Dock 颈口、
  播完才 `SW_RESTORE`、缓存缺失回退直接恢复。

### 原因 5（核对结论）：VSync 驱动本身没有封顶在 60Hz

- 证据：`FrameClock::WaitForNextFrame()` 用的是
  `DCompositionWaitForCompositorClock`，跟 DWM 合成时钟走，头文件注释
  也是 60~240Hz 自适应；`App::Run()` 是先 `Step()` 再等下一帧，
  顺序没错。用户外接显示器 180Hz 时，理论上每 5.5ms 一帧。
  所以卡顿不在 VSync 频率，而在上面 1~4、6 的每帧开销：
  180Hz 下一帧只有 5.5ms 预算，Dock 那边一帧的工作一超就丢 VSync，
  再叠加原因 4 的无钳制 t，就表现为一卡一卡。
  另外 `WaitForNextFrame` 超时 50ms：DWM 空闲合成时钟暂停时可能不等满
  一个周期就返回，循环会多跑几帧——只是多画几帧，不造成跳帧，本次没动它。

### 原因 6（中途卡）：Dock 每帧把布局算两遍

- 证据：`DockWindow::Step()` 里 `DockLayout::Compute()` 本来算一遍，
  后面又有一遍，旧条件是 `if (shiftChanged || n > 0)`——`n > 0`
  几乎永远成立，等于每帧白算两遍布局。`Compute` 本身是 O(n)，
  但每遍还带 2 个小向量分配，加上 `Step()` 里已有的 5 个每帧向量
  （kinds / customWidths / centers / targets / inputs），在 180Hz 的
  5.5ms 预算里就是实打实的开销，挤占了漏斗那一帧的时间。
- 修法：第二遍只在 `shiftX` 真的变了时才重算（新增 `shiftXChanged`，
  逐项比 `Step` 前后的值，变化 > 0.001 才算变）。`shiftX` 没变时，
  第一遍算出的布局就是最新的，跳过第二遍结果完全一样。
  每帧那 5 个小向量分配没动：n 只有十几个图标，单次分配很小，
  不是主要开销，改它们要动布局数据结构，风险大于收益。

### 没改的东西

- `RenderFrame()` 每帧本身：核对过，28 个条带 `DrawBitmap`（LINEAR）、
  无每帧堆分配，注释称 <0.8ms；没动。
- 动画总时长仍是 0.30s、28 切片、0.68× 表面缩放、1280×900 封顶，
  漏斗曲线（`EaseInOutCubic` / `EaseInQuad` / `SmoothStep`）一字没动。
- `CacheWindowSnapshot()` 的后台缓存逻辑没动（仍是仅极速 BitBlt、
  每 ~2.08s、前台窗口、>8 项清理过期项）。
- 没有把漏斗改成后台线程渲染：`CompositionDrawingSurface` 的
  `BeginDraw`/`EndDraw` 与 Dock 的 `Step()` 同线程，跨线程重构
  风险大，本次只做同线程开销削减。

### 真机验证

1. 大窗口（建议 2560×1440 最大化的浏览器/资源管理器）在 180Hz 外接显示器上，
   最小化、恢复各连点 5 次：看首帧是否立刻出现（旧版点下去先僵一下），
   中途是否均匀滑动、有无肉眼可见的跳帧。
2. 再试一个被别的窗口遮挡住一半的窗口最小化：旧版这里最容易走 PrintWindow
   卡住，新版应直接用缓存/极速现采，同样立刻出首帧。
3. 看日志里 `LastAvgFrameMs`：`DockWindow` 在 3710 行附近把它以毫秒×1000
   的形式暴露出来了（`LastAvgFrameMs() * 1000.0f`），动画结束时取一次，
   对比改前改后；注意它只统计 `RenderFrame` 内的绘制耗时，
   不含点击捕获与表面重建，所以首帧卡顿要靠第 1、2 条肉眼验证，
   不能只看这个数。
4. 反向漏斗回归：最小化后点 Dock 图标，仍应从 Dock 颈口 0.30s 展开、
   播完才恢复真窗口；缓存缺失（刚启动就点最小化槽位）时仍直接恢复。
5. 设备丢失回归：拔插显示器 / 显卡驱动重启后，再做一次最小化/恢复，
   应正常出动画（`InvalidateGpuResources()` 后重建表面与位图）。

---

## 10. 原特性保留与性能底线（用户 2026-11-28 定）

- **原特性一个没删**：v3.2 的 Dock、顶栏、灵动岛、启动台、台前调度、桌面小组件、托盘、回收站、音乐胶囊、控制中心等，代码上只改了第 1 节表格里的 9 个文件，没动其他模块；新增的只有反向漏斗、镜像调起入口、电源返回值/兜底。
- **不新增常驻开销**：补丁没有新增线程、没有新增定时器（查到的 `SetTimer` 全是原有的）、没有后台轮询。手机镜像引擎只在用户点菜单时才拉起子进程，不点就不跑；退出 MacDock 时 `StopMirrors()` 清理掉拉起的子进程。
- **内存有上限**：快照缓存最多 8 项、单张边长最多 480px（约 0.5~0.9MB/张），绘制表面封顶 1280×900、0.68× 缩放；漏斗修法后表面与 GPU 位图跨动画复用，不再每次重建。卡顿修法本身就是减开销：点击路径不用 `PrintWindow`、位图不复制、布局不算两遍、帧时间钳制 33ms。
- **默认值改动只有两处**（`followMouseMonitor`、`menuBarReserveTop` 由 false 改 true），且只影响全新安装，老用户 `config.json` 里存的旧值优先；这两处都是轻量 AppBar 注册，不增加每帧工作。
- **真机验证时请顺带看**：任务管理器里 MacDock 的内存与 CPU， idle 时应与原版 v3.2 接近（作者宣称约 85MB、idle 0% CPU，本补丁未实测，以真机为准）；最小化/恢复 5 次后内存不应持续上涨（快照缓存有 8 项上限，表面复用后不应每轮新建）。

---

---

## 11. 漏斗“切成小长条 + 卡顿”修复（2026-11-28 用户真机反馈）

### 反馈

漏斗有了，但很卡顿，而且不是丝滑地变成漏斗，是被切成很多个小长条。

### 原因（代码里核对过的）

1. **条带太少**：`RenderFrame()` 把窗口画面切成 28 条水平长条，每条单独算宽度画出来。2560px 宽的窗口，每条漏斗边缘的台阶约 90px，肉眼就是一道道长条，不是连续曲线。
2. **每条亮度不同**：旧代码每条带按 `1 - 0.10 * um * funnelPhase` 压暗，越往下越暗，条带分界被亮度差直接画出来了。
3. **抗锯齿是 ALIASED**：条带边缘是硬边，接缝 0.6px 的重叠盖不住。
4. **时长太短**：0.30s 里帧数少，帧率一掉就跳帧。`Step()` 虽然钳制了 33ms，但如果每帧实际间隔 50ms，动画就是 20fps 在跳。

### 修法

- 条带 28 -> 128，台阶约 20px；条带间重叠 0.6 -> 2.0px；抗锯齿改 `PER_PRIMITIVE`；取消逐条压暗，只留整体淡出。
- 时长 0.30s -> 0.40s，多给几帧过渡。
- 没动漏斗曲线、没动缓存/表面复用、没动 33ms 钳制。

### 待真机验证

1. 最大化浏览器最小化/恢复各 5 次：还看不看得出一条条长条？漏斗边缘是不是连续曲线？
2. 如果还卡，报一下是最小化卡还是恢复卡、窗口多大，并看日志 `LastAvgFrameMs`：若 RenderFrame 本身超过 5ms，说明 128 条在你的机器上太重，回调到 64 条。

---

## 12. 按官网 v3.4.8 宣传片对齐漏斗（2026-11-28 用户要求）

### 官网核对结果

- 官网已升到 v3.4.8（此前是 v3.4.3），首页 32 秒宣传片约 9.5-10.5 秒处是漏斗演示。
- 演示里窗口是整张连续变形：顶部保持全宽圆角、两侧微凹收拢、底部短平边约顶部 1/4 宽，内容随收窄一起横向压缩倾斜，整个吸入约 1 秒，采样帧未见撕裂卡顿。
- 站内文案：“220 层神奇漏斗吸入”。没有出现“Genie”“最小化”字样，宣传片里没有反向恢复动画，CHANGELOG-v3.4.8.md 在网站上打不开（在便携版压缩包里）。

### 对齐修法

- 条带 128 -> 220（与官网层数一致），时长 0.40s -> 0.90s（与官网约 1 秒一致）。
- 打开时边缘色块：快照最外圈是边框/阴影/桌面色，左右各内收裁掉（目标矩形内收 1.5px，源矩形左右各裁 0.4%），圆角处若仍有残留需再加圆角裁剪。

### 待真机验证

1. 最小化一个最大化窗口：是不是整张连续变形、顶部全宽、底部约 1/4 宽、约 1 秒吸完？
2. 打开（恢复）时窗口边缘还有没有色块？有的话拍一张，说明是哪个边（上/下/左/右/圆角）。

---

## 13. Dock 一直隐藏 + 顶栏透明/吸附 + 漏斗对齐 v3.4.8 与“有时不走漏斗”修复（2026-11-28 用户确认）

用户用的是最新版 Actions #3（220 层、0.90s），录屏 3.8 秒（1920×1080@30fps）
显示：资源管理器窗口最小化时漏斗呈**白色空三角**往 Dock 扎，看不到窗口内容；
且有时最小化完全不走漏斗、直接消失。另确认三点：①要一个一直隐藏开关，
和 Windows 一样鼠标移到底部再出现，桌面状态显示、放大窗口时隐藏；
②顶栏无最大化时应透明、有最大化时吸附着色；③漏斗按官网动画来，0.90s 太慢。

### 13.1 Dock 一直隐藏开关（新增功能，v3.2 里没有）

**原因**：v3.2 只有两种隐藏——全屏隐藏（`hideOnFullscreen`，默认开）
与遮挡智能隐藏（`smartHide`，默认关）。“平时一直藏着、鼠标贴底才出来”
这种 Windows 任务栏式的常驻自动隐藏，v3.2 里没有这个功能和开关，
不是之前被删掉的（diff 可证：隐藏相关代码一行没动过）。

**修法**：

- 配置：新增 `dockAutoHide`（`Config.h/.cpp`，默认 **false**），
  设置 → 程序坞与美化 → “Dock 一直隐藏（仅桌面时显示，鼠标移到屏幕底部再出现）”，
  Dock 空白处右键全局菜单也加了同名项（ID 2023）。开关关时行为与原来一字不差。
- 判断口径（写死在这里）：**本显示器上有最大化窗口 = 隐藏；没有 = 显示**。
  最大化用 `FullscreenDetector::HasMaximizedWindow()`（新增）判定：
  `IsZoomed()`（WS_MAXIMIZE，含带 28px 顶栏预留的最大化窗口）或窗口矩形
  盖满整屏（无边框最大化/全屏兜底）。跳过最小化、cloaked、工具窗口、
  桌面/任务栏与 MacDock 自身窗口。**非最大化的普通窗口不触发**——桌面上
  飘一个小窗口时 Dock 仍显示；遮住 Dock 的情况由 `smartHide` 管，
  不是本开关的口径。
- 复用现有状态机，不另起线程/定时器：`CheckOcclusion()`（260ms 节拍，
  `kTimerOcclusion`）里 `wantHide` 增加 `dockAutoHide && maximized`，
  与 `smartHide`/`hideOnFullscreen` 是“或”关系；`ApplyLiveConfig()` 的
  `hideChanged` 也加了 `dockAutoHide`，设置里一拨开关立即生效。
  唤出复用现有机制：隐藏后 `SyncInputWindowBounds()` 把 Dock 输入窗收成
  屏幕底边 **3px** 的唤出带（不是 4px，这是现有机制的宽度，没改），
  鼠标贴底命中它就置 `m_revealPending`，120ms（`hideRevealDelayMs`）
  后唤出；鼠标离开 Dock 区域 **0.32s** 后再隐藏（`Step()` 里的
  `m_hideCooldownSec`）。
- 一个坑已修：`WM_MOUSEMOVE` 里贴底唤出原来被 `!m_fullscreenActive`
  挡住——最大化窗口在 `menuBarReserveTop` 关时盖满整屏，
  `m_fullscreenActive` 为 true，Dock 藏下去就再也唤不出来。
  现在 `dockAutoHide` 开时允许唤出（Windows 任务栏自动隐藏也是贴边就能唤出；
  真全屏游戏里贴底唤出 Dock 是可接受的代价，离开 0.32s 后仍会自动再藏）。

**真机验证**：

1. 开关开 → 纯桌面时 Dock 应显示；最大化浏览器 → Dock 滑出隐藏；
   还原窗口 → Dock 回来。
2. 最大化时鼠标贴到屏幕最底边 → Dock 唤出；鼠标移开 0.32s 后再藏。
3. 开一个非最大化的小窗口 → Dock 应仍显示（口径如此，不是 bug）。
4. 开关关 → 全屏隐藏/智能隐藏恢复成你之前的设置，不受本开关影响。

### 13.2 顶栏透明 / 吸附颜色（新增功能，v3.2 里没有）

**原因**：v3.2 顶栏毛玻璃不透明度是写死的（深色 0.28 / 浅色 0.36），
`MenuBarWindow::Configure()` 与 `ApplyTheme()` 里写死，
代码里没有任何按最大化状态切换的逻辑。“无最大化时透明、有最大化时着色”
是 v3.4.x 的行为，v3.2 里要现写，不是被删掉的。

**修法**：

- `DockWindow::CheckOcclusion()` 每 260ms 节拍里算一次本显示器最大化状态
  （与 13.1 共用 `HasMaximizedWindow()`），与隐藏开关无关——就算三个隐藏
  开关全关，顶栏切换照样工作。只在状态变化时才调
  `MenuBarWindow::SetMaximized()`（新增），内部只在变化时重建玻璃 tint，
  不每帧重建表面。
- `MenuBarWindow` 新增 `m_maximized`（初始 true = 着色态，与 v3.2 旧行为一致）：
  有最大化窗口时 0.28/0.36，无最大化窗口（纯桌面）时 **0.05** 近乎透明，
  只留文字图标，仍能吸附壁纸底色（HostBackdrop 模糊还在，只是 tint 几乎为零）。
  `Configure()` 与 `ApplyTheme()` 都改走该成员，不再写死。
- 一个坑已修：`GlassSurfaceWindow::RebuildBackdropBrush()` 全屏窗口路径
  把 tint 钳在 `[0.12, 0.88]`，0.05 会被钳回 0.12，透明出不来；
  下限改成 **0.05**（只改全屏窗口那支，卡片路径的 0.05 下限本来就够，不动）。

**真机验证**：

1. 纯桌面时顶栏应近乎透明，只能看到文字、图标和壁纸透过来；
   最大化任意窗口 → 顶栏恢复毛玻璃着色；还原窗口 → 3 秒内（实为 260ms 节拍）
   变回透明。
2. 深色/浅色主题各试一次（着色值不同：深色 0.28、浅色 0.36）。
3. 换显示器、开关菜单栏后，透明/着色状态不应卡住（`Configure()` 也走 `m_maximized`）。

### 13.3 漏斗按官网对齐 + “有时不走漏斗” + 白色空三角

**官网核对（已做过，见 §12）**：v3.4.8 宣传片 32 秒约 9.5–10.5 秒处，
顶部保持全宽圆角、两侧微凹收拢、底部短平边约顶部 1/4 宽、内容随收窄一起
横向压缩倾斜、整个吸入约 1 秒、220 层。

**用户录屏逐帧结论**（3.8 秒，1920×1080@30fps，抽帧核对）：
第 1 帧是最大化的资源管理器（白色窗口）；约 0.7 秒处出现一个白色三角往
Dock 扎，三角里看不到窗口内容；随后资源管理器消失，设置窗口留在前面。
白色三角不是“没画出来”，而是旧时序画出来的形状本身就是三角：
顶部从 t=0.14 就开始往下走、底部从 t=0 就往 Dock 冲，窗口还没收窄就整体
往下掉，0.5 秒里只剩一个往下扎的三角；叠加窗口本身通体白色，
三角里就更看不到内容。真正的空白捕获（见下）是另一回事。

**修法**：

- **时长 0.90s → 0.50s**（用户 2026-11-28 补充：0.90s 太慢，要快一点的感觉）。
  220 层不变。0.50s 在 180Hz 下约 90 帧、60Hz 下约 30 帧，仍够丝滑；
  真机还觉得慢可再调到 0.40s（改 `GenieMinimizeOverlay::StartAnimation` 里
  的 `m_durationSec` 与头文件默认值，两处要一起改）。
- **时序重写**（`RenderFrame()`）：分两段，先收窄、后滑动。
  Phase 1（t∈[0, 0.60]）只收窄不滑动——顶部 y 不动，底部口宽度从全宽
  收到顶部宽度的 1/4；Phase 2（t∈[0.55, 1.00]）再整体滑入 Dock，
  底部口从 1/4 宽继续收到 Dock 图标颈口（32px），顶部跟上。
  底部口半宽用 `Lerp(顶部宽×0.125, 颈口半宽 16px, slidePhase)` 实现，
  顶部全宽不动靠 `sCurve` 只收下半部。反向恢复共用同一条曲线倒着播，
  同样先展开、后上移。`botY` 改为 `EaseInOutCubic(t/0.85)`，
  底部在收窄段也同步向 Dock 伸展（经典漏斗的拉长感），顶部不动。
- **白色空三角 guard**：新增 `IsBlankSnapshot()`——均匀采样最多 256 个像素，
  全相同才判空白。捕获失败时 DIB 里可能全是同一个色（全白/全黑），
  播出来就是白色空三角；真实窗口哪怕通体白色也有标题栏/侧栏/文字，
  不会全像素相同。四处都过这个检查：新鲜缓存、极速现采、陈旧缓存、
  恢复（`PlayGenieForMinimizedHwnd` / `RestoreWindowWithGenie`）。
  空白就不用它，宁可直接最小化也不播一个空三角。
  误判边界：通体纯色的实色窗口也会被判空白而跳过漏斗——极少见，可接受。
- **“有时不走漏斗”回退路径核对**（全部核对过，不是猜的）：
  | 路径 | 触发条件 | 本次修法 |
  |---|---|---|
  | Dock 图标点前台窗口最小化 | `MinimizeWindowWithGenie` | 已有顺序：新鲜缓存（<2s 且矩形不变）→ 极速现采 → 陈旧缓存 → 直接最小化；本次加空白检查 |
  | 红黄绿按钮最小化 | `MinimizeHwndToDockWithGenie` → 同上 | 同上 |
  | 点 Dock 图标，`ActivateOrToggleApp` 返回已最小化窗口 | `TriggerMinimizeTrailForSlot` → `PlayGenieForMinimizedHwnd`（缓存专用） | 缓存缺失时无法补采（窗口已最小化，抓不到画面），仍直接最小化，**这是剩余的直接最小化条件**，见下 |
  | 恢复 | `RestoreWindowWithGenie` | 缓存缺失/空白/动画进行中时直接恢复，不变 |
  | `enableMinimizeAnim` 关 | 全部路径 | 直接最小化/恢复，是开关本意，不变 |
  - 本次修的缺口在**极速现采的门槛**：旧条件只认“前台窗口”——点 Dock 图标
    最小化一个**后台窗口**时，哪怕它根本没被别的窗口盖住，也直接拒绝现采；
    缓存又没有（后台缓存每 ~2s 只采前台窗口），就只能直接最小化。
    新条件：前台窗口，或 Z 序在它之上的可见窗口没有一个与它相交
    （`GetTopWindow` + `GW_HWNDNEXT` 逐个比矩形，跳过同进程/cloaked/
    不可见/最小化窗口）。这时从屏幕 DC 拷回来的就是它自己的像素，
    不会拷到遮挡物；真被盖住时仍拒绝。**点击路径上仍不调 PrintWindow**。

**仍会直接最小化的条件（不要当 bug 报）**：

1. 窗口已被别的窗口盖住且缓存里没有它（现采拒绝、缓存缺失）。
2. 窗口从未做过前台、且通过 `ActivateOrToggleApp` 路径最小化（ trail 只能用缓存）。
3. 快照是空白（全像素相同）——宁可直接最小化也不播空三角。
4. `enableMinimizeAnim` 关，或上一个漏斗动画还在播（0.50s 内连点）。

**真机验证**：

1. 最大化资源管理器（白色窗口）最小化 5 次：应看到顶部保全宽、底部先收
   到约 1/4 宽再滑入 Dock，全程 0.50s，能看到窗口内容跟着收窄，不应再出现
   白色空三角；恢复同样从 Dock 颈口展开。
2. 把一个窗口放在后台、不被盖住，点 Dock 图标最小化它：这次应走漏斗
   （旧版这里直接消失）。
3. 把一个窗口用别的窗口盖住一半再最小化：应走缓存漏斗或直接最小化，
   不应出现盖住它的那个窗口的画面被吸进 Dock。
4. 还觉得慢/快只报时长感觉即可，0.50s → 0.40s 是一行改动。

### 13.4 拖窗口到屏幕中间上方出现分屏窗口（不是 MacDock 的功能）

**核对结论**：在 `src/` 里 grep `Snap` / `分屏` / `贴靠`，MacDock 自身
**没有任何分屏/吸附逻辑**——命中的只有 `Spring::Snap()`（弹簧复位方法名）
和音乐胶囊的 `m_snap`（媒体会话快照），与窗口贴靠无关。
拖窗口到屏幕顶部/中间上方出现的分屏选择，是 **Windows 11 原生 Snap Layouts**。

**不要在 MacDock 里编一个开关**：那是系统行为，MacDock 管不着，
也关不掉它。

**关闭路径（Windows 设置，用户自己操作）**：设置 → 系统 → 多任务 →
贴靠窗口 → 取消勾选“将窗口拖到屏幕顶部时显示贴靠布局”
（同页的“将窗口拖到屏幕左/右边缘时自动贴靠”也可按需关掉）。
关掉后拖窗口到屏幕上方不再弹出分屏窗口，MacDock 本身不受影响。

### 13.5 本节改动文件

`Config.h/.cpp`（`dockAutoHide`）、`FullscreenDetector.h/.cpp`
（`HasMaximizedWindow`）、`DockWindow.h/.cpp`（`m_menuBarMaximized`、
`CheckOcclusion`、全局菜单 2023、`ApplyLiveConfig`、`WM_MOUSEMOVE` 唤出）、
`MenuBarWindow.h/.cpp`（`SetMaximized`/`m_maximized`）、
`GlassSurfaceWindow.cpp`（tint 钳制下限 0.12→0.05）、
`SettingsWindow.cpp`（开关 343）、`GenieMinimizeOverlay.h/.cpp`
（时长 0.50s、时序重写、空白检查、Z 序现采放宽）、`BUILD.md`（新配置项说明）。

**没有新增线程、没有新增定时器**：Dock 隐藏复用 260ms 的 `kTimerOcclusion`
节拍与现有 `m_occludedHide`/`m_revealActive`/`m_hideProgress` 状态机；
顶栏切换只在最大化状态变化时调一次 `ApplyTheme`；漏斗仍在同一条
VSync 驱动上。`HasMaximizedWindow` 每 260ms 枚举一次顶层窗口，
与 `Detect()` 已有的枚举同量级。
