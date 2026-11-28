#pragma once

#include <string>

#include "app/Config.h"

namespace MirrorLauncher {

// 手机镜像：最小集成——MacDock 只负责以外挂子进程方式调起现成的开源镜像引擎，
// 自身不实现 AirPlay / ADB 协议、不随 MacDock 编译打包引擎。
//
// 安卓：scrcpy（Genymobile，Apache-2.0），USB 默认；androidMirrorTcpIp 非空时走 Wi-Fi。
// iPhone：UxPlay（FDH2，GPL-3.0），Wi-Fi AirPlay；iPhone 16 Pro Max 在控制中心
//   “屏幕镜像”里选 iPhoneMirrorServerName（默认 MacDock）。
//   注意：UxPlay 不支持 USB 直连 AirPlay；iPhone USB 镜像目前没有可用的开源外挂
//   引擎，此方向未实现（见 PATCH_NOTES.md），不要指望菜单里出现 USB 选项。
//
// 引擎查找顺序（两者相同）：
//   1) config.json 里配的完整路径（androidMirrorExePath / iPhoneMirrorExePath）；
//   2) MacDock.exe 所在目录下的 engines\scrcpy\scrcpy.exe / engines\uxplay\uxplay.exe；
//   3) 系统 PATH 里的 scrcpy.exe / uxplay.exe。
// 三处都找不到时启动函数返回 false（仅写日志），菜单点击无任何假成功提示。
// 子进程由 MacDock 持有句柄，退出 MacDock 时 StopMirrors() 负责清理。

// 启动安卓镜像（USB，或 androidMirrorTcpIp 指定的 Wi-Fi 目标）。
bool LaunchAndroidMirror(const DockConfig& cfg);

// 启动 iPhone 镜像（Wi-Fi AirPlay 接收器；需 iPhone 与电脑同一 Wi-Fi）。
bool LaunchIPhoneMirror(const DockConfig& cfg);

// 停止当前所有镜像子进程（退出 MacDock 时调用）。
void StopMirrors();

bool IsMirrorRunning();
bool IsAndroidMirrorRunning();
bool IsIPhoneMirrorRunning();

}  // namespace MirrorLauncher
