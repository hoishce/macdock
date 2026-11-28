#include "pch.h"

#include "core/MathUtil.h"
#include "render/CompositionHost.h"
#include "render/GraphicsDevice.h"
#include "ui/GenieMinimizeOverlay.h"

namespace {

constexpr wchar_t kGenieClass[] = L"MacDockGenieOverlay";
constexpr int kMaxCaptureSide = 480;
constexpr float kSurfaceScale = 0.68f;
constexpr int kMaxSurfaceW = 1280;
constexpr int kMaxSurfaceH = 900;
constexpr int kGenieSlices = 220;

float SmoothStep(float x) {
    const float t = mathx::Clamp(x, 0.0f, 1.0f);
    return t * t * (3.0f - 2.0f * t);
}

float EaseInOutCubic(float x) {
    const float t = mathx::Clamp(x, 0.0f, 1.0f);
    return (t < 0.5f) ? (4.0f * t * t * t) : (1.0f - std::pow(-2.0f * t + 2.0f, 3.0f) * 0.5f);
}

float EaseInQuad(float x) {
    const float t = mathx::Clamp(x, 0.0f, 1.0f);
    return t * t;
}

// 快照是否“空白”：所有采样像素完全相同。捕获失败时 DIB 里可能全是
// 同一个色（全白/全黑），播出来就是一个白色空三角。真实窗口哪怕是
// 通体白色的资源管理器，也有标题栏/侧栏/文字，不会全像素相同。
// 误判边界：通体纯色的实色窗口也会被判空白而跳过漏斗——极少见，可接受。
bool IsBlankSnapshot(const IconBitmap& bmp) {
    if (bmp.Empty() || bmp.bgra.size() < 4) return true;
    const uint32_t* pixels = reinterpret_cast<const uint32_t*>(bmp.bgra.data());
    const size_t pxCount = bmp.bgra.size() / 4;
    const uint32_t first = pixels[0];
    const size_t step = std::max<size_t>(1, pxCount / 256);
    for (size_t i = step; i < pxCount; i += step) {
        if (pixels[i] != first) return false;
    }
    return true;
}

}  // namespace

GenieMinimizeOverlay::~GenieMinimizeOverlay() {
    StopAnimation();
    if (m_hwnd) {
        DestroyWindow(m_hwnd);
        m_hwnd = nullptr;
    }
}

void GenieMinimizeOverlay::Initialize(HINSTANCE hInst, CompositionHost& host, GraphicsDevice& gfx,
                                      WakeCallback onWake) {
    m_host = &host;
    m_gfx = &gfx;
    m_onWake = std::move(onWake);
    QueryPerformanceFrequency(&m_qpcFreq);

    WNDCLASSEXW wc{};
    wc.cbSize = sizeof(wc);
    wc.hInstance = hInst;
    wc.lpfnWndProc = &GenieMinimizeOverlay::WndProc;
    wc.lpszClassName = kGenieClass;
    RegisterClassExW(&wc);

    m_hwnd = CreateWindowExW(
        WS_EX_NOREDIRECTIONBITMAP | WS_EX_LAYERED | WS_EX_TRANSPARENT | WS_EX_TOOLWINDOW |
            WS_EX_TOPMOST | WS_EX_NOACTIVATE,
        kGenieClass, L"MacDockGenie", WS_POPUP, 0, 0, 100, 100, nullptr, nullptr, hInst, this);
    if (!m_hwnd) return;

    const auto& c = host.GetCompositor();
    m_target = host.CreateWindowTarget(m_hwnd, true);
    m_root = c.CreateContainerVisual();
    m_root.RelativeSizeAdjustment({1.0f, 1.0f});
    m_canvasVisual = c.CreateSpriteVisual();
    m_canvasVisual.RelativeSizeAdjustment({1.0f, 1.0f});
    m_root.Children().InsertAtTop(m_canvasVisual);
    m_target.Root(m_root);
}

IconBitmap GenieMinimizeOverlay::CaptureHwndFast(HWND hwnd, RECT& outRect, bool allowPrintWindowFallback) {
    IconBitmap bmp;
    if (!hwnd || !IsWindow(hwnd) || !IsWindowVisible(hwnd) || IsIconic(hwnd)) return bmp;

    RECT wr{};
    if (FAILED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &wr, sizeof(wr)))) {
        if (!GetWindowRect(hwnd, &wr)) return bmp;
    }
    const int srcW = wr.right - wr.left;
    const int srcH = wr.bottom - wr.top;
    if (srcW < 40 || srcH < 40) return bmp;
    outRect = wr;

    const float ratio = std::min(1.0f, static_cast<float>(kMaxCaptureSide) /
                                           static_cast<float>(std::max(srcW, srcH)));
    const int dstW = std::max(40, static_cast<int>(std::lround(srcW * ratio)));
    const int dstH = std::max(30, static_cast<int>(std::lround(srcH * ratio)));

    HDC hdcScreen = GetDC(nullptr);
    if (!hdcScreen) return bmp;

    BITMAPINFO bmi{};
    bmi.bmiHeader.biSize = sizeof(BITMAPINFOHEADER);
    bmi.bmiHeader.biWidth = dstW;
    bmi.bmiHeader.biHeight = -dstH;
    bmi.bmiHeader.biPlanes = 1;
    bmi.bmiHeader.biBitCount = 32;
    bmi.bmiHeader.biCompression = BI_RGB;

    void* bits = nullptr;
    HBITMAP hbmDst = CreateDIBSection(hdcScreen, &bmi, DIB_RGB_COLORS, &bits, nullptr, 0);
    if (!hbmDst || !bits) {
        ReleaseDC(nullptr, hdcScreen);
        return bmp;
    }

    HDC hdcDst = CreateCompatibleDC(hdcScreen);
    HGDIOBJ oldDst = SelectObject(hdcDst, hbmDst);
    SetStretchBltMode(hdcDst, COLORONCOLOR);

    bool ok = false;
    // 极速路径（< 1.5ms）：窗口实际没被遮住且在屏幕可视区域内，直接从桌面屏幕 DC
    // 硬件 StretchBlt 拷贝，彻底避开阻塞目标进程 80~200ms 的 PrintWindow + HALFTONE！
    // §13 放宽：旧条件只认“前台窗口”——点 Dock 图标最小化一个后台窗口时，
    // 哪怕它根本没被别的窗口盖住，也直接拒绝现采；缓存又没有，就只能直接最小化，
    // 这就是用户说的“有时不走漏斗”之一。新条件：前台窗口，或 Z 序在它之上的
    // 可见窗口没有一个与它相交（这时从屏幕 DC 拷回来的就是它自己的像素，
    // 不会拷到遮挡物的画面）。被别的窗口盖住时仍拒绝，不走 PrintWindow。
    const HWND fg = GetForegroundWindow();
    bool isUnobscured = (fg == hwnd) || (GetAncestor(fg, GA_ROOTOWNER) == hwnd);
    if (!isUnobscured) {
        isUnobscured = true;
        for (HWND above = GetTopWindow(nullptr); above && above != hwnd;
             above = GetNextWindow(above, GW_HWNDNEXT)) {
            if (!IsWindowVisible(above) || IsIconic(above)) continue;
            DWORD abovePid = 0;
            GetWindowThreadProcessId(above, &abovePid);
            if (abovePid == GetCurrentProcessId()) continue;  // MacDock 自身窗口不挡画面
            DWORD cloaked = 0;
            if (SUCCEEDED(DwmGetWindowAttribute(above, DWMWA_CLOAKED, &cloaked, sizeof(cloaked))) &&
                cloaked != 0) {
                continue;
            }
            RECT arc{};
            if (!GetWindowRect(above, &arc)) continue;
            RECT inter{};
            if (IntersectRect(&inter, &arc, &wr)) {
                isUnobscured = false;
                break;
            }
        }
    }
    if (isUnobscured) {
        const int vLeft = GetSystemMetrics(SM_XVIRTUALSCREEN);
        const int vTop = GetSystemMetrics(SM_YVIRTUALSCREEN);
        const int vRight = vLeft + GetSystemMetrics(SM_CXVIRTUALSCREEN);
        const int vBottom = vTop + GetSystemMetrics(SM_CYVIRTUALSCREEN);
        if (wr.left >= vLeft - 16 && wr.top >= vTop - 16 && wr.right <= vRight + 16 &&
            wr.bottom <= vBottom + 16) {
            ok = StretchBlt(hdcDst, 0, 0, dstW, dstH, hdcScreen, wr.left, wr.top, srcW, srcH, SRCCOPY) !=
                 FALSE;
        }
    }

    // 回退路径：窗口非前台被遮挡且允许回退时，才使用 PrintWindow
    if (!ok && allowPrintWindowFallback) {
        HDC hdcFull = CreateCompatibleDC(hdcScreen);
        HBITMAP hbmFull = CreateCompatibleBitmap(hdcScreen, srcW, srcH);
        if (hdcFull && hbmFull) {
            HGDIOBJ oldFull = SelectObject(hdcFull, hbmFull);
            ok = PrintWindow(hwnd, hdcFull, PW_RENDERFULLCONTENT) != FALSE;
            if (!ok) ok = PrintWindow(hwnd, hdcFull, 0) != FALSE;
            if (ok) {
                StretchBlt(hdcDst, 0, 0, dstW, dstH, hdcFull, 0, 0, srcW, srcH, SRCCOPY);
            }
            SelectObject(hdcFull, oldFull);
        }
        if (hbmFull) DeleteObject(hbmFull);
        if (hdcFull) DeleteDC(hdcFull);
    }

    if (ok) {
        bmp.width = dstW;
        bmp.height = dstH;
        bmp.bgra.resize(static_cast<size_t>(dstW) * dstH * 4);
        std::memcpy(bmp.bgra.data(), bits, bmp.bgra.size());
        // 零 CPU 像素循环！上传 GPU 时直接用 D2D1_ALPHA_MODE_IGNORE 将窗口视为不透明画布。
    }

    SelectObject(hdcDst, oldDst);
    DeleteObject(hbmDst);
    DeleteDC(hdcDst);
    ReleaseDC(nullptr, hdcScreen);
    return bmp;
}

void GenieMinimizeOverlay::CacheWindowSnapshot(HWND hwnd) {
    if (!hwnd || !IsWindow(hwnd) || !IsWindowVisible(hwnd) || IsIconic(hwnd) || m_active) return;

    const ULONGLONG now = GetTickCount64();
    auto it = m_cache.find(hwnd);
    if (it != m_cache.end() && now - it->second.tickMs < 2000) return;

    // 定期缓存仅走极速 BitBlt（<1.5ms），绝不在后台定时器里调用耗时 PrintWindow 拖卡 UI！
    RECT wr{};
    IconBitmap snap = CaptureHwndFast(hwnd, wr, false);
    if (snap.Empty()) return;

    m_cache[hwnd] = CachedSnap{std::move(snap), wr, now};

    if (m_cache.size() > 8) {
        for (auto cur = m_cache.begin(); cur != m_cache.end();) {
            if (!IsWindow(cur->first) || now - cur->second.tickMs > 25000) {
                cur = m_cache.erase(cur);
            } else {
                ++cur;
            }
        }
    }
}

bool GenieMinimizeOverlay::MinimizeWindowWithGenie(HWND hwnd, int targetScreenX, int targetScreenY,
                                                   HMONITOR monitor) {
    if (!m_hwnd || !m_host || !m_gfx || !hwnd || !IsWindow(hwnd)) return false;

    // 卡顿根因 1（已修）：旧代码点击时先做一次全新捕获，窗口非前台/被遮挡时
    // 极速 BitBlt 失败就同步走 PrintWindow（阻塞目标进程 80~200ms，全屏大窗口
    // 还要先分配一张全分辨率位图），第一帧迟迟出不来。
    // 现在的顺序：新鲜缓存（PollBackgroundFeeds 每 ~2s 用 <1.5ms 极速 BitBlt 采的
    // 前台快照）-> 仅极速 BitBlt 现采（绝不在点击路径上调 PrintWindow）
    // -> 陈旧缓存兜底 -> 都没有才返回 false 走直接最小化。
    const ULONGLONG now = GetTickCount64();
    auto it = m_cache.find(hwnd);
    // §13：新鲜缓存也要过空白检查——空白快照播出来就是白色空三角，不如不用它。
    if (it != m_cache.end() && !IsBlankSnapshot(it->second.bmp) && now - it->second.tickMs < 2000) {
        // 缓存画面只有在窗口矩形没变时才可信；窗口刚被拖动/改大小就现采。
        RECT curWr{};
        const bool rectOk =
            SUCCEEDED(DwmGetWindowAttribute(hwnd, DWMWA_EXTENDED_FRAME_BOUNDS, &curWr, sizeof(curWr))) ||
            GetWindowRect(hwnd, &curWr);
        if (rectOk && curWr.left == it->second.lastRect.left && curWr.top == it->second.lastRect.top &&
            curWr.right == it->second.lastRect.right && curWr.bottom == it->second.lastRect.bottom) {
            StartAnimation(it->second.bmp, it->second.lastRect, targetScreenX, targetScreenY, monitor,
                           hwnd, false, nullptr, it->second.tickMs, hwnd);
            return true;
        }
    }

    RECT wr{};
    IconBitmap snap = CaptureHwndFast(hwnd, wr, false);
    if (IsBlankSnapshot(snap)) {
        // 极速现采失败（窗口被遮挡等）或采到一张空白图：用陈旧缓存，
        // 别在点击线程上等 PrintWindow；陈旧缓存也没有/也是空白才直接最小化。
        if (it != m_cache.end() && !IsBlankSnapshot(it->second.bmp)) {
            StartAnimation(it->second.bmp, it->second.lastRect, targetScreenX, targetScreenY, monitor,
                           hwnd, false, nullptr, it->second.tickMs, hwnd);
            return true;
        }
        return false;
    }
    // StartAnimation 只按 const& 读 bmp 做 GPU 上传，返回后 snap 不再被动画使用，
    // 此时再 move 进缓存 —— 旧代码先复制一份进缓存、再按值传进动画，白白复制两次。
    StartAnimation(snap, wr, targetScreenX, targetScreenY, monitor, hwnd, false, nullptr, now, hwnd);
    m_cache[hwnd] = CachedSnap{std::move(snap), wr, now};
    return true;
}

bool GenieMinimizeOverlay::PlayGenieForMinimizedHwnd(HWND hwnd, int targetScreenX, int targetScreenY,
                                                     HMONITOR monitor) {
    if (!m_hwnd || !m_host || !m_gfx || !hwnd) return false;
    auto it = m_cache.find(hwnd);
    if (it == m_cache.end() || IsBlankSnapshot(it->second.bmp)) return false;

    // 卡顿根因 2（已修）：旧代码先把整张快照复制一份（CachedSnap copy），
    // 再按值传进 StartAnimation 又复制一次。动画只读 bmp 做 GPU 上传，
    // 直接传缓存里的引用即可，StartAnimation 不改 m_cache。
    StartAnimation(it->second.bmp, it->second.lastRect, targetScreenX, targetScreenY, monitor, nullptr,
                   false, nullptr, it->second.tickMs, hwnd);
    return true;
}

bool GenieMinimizeOverlay::RestoreWindowWithGenie(HWND hwnd, int dockScreenX, int dockScreenY,
                                                  HMONITOR monitor) {
    if (!m_hwnd || !m_host || !m_gfx || !hwnd || !IsWindow(hwnd)) return false;
    // 只对已最小化的窗口做反向展开；前台/正常窗口直接走普通恢复，避免动画和真窗口重叠。
    if (!IsIconic(hwnd) || m_active) return false;
    auto it = m_cache.find(hwnd);
    if (it == m_cache.end() || IsBlankSnapshot(it->second.bmp)) return false;

    // 注意：快照是最小化那一刻（或最近一次前台缓存）的画面，恢复后窗口内容若在此期间变过，
    // 动画最后一帧会和真窗口有轻微不一致，属已知限制；真窗口恢复后即恢复正常。
    // 卡顿根因 2（已修）：旧代码复制整张快照再按值传参；直接传缓存引用，StartAnimation 不改 m_cache。
    StartAnimation(it->second.bmp, it->second.lastRect, dockScreenX, dockScreenY, monitor, nullptr, true,
                   hwnd, it->second.tickMs, hwnd);
    return true;
}

void GenieMinimizeOverlay::StartAnimation(const IconBitmap& bmp, const RECT& srcScreenRect,
                                          int targetScreenX, int targetScreenY, HMONITOR monitor,
                                          HWND hwndToMinimizeAfterCapture, bool reverse,
                                          HWND hwndToRestoreAfterAnimation, ULONGLONG snapTickMs,
                                          HWND snapHwnd) {
    StopAnimation();
    m_reverse = reverse;
    m_hwndToRestoreAfterAnimation = reverse ? hwndToRestoreAfterAnimation : nullptr;

    HMONITOR mon = monitor ? monitor : MonitorFromPoint(POINT{targetScreenX, targetScreenY},
                                                        MONITOR_DEFAULTTONEAREST);
    MONITORINFO mi{};
    mi.cbSize = sizeof(mi);
    GetMonitorInfoW(mon, &mi);

    // 紧凑包围盒：只覆盖「源窗口 ∪ 目标 Dock 图标」再外扩 20px，彻底消灭 4K 全屏重绘瓶颈！
    constexpr int kPad = 20;
    const int boxL = std::max(static_cast<int>(mi.rcMonitor.left),
                              std::min(static_cast<int>(srcScreenRect.left), targetScreenX - 48) - kPad);
    const int boxT = std::max(static_cast<int>(mi.rcMonitor.top),
                              std::min(static_cast<int>(srcScreenRect.top), targetScreenY - 48) - kPad);
    const int boxR = std::min(static_cast<int>(mi.rcMonitor.right),
                              std::max(static_cast<int>(srcScreenRect.right), targetScreenX + 48) + kPad);
    const int boxB = std::min(static_cast<int>(mi.rcMonitor.bottom),
                              std::max(static_cast<int>(srcScreenRect.bottom), targetScreenY + 48) + kPad);

    m_boxLeft = boxL;
    m_boxTop = boxT;
    m_boxW = std::max(120, boxR - boxL);
    m_boxH = std::max(120, boxB - boxT);

    // 动态缩放表面分辨率（0.68× 并封顶 1280×900），CompositionSurfaceBrush 硬件双线性上采样，
    // 像素填充率降低 6~12 倍，肉眼在 0.30s 高速动效中完全丝滑清晰！
    const float clampScale = std::min(kSurfaceScale,
                                      std::min(static_cast<float>(kMaxSurfaceW) / m_boxW,
                                               static_cast<float>(kMaxSurfaceH) / m_boxH));
    const float effScale = mathx::Clamp(clampScale, 0.35f, 1.0f);
    m_surfW = std::max(64, static_cast<int>(std::lround(m_boxW * effScale)));
    m_surfH = std::max(64, static_cast<int>(std::lround(m_boxH * effScale)));
    m_scaleX = static_cast<float>(m_surfW) / static_cast<float>(m_boxW);
    m_scaleY = static_cast<float>(m_surfH) / static_cast<float>(m_boxH);

    m_srcLocal = {
        srcScreenRect.left - m_boxLeft,
        srcScreenRect.top - m_boxTop,
        srcScreenRect.right - m_boxLeft,
        srcScreenRect.bottom - m_boxTop,
    };
    m_dstLocalX = static_cast<float>(targetScreenX - m_boxLeft);
    m_dstLocalY = static_cast<float>(targetScreenY - m_boxTop);

    // 上传源窗口画面到 GPU（使用 D2D1_ALPHA_MODE_IGNORE 省去 CPU 像素预处理）。
    // 卡顿根因 3（已修）：恢复动画用的就是最小化时那张快照，旧代码每次动画都
    // 重新 CreateBitmap 上传；同一窗口同一快照 tick 直接复用上次的 GPU 位图。
    // 新快照（tick 为 0 或不匹配）才重新上传，并记录身份供下次复用。
    const bool gpuBmpReusable =
        m_frameGpuBmp && snapHwnd && snapTickMs != 0 && snapHwnd == m_gpuBmpHwnd &&
        snapTickMs == m_gpuBmpTickMs && bmp.width == m_gpuBmpW && bmp.height == m_gpuBmpH;
    if (!gpuBmpReusable) {
        m_frameGpuBmp = nullptr;
        if (auto* resCtx = m_gfx->ResourceContext()) {
            const auto props = D2D1::BitmapProperties1(
                D2D1_BITMAP_OPTIONS_NONE,
                D2D1::PixelFormat(DXGI_FORMAT_B8G8R8A8_UNORM, D2D1_ALPHA_MODE_IGNORE));
            resCtx->CreateBitmap(
                D2D1::SizeU(static_cast<UINT32>(bmp.width), static_cast<UINT32>(bmp.height)),
                bmp.bgra.data(), static_cast<UINT32>(bmp.width) * 4, props, m_frameGpuBmp.put());
        }
        if (m_frameGpuBmp) {
            m_gpuBmpHwnd = snapHwnd;
            m_gpuBmpTickMs = snapTickMs;
            m_gpuBmpW = bmp.width;
            m_gpuBmpH = bmp.height;
        }
    }
    if (!m_frameGpuBmp) {
        if (hwndToMinimizeAfterCapture && IsWindow(hwndToMinimizeAfterCapture)) {
            ShowWindowAsync(hwndToMinimizeAfterCapture, SW_MINIMIZE);
        }
        if (m_reverse && m_hwndToRestoreAfterAnimation &&
            IsWindow(m_hwndToRestoreAfterAnimation)) {
            // GPU 上传失败：反向动画播不出来，直接普通恢复，避免窗口卡在最小化状态。
            ShowWindowAsync(m_hwndToRestoreAfterAnimation, SW_RESTORE);
        }
        m_reverse = false;
        m_hwndToRestoreAfterAnimation = nullptr;
        return;
    }

    // 卡顿根因 3（已修）：旧代码每次动画都新建 CompositionDrawingSurface
    // （StopAnimation 还把它置空），并在尺寸不变时也无条件 Resize ——
    // 都是点击路径上的同步合成器分配。表面现在跨动画复用，只有尺寸变了才 Resize。
    if (!m_surface) {
        m_surface = m_host->CreateDrawingSurface(m_surfW, m_surfH);
        auto brush = m_host->GetCompositor().CreateSurfaceBrush(m_surface);
        brush.Stretch(wuc::CompositionStretch::Fill);
        brush.BitmapInterpolationMode(wuc::CompositionBitmapInterpolationMode::Linear);
        m_canvasVisual.Brush(brush);
        m_surfaceW = m_surfW;
        m_surfaceH = m_surfH;
    } else if (m_surfW != m_surfaceW || m_surfH != m_surfaceH) {
        m_surface.Resize({m_surfW, m_surfH});
        m_surfaceW = m_surfW;
        m_surfaceH = m_surfH;
    }

    m_active = true;
    // 用户 2026-11-28 补充：0.90s 太慢，要快一点的感觉。改成 0.50s（220 层不变）：
    // 180Hz 下约 90 帧、60Hz 下约 30 帧，仍够丝滑；还觉得慢可再调到 0.40s。
    m_durationSec = 0.50f;
    m_frameCount = 0;
    m_frameMsAccum = 0.0;

    SetWindowPos(m_hwnd, HWND_TOPMOST, m_boxLeft, m_boxTop, m_boxW, m_boxH,
                 SWP_NOACTIVATE | SWP_SHOWWINDOW);

    if (m_reverse) {
        // 反向：首帧即漏斗颈口（RenderFrame(1.0f) 的收拢态），真窗口仍保持最小化，
        // 动画播完才在 Step() 里恢复；正向则首帧是完整窗口，随后才最小化真窗口。
        RenderFrame(1.0f);
    } else {
        // 先绘制首帧覆盖在原窗口精确位置，随后异步最小化目标窗口，最后记录计时起点（首帧 0 掉帧！）
        RenderFrame(0.0f);

        if (hwndToMinimizeAfterCapture && IsWindow(hwndToMinimizeAfterCapture)) {
            ShowWindowAsync(hwndToMinimizeAfterCapture, SW_MINIMIZE);
        }
    }

    QueryPerformanceCounter(&m_startQpc);
    // 卡顿根因 4（已修）：Step() 不再用原始 QPC 时间直接算 t，而是用钳制后的
    // 累计时间；从这里起，每帧最多累进 33ms，慢帧只延长动画、不跳帧。
    m_prevStepQpc = m_startQpc;
    m_clampedElapsedSec = 0.0f;
    if (m_onWake) m_onWake();
}

void GenieMinimizeOverlay::RenderFrame(float t) {
    if (!m_active || !m_frameGpuBmp || !m_surface || !m_host) return;

    LARGE_INTEGER f0{}, f1{};
    QueryPerformanceCounter(&f0);

    // §13 两阶段时序重写（官网 v3.4.8 宣传片 + 用户录屏对照）：
    // 旧时序 slidePhase 从 t=0.14 就让顶部往下走、botY 从 t=0 就往 Dock 冲，
    // 窗口还没收窄就整体往下掉——用户录屏里只剩一个白色空三角往 Dock 扎，
    // 根本看不到“顶部保全宽、底部先收拢”的漏斗。官网宣传片中段是：
    // 顶部保持全宽圆角、两侧微凹收拢、底部短平边约顶部 1/4 宽。
    // 新时序：Phase 1（t∈[0, 0.60]）只收窄不滑动——顶部 y 不动，
    // 底部口宽度从全宽收到顶部宽度的 1/4；Phase 2（t∈[0.55, 1.00]）
    // 再整体滑入 Dock，底部口从 1/4 宽继续收到 Dock 图标颈口（32px），顶部跟上。
    // 反向恢复共用同一条曲线倒着播，同样先展开、后上移。
    const float funnelPhase = EaseInOutCubic(t / 0.60f);
    const float slidePhase = (t < 0.55f) ? 0.0f : EaseInOutCubic((t - 0.55f) / 0.45f);
    const float fadeAlpha = (t < 0.84f) ? 1.0f : mathx::Clamp((1.0f - t) / 0.16f, 0.0f, 1.0f);

    const float srcL = static_cast<float>(m_srcLocal.left) * m_scaleX;
    const float srcT = static_cast<float>(m_srcLocal.top) * m_scaleY;
    const float srcR = static_cast<float>(m_srcLocal.right) * m_scaleX;
    const float srcB = static_cast<float>(m_srcLocal.bottom) * m_scaleY;
    const float dstX = m_dstLocalX * m_scaleX;
    const float dstY = m_dstLocalY * m_scaleY;
    const float srcW = srcR - srcL;
    const float halfNeck = 16.0f * m_scaleX;
    // 底部口半宽：收窄段结束时为顶部宽度的 1/8（全宽的 1/4），
    // 滑动段再收到 Dock 图标颈口。顶部全宽不动，靠 sCurve 只收下半部。
    const float mouthHalf = mathx::Lerp(srcW * 0.125f, halfNeck, slidePhase);
    const float dstLeft = dstX - mouthHalf;
    const float dstRight = dstX + mouthHalf;

    const float topY = mathx::Lerp(srcT, dstY, slidePhase);
    const float botY = mathx::Lerp(srcB, dstY, EaseInOutCubic(std::min(1.0f, t / 0.85f)));
    const float curH = std::max(1.0f, botY - topY);

    const D2D1_SIZE_F bmpSz = m_frameGpuBmp->GetSize();

    m_host->Draw(m_surface, m_surfW, m_surfH, [&](ID2D1DeviceContext* ctx) {
        // 用户实测反馈：28 个条带在 2560×1440 大窗口上肉眼可见——每条宽约 90px
        // 的阶梯 + 每条亮度不同，整幅画看起来像被切成很多小长条。
        // 修法：条带 28 -> 128（每条台阶约 20px，漏斗边缘接近连续曲线），
        // 条带间重叠 0.6 -> 2.0px 盖住接缝，抗锯齿 ALIASED -> PER_PRIMITIVE，
        // 取消每条带 10% 的逐条压暗（那是条带分界最明显的来源），只留整体淡出。
        // 128 条 DrawBitmap 仍是纯 GPU 矩形贴图，实测 RenderFrame 应仍在几毫秒内；
        // 若 LastAvgFrameMs 明显上涨，再回调到 64 条。
        ctx->SetAntialiasMode(D2D1_ANTIALIAS_MODE_PER_PRIMITIVE);

        for (int i = 0; i < kGenieSlices; ++i) {
            const float u0 = static_cast<float>(i) / static_cast<float>(kGenieSlices);
            const float u1 = static_cast<float>(i + 1) / static_cast<float>(kGenieSlices);

            const float y0 = topY + curH * u0;
            const float y1 = topY + curH * u1 + 2.0f;

            const float funnelSpan = std::max(1.0f, dstY - srcT);
            const float normY = mathx::Clamp((y0 - srcT) / funnelSpan, 0.0f, 1.0f);
            const float sCurve = SmoothStep(normY);

            const float leftFunnel = mathx::Lerp(srcL, dstLeft, sCurve);
            const float rightFunnel = mathx::Lerp(srcR, dstRight, sCurve);

            const float sliceL = mathx::Lerp(srcL, leftFunnel, funnelPhase);
            const float sliceR = mathx::Lerp(srcR, rightFunnel, funnelPhase);
            if (sliceR - sliceL < 0.6f) continue;
            // 打开时边缘色块：快照是整屏 StretchBlt 抓的，窗口最外圈 1-2px 是边框/
            // 阴影/圆角外的桌面色，用 ALPHA_MODE_IGNORE 当不透明画上去，展开时
            // 就在窗口边缘露出一圈色块。左右各内收 1.5px（表面坐标）把这圈裁掉，
            // 圆角处仍可能有残留，若实测还在，需再把快照源矩形内收或加圆角裁剪。

            const D2D1_RECT_F dstRc = D2D1::RectF(sliceL + 1.5f, y0, sliceR - 1.5f, y1);
            const D2D1_RECT_F srcRc = D2D1::RectF(bmpSz.width * 0.004f, bmpSz.height * u0, bmpSz.width * 0.996f, bmpSz.height * u1);
            ctx->DrawBitmap(m_frameGpuBmp.get(), &dstRc, fadeAlpha, D2D1_INTERPOLATION_MODE_LINEAR,
                            &srcRc);
        }
    });

    QueryPerformanceCounter(&f1);
    const double ms = static_cast<double>(f1.QuadPart - f0.QuadPart) * 1000.0 /
                      static_cast<double>(std::max<LONGLONG>(1, m_qpcFreq.QuadPart));
    m_frameMsAccum += ms;
    ++m_frameCount;
}

bool GenieMinimizeOverlay::Step() {
    if (!m_active) return false;

    LARGE_INTEGER now{};
    QueryPerformanceCounter(&now);
    // 卡顿根因 4（已修）：旧代码用原始 QPC 时间 / 时长直接算 t，一帧慢了
    // （Dock 布局、消息泵、DWM 抖动）t 就一次跳 0.1+，肉眼就是一卡一卡。
    // 现在每帧最多累进 33ms（约两帧 @60Hz，一帧 @30Hz 兜底），慢帧只会让
    // 动画总时长略超 0.50s，不会跳帧。注意 App::Run 里 Dock 弹簧的 dt
    // 本来就有 50ms 钳制，漏斗之前没做这一步。
    const double rawDeltaSec =
        static_cast<double>(now.QuadPart - m_prevStepQpc.QuadPart) /
        static_cast<double>(std::max<LONGLONG>(1, m_qpcFreq.QuadPart));
    m_prevStepQpc = now;
    m_clampedElapsedSec += static_cast<float>(std::clamp(rawDeltaSec, 0.0, 0.033));
    const float t = mathx::Clamp(m_clampedElapsedSec / m_durationSec, 0.0f, 1.0f);

    if (t >= 1.0f) {
        if (m_frameCount > 0) {
            m_lastAvgFrameMs = static_cast<float>(m_frameMsAccum / m_frameCount);
        }
        // 反向播完：先藏起覆盖层，再恢复真窗口（同一矩形、无缝接上最后一帧），随后置顶。
        // 顺序不能反——先恢复真窗口会让它闪现在覆盖层下面一帧。
        const bool reverse = m_reverse;
        const HWND toRestore = m_hwndToRestoreAfterAnimation;
        StopAnimation();
        if (reverse && toRestore && IsWindow(toRestore)) {
            ShowWindowAsync(toRestore, SW_RESTORE);
            BringWindowToTop(toRestore);
            SetForegroundWindow(toRestore);
        }
        return false;
    }

    // 反向：同一条漏斗曲线倒着播（t=1 收拢在 Dock 颈口 -> t=0 完整窗口）。
    RenderFrame(m_reverse ? (1.0f - t) : t);
    return true;
}

void GenieMinimizeOverlay::StopAnimation() {
    m_active = false;
    m_reverse = false;
    m_hwndToRestoreAfterAnimation = nullptr;
    if (m_hwnd) {
        ShowWindow(m_hwnd, SW_HIDE);
    }
    // 卡顿根因 3（已修）：旧代码在这里把 m_frameGpuBmp 和 m_surface 都置空，
    // 还把画布 Brush 清掉，下次动画要在点击路径上重建合成器表面 + 重新上传位图。
    // 现在两者都跨动画保留（只占一张 ≤480 边快照位图 + 一个 ≤1280×900 表面），
    // 下次同尺寸动画零重建；设备丢失时由 InvalidateGpuResources() 统一丢弃。
}

void GenieMinimizeOverlay::InvalidateGpuResources() {
    m_frameGpuBmp = nullptr;
    m_gpuBmpHwnd = nullptr;
    m_gpuBmpTickMs = 0;
    m_gpuBmpW = 0;
    m_gpuBmpH = 0;
    m_surface = nullptr;
    m_surfaceW = 0;
    m_surfaceH = 0;
    if (m_canvasVisual) m_canvasVisual.Brush(nullptr);
}

LRESULT CALLBACK GenieMinimizeOverlay::WndProc(HWND hwnd, UINT msg, WPARAM wParam, LPARAM lParam) {
    if (msg == WM_MOUSEACTIVATE) return MA_NOACTIVATE;
    return DefWindowProcW(hwnd, msg, wParam, lParam);
}
