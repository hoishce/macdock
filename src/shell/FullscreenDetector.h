#pragma once

struct OcclusionState {
    bool fullscreen = false;  // 存在独占全屏游戏或无边框全屏应用覆盖当前显示器
    bool occluded = false;    // 存在可见未最小化的普通窗口与 Dock 区域相交
};

namespace FullscreenDetector {
OcclusionState Detect(HMONITOR monitor, const RECT& dockScreenRectPx);
// 本显示器上有无最大化窗口（§13 Dock 一直隐藏 + 顶栏透明切换共用）：
// IsZoomed()（WS_MAXIMIZE，含带 28px 顶栏预留的最大化窗口）或窗口矩形
// 覆盖整块显示器（无边框最大化/全屏）。跳过最小化、被 cloaked、工具窗口、
// 桌面/任务栏与 MacDock 自身窗口。非最大化的普通窗口不算——那是 smartHide 的事。
bool HasMaximizedWindow(HMONITOR monitor);
}  // namespace FullscreenDetector
