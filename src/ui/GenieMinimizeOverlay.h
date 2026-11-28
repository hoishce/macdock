#pragma once

#include <cstdint>
#include <functional>
#include <unordered_map>
#include <vector>

#include "shell/IconExtractor.h"

class CompositionHost;
class GraphicsDevice;

// 1:1 macOS 神奇效果（Genie Effect）高性能硬件加速窗口收敛引擎（v3.2 极速重写 + 卡顿修复）：
// • 缓存优先：点击时先用最近 ~2s 的前台快照（<1.5ms 极速 BitBlt 采的），现采只走极速 BitBlt，
//   点击路径上绝不调 PrintWindow（旧代码被遮挡时同步阻塞目标进程 80~200ms，是首帧卡顿主因）
// • 绘制表面与 GPU 快照位图跨动画复用（只在尺寸/快照变化时重建），不再每次动画新建合成器表面
// • 紧凑包围盒动态裁剪画布 + 0.68× 渲染分辨率硬件上采样（填充带宽降低 6~12 倍，告别 4K 全屏重绘卡顿）
// • 彻底移除抖动的 WM_TIMER，由 DockWindow::Step()（DCompositionWaitForCompositorClock 60~240Hz VSync）原生驱动
// • 每帧时间钳制 33ms：慢帧只延长动画、不跳帧；异步 ShowWindowAsync 最小化并后置计时起点，首帧零卡顿
class GenieMinimizeOverlay {
public:
    using WakeCallback = std::function<void()>;

    GenieMinimizeOverlay() = default;
    GenieMinimizeOverlay(const GenieMinimizeOverlay&) = delete;
    GenieMinimizeOverlay& operator=(const GenieMinimizeOverlay&) = delete;
    ~GenieMinimizeOverlay();

    void Initialize(HINSTANCE hInst, CompositionHost& host, GraphicsDevice& gfx, WakeCallback onWake = {});

    // 轻量级缓存当前前台可见窗口快照（采用 <1.5ms 快速 BitBlt，不阻塞主线程）。
    void CacheWindowSnapshot(HWND hwnd);

    // 捕获窗口画面（若已最小化则取最近缓存帧）并立即启动「咻」一下吸入目标屏幕坐标的神奇漏斗动画。
    bool MinimizeWindowWithGenie(HWND hwnd, int targetScreenX, int targetScreenY, HMONITOR monitor);

    // 反向漏斗（restore）：用最小化时缓存的快照，从 Dock 图标颈口反向展开回缓存的完整窗口矩形，
    // 播完才真正 SW_RESTORE 真窗口。缓存缺失时返回 false，调用方回退到普通瞬间恢复。
    // Reverse Genie (restore): play the funnel backwards from the Dock icon neck back to the
    // cached full window rect, and only SW_RESTORE the real window when the animation ends.
    bool RestoreWindowWithGenie(HWND hwnd, int dockScreenX, int dockScreenY, HMONITOR monitor);

    // 当检测到外部已触发最小化事件时，使用缓存帧播放吸入目标 Dock 坐标的神奇动画。
    bool PlayGenieForMinimizedHwnd(HWND hwnd, int targetScreenX, int targetScreenY, HMONITOR monitor);

    // 由 DockWindow::Step() 在 VSync 时钟上每帧推进，返回是否仍在播放动画。
    bool Step();

    // 设备丢失时丢弃复用的 GPU 资源（绘制表面 + 已上传的快照位图），下次动画重建。
    // DockWindow::HandleDeviceLost() 调用；平时不调用，表面/位图在多次动画间复用。
    void InvalidateGpuResources();

    bool IsAnimating() const { return m_active; }
    float LastAvgFrameMs() const { return m_lastAvgFrameMs; }

private:
    struct CachedSnap {
        IconBitmap bmp;
        RECT lastRect{};
        ULONGLONG tickMs = 0;
    };

    static LRESULT CALLBACK WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam);

    static IconBitmap CaptureHwndFast(HWND hwnd, RECT& outRect, bool allowPrintWindowFallback);
    // 注意：bmp 只按 const& 传入，StartAnimation 同步上传 GPU 后即不再需要它，
    // 调用方自己决定是否 move 进缓存 —— 之前按值传入会在每次动画复制整张 BGRA 位图两次。
    // snapTickMs/snapHwnd 用于复用已上传的 GPU 位图：同一窗口同一快照不再重复上传。
    void StartAnimation(const IconBitmap& bmp, const RECT& srcScreenRect, int targetScreenX,
                        int targetScreenY, HMONITOR monitor, HWND hwndToMinimizeAfterCapture,
                        bool reverse = false, HWND hwndToRestoreAfterAnimation = nullptr,
                        ULONGLONG snapTickMs = 0, HWND snapHwnd = nullptr);
    void RenderFrame(float t);
    void StopAnimation();

    HWND m_hwnd = nullptr;
    CompositionHost* m_host = nullptr;
    GraphicsDevice* m_gfx = nullptr;
    WakeCallback m_onWake;

    wuc::Desktop::DesktopWindowTarget m_target{nullptr};
    wuc::ContainerVisual m_root{nullptr};
    wuc::SpriteVisual m_canvasVisual{nullptr};
    // 绘制表面在多次动画间复用（StopAnimation 不再释放它）：每次动画新建
    // CompositionDrawingSurface 是点击路径上的一次同步合成器分配，是卡顿来源之一。
    // 只有尺寸变化时才 Resize；设备丢失时由 InvalidateGpuResources() 丢弃。
    wuc::CompositionDrawingSurface m_surface{nullptr};
    int m_surfaceW = 0;
    int m_surfaceH = 0;
    // 已上传到 GPU 的快照位图同样跨动画复用：恢复动画用的就是最小化时那张快照，
    // 同一窗口同一 tick 不再重复 CreateBitmap。设备丢失时由 InvalidateGpuResources() 丢弃。
    winrt::com_ptr<ID2D1Bitmap1> m_frameGpuBmp;
    HWND m_gpuBmpHwnd = nullptr;
    ULONGLONG m_gpuBmpTickMs = 0;
    int m_gpuBmpW = 0;
    int m_gpuBmpH = 0;

    std::unordered_map<HWND, CachedSnap> m_cache;

    bool m_active = false;
    // 反向播放状态：true = 正在从 Dock 图标展开回完整窗口；结束时才恢复 m_hwndToRestore。
    bool m_reverse = false;
    HWND m_hwndToRestoreAfterAnimation = nullptr;
    int m_boxLeft = 0;
    int m_boxTop = 0;
    int m_boxW = 640;
    int m_boxH = 480;
    int m_surfW = 480;
    int m_surfH = 360;
    float m_scaleX = 1.0f;
    float m_scaleY = 1.0f;

    RECT m_srcLocal{};
    float m_dstLocalX = 320.0f;
    float m_dstLocalY = 440.0f;
    LARGE_INTEGER m_qpcFreq{};
    LARGE_INTEGER m_startQpc{};
    LARGE_INTEGER m_prevStepQpc{};
    // 钳制后的累计动画时间：Step() 每帧最多累进 33ms（约两帧 @60Hz），
    // 慢帧不会让 t 一次跳 0.1+ 造成肉眼可见的跳帧；代价是极端卡顿时动画总时长略超 0.30s。
    float m_clampedElapsedSec = 0.0f;
    float m_durationSec = 0.90f;

    // 帧耗时统计（用于验证零卡顿）
    int m_frameCount = 0;
    double m_frameMsAccum = 0.0;
    float m_lastAvgFrameMs = 0.0f;
};
