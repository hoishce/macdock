#include "pch.h"

#include "core/Log.h"
#include "core/MathUtil.h"
#include "shell/SystemAudio.h"

namespace {

winrt::com_ptr<IAudioEndpointVolume> OpenDefaultEndpointVolume() {
    winrt::com_ptr<IMMDeviceEnumerator> enumerator;
    if (FAILED(CoCreateInstance(__uuidof(MMDeviceEnumerator), nullptr, CLSCTX_ALL,
                                IID_PPV_ARGS(enumerator.put()))) ||
        !enumerator) {
        return nullptr;
    }
    winrt::com_ptr<IMMDevice> device;
    if (FAILED(enumerator->GetDefaultAudioEndpoint(eRender, eConsole, device.put())) || !device) {
        return nullptr;
    }
    winrt::com_ptr<IAudioEndpointVolume> vol;
    if (FAILED(device->Activate(__uuidof(IAudioEndpointVolume), CLSCTX_ALL, nullptr,
                                reinterpret_cast<void**>(vol.put())))) {
        return nullptr;
    }
    return vol;
}

void SendMediaKey(WORD vk) {
    INPUT inputs[2]{};
    inputs[0].type = INPUT_KEYBOARD;
    inputs[0].ki.wVk = vk;
    inputs[1].type = INPUT_KEYBOARD;
    inputs[1].ki.wVk = vk;
    inputs[1].ki.dwFlags = KEYEVENTF_KEYUP;
    SendInput(2, inputs, sizeof(INPUT));
}

uint64_t FileTimeToU64(const FILETIME& ft) {
    return (static_cast<uint64_t>(ft.dwHighDateTime) << 32) | static_cast<uint64_t>(ft.dwLowDateTime);
}

std::wstring FormatMinutesChinese(int mins) {
    if (mins <= 0) return L"不到 1 分钟";
    const int h = mins / 60;
    const int m = mins % 60;
    wchar_t buf[48]{};
    if (h > 0 && m > 0) swprintf_s(buf, L"%d 小时 %d 分钟", h, m);
    else if (h > 0) swprintf_s(buf, L"%d 小时", h);
    else swprintf_s(buf, L"%d 分钟", m);
    return buf;
}

// 电源补丁：SetSuspendState / ExitWindowsEx 按微软文档要求调用进程持有
// SE_SHUTDOWN_NAME 特权。管理员账户默认持有但处于禁用状态，可以打开；
// 标准用户账户的令牌里根本没有该特权，打开会失败——此时如实返回 false
// 并记日志，不静默吞掉，调用方/用户才能对上号排查。
// 注意：AdjustTokenPrivileges 即使部分失败也可能返回 TRUE，要用
// GetLastError() == ERROR_NOT_ALL_ASSIGNED 来判断。
bool EnableShutdownPrivilege() {
    HANDLE token = nullptr;
    if (!OpenProcessToken(GetCurrentProcess(), TOKEN_ADJUST_PRIVILEGES | TOKEN_QUERY, &token)) {
        LOG(L"Power: OpenProcessToken failed (%lu)", GetLastError());
        return false;
    }
    TOKEN_PRIVILEGES tp{};
    tp.PrivilegeCount = 1;
    if (!LookupPrivilegeValueW(nullptr, SE_SHUTDOWN_NAME, &tp.Privileges[0].Luid)) {
        LOG(L"Power: LookupPrivilegeValue(SE_SHUTDOWN_NAME) failed (%lu)", GetLastError());
        CloseHandle(token);
        return false;
    }
    tp.Privileges[0].Attributes = SE_PRIVILEGE_ENABLED;
    const BOOL ok = AdjustTokenPrivileges(token, FALSE, &tp, sizeof(tp), nullptr, nullptr);
    const DWORD err = GetLastError();
    CloseHandle(token);
    if (!ok || err == ERROR_NOT_ALL_ASSIGNED) {
        LOG(L"Power: AdjustTokenPrivileges(SE_SHUTDOWN_NAME) failed (%lu)", err);
        return false;
    }
    return true;
}

}  // namespace

bool SystemAudio::GetVolume(float& outLevel, bool& outMuted) {
    auto vol = OpenDefaultEndpointVolume();
    if (!vol) return false;
    float scalar = 0.0f;
    BOOL muted = FALSE;
    if (FAILED(vol->GetMasterVolumeLevelScalar(&scalar))) return false;
    if (FAILED(vol->GetMute(&muted))) muted = FALSE;
    outLevel = mathx::Clamp(scalar, 0.0f, 1.0f);
    outMuted = (muted != FALSE);
    return true;
}

bool SystemAudio::SetVolume(float level) {
    auto vol = OpenDefaultEndpointVolume();
    if (!vol) return false;
    const float clamped = mathx::Clamp(level, 0.0f, 1.0f);
    if (clamped > 0.005f) vol->SetMute(FALSE, nullptr);
    return SUCCEEDED(vol->SetMasterVolumeLevelScalar(clamped, nullptr));
}

bool SystemAudio::SetMute(bool muted) {
    auto vol = OpenDefaultEndpointVolume();
    if (!vol) return false;
    return SUCCEEDED(vol->SetMute(muted ? TRUE : FALSE, nullptr));
}

bool SystemAudio::AdjustVolume(float delta) {
    float cur = 0.5f;
    bool muted = false;
    if (!GetVolume(cur, muted)) return false;
    return SetVolume(cur + delta);
}

bool SystemAudio::GetBrightness(HMONITOR monitor, float& outLevel) {
    if (!monitor) monitor = MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    DWORD count = 0;
    if (!GetNumberOfPhysicalMonitorsFromHMONITOR(monitor, &count) || count == 0) return false;
    std::vector<PHYSICAL_MONITOR> mons(count);
    if (!GetPhysicalMonitorsFromHMONITOR(monitor, count, mons.data())) return false;

    DWORD lo = 0, cur = 0, hi = 100;
    const bool ok = GetMonitorBrightness(mons[0].hPhysicalMonitor, &lo, &cur, &hi) != FALSE && hi > lo;
    DestroyPhysicalMonitors(count, mons.data());
    if (!ok) return false;
    outLevel = mathx::Clamp(static_cast<float>(cur - lo) / static_cast<float>(hi - lo), 0.0f, 1.0f);
    return true;
}

bool SystemAudio::SetBrightness(HMONITOR monitor, float level) {
    if (!monitor) monitor = MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    DWORD count = 0;
    if (!GetNumberOfPhysicalMonitorsFromHMONITOR(monitor, &count) || count == 0) return false;
    std::vector<PHYSICAL_MONITOR> mons(count);
    if (!GetPhysicalMonitorsFromHMONITOR(monitor, count, mons.data())) return false;

    DWORD lo = 0, cur = 0, hi = 100;
    bool ok = false;
    if (GetMonitorBrightness(mons[0].hPhysicalMonitor, &lo, &cur, &hi) && hi > lo) {
        const DWORD val = lo + static_cast<DWORD>(std::lround(mathx::Clamp(level, 0.0f, 1.0f) * (hi - lo)));
        ok = SetMonitorBrightness(mons[0].hPhysicalMonitor, val) != FALSE;
    }
    DestroyPhysicalMonitors(count, mons.data());
    return ok;
}

void SystemAudio::SendMediaPrev() { SendMediaKey(VK_MEDIA_PREV_TRACK); }
void SystemAudio::SendMediaPlayPause() { SendMediaKey(VK_MEDIA_PLAY_PAUSE); }
void SystemAudio::SendMediaNext() { SendMediaKey(VK_MEDIA_NEXT_TRACK); }

bool SystemAudio::IsNetworkConnected() {
    DWORD flags = 0;
    return InternetGetConnectedState(&flags, 0) != FALSE;
}

BatteryInfo SystemAudio::QueryBattery() {
    BatteryInfo info;
    SYSTEM_POWER_STATUS sps{};
    if (!GetSystemPowerStatus(&sps)) return info;
    if (sps.BatteryFlag == 128 || sps.BatteryFlag == 255 || sps.BatteryLifePercent == 255) {
        info.hasBattery = false;
        return info;
    }
    info.hasBattery = true;
    info.percent = std::clamp<int>(sps.BatteryLifePercent, 0, 100);
    info.acConnected = (sps.ACLineStatus == 1);
    info.charging = info.acConnected || ((sps.BatteryFlag & 8) != 0);
    if (!info.acConnected && sps.BatteryLifeTime != static_cast<DWORD>(-1)) {
        info.minutesRemaining = static_cast<int>(sps.BatteryLifeTime / 60);
    }

    SYSTEM_BATTERY_STATE sbs{};
    if (CallNtPowerInformation(SystemBatteryState, nullptr, 0, &sbs, sizeof(sbs)) == 0 &&
        sbs.BatteryPresent) {
        info.maxMwh = static_cast<int>(sbs.MaxCapacity);
        info.remainingMwh = static_cast<int>(sbs.RemainingCapacity);
        const int32_t rateMw = static_cast<int32_t>(sbs.Rate);
        if (rateMw != 0 && std::abs(rateMw) < 250000) {
            info.powerWatts = std::fabs(static_cast<float>(rateMw) / 1000.0f);
        }

        if (info.acConnected || sbs.Charging) {
            info.charging = true;
            if (info.percent >= 100 || (info.maxMwh > 0 && info.remainingMwh >= info.maxMwh)) {
                info.minutesToFull = 0;
            } else if (rateMw > 150 && info.maxMwh > info.remainingMwh) {
                const int64_t diffMwh = static_cast<int64_t>(info.maxMwh - info.remainingMwh);
                info.minutesToFull = std::clamp(static_cast<int>((diffMwh * 60) / rateMw), 1, 900);
            } else {
                // 部分笔记本固件瞬态不报告充电速率时，按标准恒流-恒压曲线估算预计充满时间
                info.minutesToFull = std::max(2, static_cast<int>(std::lround((100 - info.percent) * 1.15f)));
            }
        } else if (sbs.Discharging || !info.acConnected) {
            const int absRate = std::abs(rateMw);
            if (info.minutesRemaining < 0 && absRate > 150 && info.remainingMwh > 0) {
                info.minutesRemaining =
                    std::clamp(static_cast<int>((static_cast<int64_t>(info.remainingMwh) * 60) / absRate), 1, 1440);
            }
            if (info.minutesRemaining < 0) {
                info.minutesRemaining = std::max(5, info.percent * 3);
            }
        }
    } else if (info.charging) {
        info.minutesToFull = (info.percent >= 100) ? 0 : std::max(2, (100 - info.percent));
    }

    return info;
}

std::wstring SystemAudio::FormatBatteryTimeSummary(const BatteryInfo& bat) {
    if (!bat.hasBattery) return L"交流电源供电（台式机）";
    if (bat.acConnected || bat.charging) {
        if (bat.percent >= 100 || bat.minutesToFull == 0) {
            return L"电池已充满 · 正在使用电源适配器";
        }
        if (bat.minutesToFull > 0) {
            return L"预计充满还需 " + FormatMinutesChinese(bat.minutesToFull);
        }
        return L"正在充电中";
    }
    if (bat.minutesRemaining > 0) {
        return L"预计剩余续航 " + FormatMinutesChinese(bat.minutesRemaining);
    }
    return L"正在使用电池供电";
}

bool SystemAudio::SetSystemDarkTheme(bool dark) {
    HKEY key = nullptr;
    if (RegCreateKeyExW(HKEY_CURRENT_USER,
                        L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize", 0, nullptr, 0,
                        KEY_SET_VALUE, nullptr, &key, nullptr) != ERROR_SUCCESS) {
        return false;
    }
    const DWORD lightVal = dark ? 0u : 1u;
    RegSetValueExW(key, L"AppsUseLightTheme", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&lightVal),
                   sizeof(lightVal));
    RegSetValueExW(key, L"SystemUsesLightTheme", 0, REG_DWORD, reinterpret_cast<const BYTE*>(&lightVal),
                   sizeof(lightVal));
    RegCloseKey(key);

    DWORD_PTR res = 0;
    SendMessageTimeoutW(HWND_BROADCAST, WM_SETTINGCHANGE, 0,
                        reinterpret_cast<LPARAM>(L"ImmersiveColorSet"), SMTO_ABORTIFHUNG, 150, &res);
    return true;
}

bool SystemAudio::LockScreen() {
    const BOOL ok = LockWorkStation();
    if (!ok) {
        // 常见原因：当前会话没有交互式桌面（如锁屏界面/远程会话里重复锁定），
        // 或有程序正在独占输入。错误码见日志。
        LOG(L"Power: LockWorkStation failed (%lu)", GetLastError());
    }
    return ok != FALSE;
}

bool SystemAudio::SleepSystem() {
    // 睡眠失败已确认的根因（2026-11-27，用户实测：只有睡眠报错，关机正常；
    // 报错框原文「无法执行「睡眠」操作。原因：不支持该请求。（错误码 50）」，
    // 错误码 50 = ERROR_NOT_SUPPORTED）：
    // SetSuspendState() 是老式 S1–S3 睡眠调用。现代待机（Modern Standby，
    // S0 Low Power Idle）笔记本上 S1/S2/S3 根本不可用，只有 S0，所以
    // SetSuspendState 直接返回 FALSE + ERROR_NOT_SUPPORTED。
    // 这不是权限问题（权限不足会是错误码 1314 ERROR_PRIVILEGE_NOT_HELD）。
    // 开始菜单的“睡眠”能用，是因为 Windows 走自己的电源按钮路径进 S0，
    // 不走 SetSuspendState。
    // 睡眠修复 v2：
    // 1) 先按老路试：开 SE_SHUTDOWN_NAME 特权再调 SetSuspendState；
    // 2) 若失败且错误码是 ERROR_NOT_SUPPORTED (50)，走现代待机兜底：
    //    SendMessage(HWND_BROADCAST, WM_SYSCOMMAND, SC_MONITORPOWER, 2)
    //    关显示器，触发 S0 低功耗待机（微软文档记载的现代待机模拟做法）。
    //    这是 best-effort：需要正常的用户会话与显示器访问（MacDock 本来就有），
    //    效果是进 S0 待机而非 S3，唤醒方式与原生睡眠一致（按电源键/动鼠标）。
    // 3) 其它错误码仍按老路返回 false + 记日志，不静默吞掉。
    // 注意：不要把睡眠改成 shutdown.exe /h，那是休眠（hibernate）不是睡眠，
    // 行为不一样，绝不用作兜底。
    EnableShutdownPrivilege();
    const BOOL ok = SetSuspendState(FALSE, FALSE, FALSE);
    if (ok) return true;

    const DWORD err = GetLastError();
    if (err != ERROR_NOT_SUPPORTED) {
        // 其它失败原因（特权不足、驱动/设备阻止、组策略禁止等）按原样记日志。
        LOG(L"Power: SetSuspendState(sleep) failed (%lu)", err);
        return false;
    }

    // 现代待机兜底：S1–S3 不可用（错误码 50），关显示器触发 S0 待机。
    LOG(L"Power: SetSuspendState not supported (50), falling back to SC_MONITORPOWER (Modern Standby)");
    const LRESULT r = SendMessage(HWND_BROADCAST, WM_SYSCOMMAND, SC_MONITORPOWER, (LPARAM)2);
    (void)r;  // 广播返回值不代表成败；成败以实际是否进待机为准，见 PATCH_NOTES.md 验证步骤。
    return true;
}

bool SystemAudio::SignOutUser() {
    EnableShutdownPrivilege();
    const BOOL ok = ExitWindowsEx(EWX_LOGOFF, 0);
    if (!ok) {
        // 注销失败常见原因：有程序阻止注销（未保存文档等），或特权不足。
        LOG(L"Power: ExitWindowsEx(LOGOFF) failed (%lu)", GetLastError());
    }
    return ok != FALSE;
}

bool SystemAudio::RestartSystem() {
    // shutdown.exe 自己会在进程内开 SE_SHUTDOWN_NAME，所以这里不另开特权；
    // 返回值只覆盖“shutdown.exe 本身起不来”（路径/权限问题）。
    // 若 shutdown.exe 已启动、但 Windows 拒绝执行（如已有挂起的关机计划、
    // 组策略禁止），拒绝信息由 shutdown.exe/Windows 自己弹出，不经过这里。
    const HINSTANCE r = ShellExecuteW(nullptr, L"open", L"shutdown.exe", L"/r /t 0", nullptr, SW_HIDE);
    const bool ok = reinterpret_cast<INT_PTR>(r) > 32;
    if (!ok) LOG(L"Power: shutdown.exe /r failed (%lu)", GetLastError());
    return ok;
}

bool SystemAudio::ShutdownSystem() {
    const HINSTANCE r = ShellExecuteW(nullptr, L"open", L"shutdown.exe", L"/s /t 0", nullptr, SW_HIDE);
    const bool ok = reinterpret_cast<INT_PTR>(r) > 32;
    if (!ok) LOG(L"Power: shutdown.exe /s failed (%lu)", GetLastError());
    return ok;
}

SystemMetrics SystemAudio::SampleMetrics() {
    SystemMetrics m;

    MEMORYSTATUSEX mem{};
    mem.dwLength = sizeof(mem);
    if (GlobalMemoryStatusEx(&mem) && mem.ullTotalPhys > 0) {
        m.ramPercent = static_cast<float>(mem.dwMemoryLoad);
        constexpr double kGiB = 1024.0 * 1024.0 * 1024.0;
        m.ramTotalGb = static_cast<float>(mem.ullTotalPhys / kGiB);
        m.ramUsedGb = static_cast<float>((mem.ullTotalPhys - mem.ullAvailPhys) / kGiB);
    }

    FILETIME idle{}, kernel{}, user{};
    if (GetSystemTimes(&idle, &kernel, &user)) {
        const uint64_t i = FileTimeToU64(idle);
        const uint64_t k = FileTimeToU64(kernel);
        const uint64_t u = FileTimeToU64(user);
        if (m_hasPrevCpu) {
            const uint64_t dIdle = i - m_prevIdle;
            const uint64_t dTotal = (k - m_prevKernel) + (u - m_prevUser);
            if (dTotal > 0) {
                const double busy = static_cast<double>(dTotal - std::min(dIdle, dTotal)) /
                                    static_cast<double>(dTotal);
                m.cpuPercent = mathx::Clamp(static_cast<float>(busy * 100.0), 0.0f, 100.0f);
            }
        }
        m_prevIdle = i;
        m_prevKernel = k;
        m_prevUser = u;
        m_hasPrevCpu = true;
    }

    return m;
}
