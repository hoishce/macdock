# BUILD.md — MacDock v3.2 补丁版编译与镜像引擎安装

本仓库是 MacDock v3.2.0（MIT，作者 wanghcongcong-lulu）在上游源码基础上的补丁版，
改动清单见 [PATCH_NOTES.md](PATCH_NOTES.md)。
**本机是 Linux 环境，未做过 Windows 实机编译；以下步骤按仓库自带的 `build.ps1` /
`CMakeLists.txt` 整理，未在真机上跑通过，第一次编译如遇问题请把报错原样发回。**

## 1. 本地编译（Windows）

要求：Windows 10/11 64 位；Visual Studio 2022 Build Tools（含 MSVC x64、
“C++ CMake tools for Windows”）；CMake 3.25+；Ninja（随 VS 的 CMake 组件自带）。

```powershell
.\build.ps1            # Release -> dist\MacDock.exe
.\build.ps1 -Config Debug
.\build.ps1 -Clean -Run
```

等价的手动命令（云端 Actions 用的就是这一套）：

```powershell
cmake -S . -B build -G Ninja -DCMAKE_BUILD_TYPE=Release
cmake --build build --config Release
ctest --test-dir build --output-on-failure
```

注意：

- 必须用 MSVC。`CMakeLists.txt` 明确拒绝非 MSVC 工具链；Linux 上 `g++/clang++`
  没有 Win32 / DirectComposition 头文件，**编不了**，不要尝试。
- 静态 CRT，输出是零依赖的单文件 `MacDock.exe`。
- 新增的 `src/shell/MirrorLauncher.cpp` 由 `CMakeLists.txt` 的
  `file(GLOB_RECURSE ... CONFIGURE_DEPENDS src/*.cpp)` 自动收录，**不用改 CMake**。
- 配置文件在 `%APPDATA%\MacDock\config.json`。
  补丁改的是**新安装的默认值**；已有 `config.json` 会覆盖默认值，
  老用户需在设置里手动打开“跟随鼠标切换显示器”和“顶部预留”，或删掉
  `config.json` 后重开一次。
- 新增配置项 `dockAutoHide`（§13，默认 false）：设置 → 程序坞与美化 →
  “Dock 一直隐藏（仅桌面时显示，鼠标移到屏幕底部再出现）”，或 Dock
  空白处右键菜单同名项。顶栏透明切换（纯桌面 0.05 / 有最大化窗口
  0.28/0.36）没有开关，Dock 每 260ms 自动判断最大化状态，无需配置。

## 2. 云端编译（GitHub Actions）

`.github/workflows/build-windows.yml`：push / PR 到 main 或手动触发时，
在 `windows-latest` 上用 MSVC + CMake + Ninja 编 Release，跑 `ctest`，
把 `MacDock.exe` 上传为 artifact（名 `MacDock-patched`）。

不下载任何 v3.4.3 的 zip/exe，不用任何 secret。产物在 Actions 页
→ 对应运行 → Artifacts 里下载。

## 3. 手机镜像引擎安装（补丁只提供“入口”，引擎本身不捆绑）

Dock 右键菜单 → “手机镜像：安卓 (scrcpy)” / “手机镜像：iPhone (AirPlay)”
调起的是**外挂引擎子进程**。引擎没装时点了菜单**不会有任何反应**，
只在 MacDock 日志里记一行（见第 4 节）。先按下面把引擎放到位：

### 安卓 — scrcpy（Genymobile，Apache-2.0）

1. 去 <https://github.com/Genymobile/scrcpy/releases> 下 Windows 版 zip
   （官方 release 自带 adb，不用另装 Android SDK）。
2. 解压到以下任一位置（按查找顺序）：
   - `MacDock.exe` 旁 `engines\scrcpy\scrcpy.exe`（推荐，随身携带）；
   - 或把 scrcpy 目录加进系统 PATH；
   - 或在设置里把完整路径填进 `androidMirrorExePath`。
3. USB：手机开 USB 调试，插线，点菜单即可（首次要在手机上点“允许 USB 调试”）。
4. Wi-Fi：Android 11+ 用无线调试——手机上开启无线调试并配对一次
   （`adb pair <手机IP>:<配对端口>`，配对码在手机上看），或先用 USB 跑一次
   `adb tcpip 5555` 再 `adb connect <手机IP>:5555`；然后在设置里填
   `androidMirrorTcpIp`（如 `192.168.1.50:5555`）再点菜单。
   scrcpy 本身不做配对，配对失败时 scrcpy 自己会报错退出。

### iPhone — UxPlay（FDH2，GPL-3.0），仅 Wi-Fi AirPlay

1. UxPlay 是 AirPlay 接收器：电脑冒充一台 AirPlay 设备，iPhone 在
   控制中心 → 屏幕镜像里选它。iPhone 16 Pro Max 可用。
2. Windows 上没有官方一键安装包，UxPlay 官方 README 给的是 MSYS2
   UCRT64 + GStreamer 的编译流程（<https://github.com/FDH2/UxPlay>），
   需自行按 README 编译；或用基于 UxPlay 的原生 Windows 移植
   AirPlay-Windows（<https://github.com/moieric11/AirPlay-Windows>）。
   两种都没在本环境验证过，装好后把 `uxplay.exe` 放到
   `MacDock.exe` 旁 `engines\uxplay\uxplay.exe`，或进 PATH，
   或在设置里填 `iPhoneMirrorExePath`。
3. 使用条件：iPhone 与电脑在**同一 Wi-Fi**；防火墙放行 `uxplay.exe`；
   Wi-Fi 须为“专用”网络；随后在 iPhone 控制中心 → 屏幕镜像里选
   服务器名（默认 `MacDock`，可在设置里改 `iPhoneMirrorServerName`）。
4. **USB 直连 AirPlay：UxPlay 不支持，MacDock 也不另写一套。这是明确的
   未实现项，不是“点了没反应”的 bug。** iPhone 想用线，只能等有可用的
   开源 USB AirPlay 方案，或走 v3.4.3 自带的 MirrorDock 引擎（不在本补丁内）。

## 4. 日志在哪

MacDock 的 `LOG(...)` 写到 `%APPDATA%\MacDock\` 下的日志文件
（由 `Log::Init` 在启动时指定目录）。镜像启动失败、电源执行失败的
错误码都在里面。报 bug 时请把相关几行贴出来，**不要只说“点了没反应”**。
