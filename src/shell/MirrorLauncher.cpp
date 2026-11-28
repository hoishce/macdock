#include "pch.h"

#include <cwchar>

#include "core/Log.h"
#include "shell/MirrorLauncher.h"

namespace {

// 只在 UI 线程（Dock 右键菜单点击 / 退出清理）里调用，不跨线程，不加锁。
struct MirrorProcess {
    PROCESS_INFORMATION pi{};
    bool running = false;
};

MirrorProcess g_android{};
MirrorProcess g_iphone{};

bool FileExists(const std::wstring& path) {
    if (path.empty()) return false;
    const DWORD attr = GetFileAttributesW(path.c_str());
    return attr != INVALID_FILE_ATTRIBUTES && (attr & FILE_ATTRIBUTE_DIRECTORY) == 0;
}

std::wstring ExeDirectory() {
    wchar_t buf[MAX_PATH]{};
    const DWORD n = GetModuleFileNameW(nullptr, buf, MAX_PATH);
    if (n == 0 || n >= MAX_PATH) return L"";
    std::wstring dir(buf, n);
    const size_t pos = dir.find_last_of(L"\\/");
    return (pos == std::wstring::npos) ? L"" : dir.substr(0, pos);
}

// 查找顺序：config 配的完整路径 → MacDock.exe 旁 engines\<sub>\<exe> → 系统 PATH。
// 三处都没有返回空串，调用方不得伪装启动成功。
std::wstring ResolveEnginePath(const std::wstring& configured, const std::wstring& subDir,
                               const std::wstring& fileName) {
    if (!configured.empty() && FileExists(configured)) return configured;
    const std::wstring dir = ExeDirectory();
    if (!dir.empty()) {
        const std::wstring bundled = dir + L"\\engines\\" + subDir + L"\\" + fileName;
        if (FileExists(bundled)) return bundled;
    }
    wchar_t found[MAX_PATH]{};
    if (SearchPathW(nullptr, fileName.c_str(), L".exe", MAX_PATH, found, nullptr) > 0) {
        return found;
    }
    return L"";
}

bool IsRunning(MirrorProcess& proc) {
    if (!proc.running || !proc.pi.hProcess) return false;
    DWORD code = 0;
    if (!GetExitCodeProcess(proc.pi.hProcess, &code)) return false;
    if (code != STILL_ACTIVE) {
        CloseHandle(proc.pi.hProcess);
        CloseHandle(proc.pi.hThread);
        proc.pi = {};
        proc.running = false;
        return false;
    }
    return true;
}

bool LaunchProcess(const std::wstring& exe, const std::wstring& args, MirrorProcess& proc) {
    if (IsRunning(proc)) return true;  // 已在跑：不再重复拉起第二个。
    std::wstring cmd = L"\"" + exe + L"\" " + args;
    STARTUPINFOW si{};
    si.cb = sizeof(si);
    PROCESS_INFORMATION pi{};
    // 子进程独立窗口、不继承 MacDock 的控制台；失败时由调用方记日志。
    if (!CreateProcessW(exe.c_str(), cmd.data(), nullptr, nullptr, FALSE,
                        CREATE_NEW_PROCESS_GROUP, nullptr, nullptr, &si, &pi)) {
        LOG(L"MirrorLauncher: CreateProcess failed (%lu) %s", GetLastError(), exe.c_str());
        return false;
    }
    proc.pi = pi;
    proc.running = true;
    return true;
}

void StopProcess(MirrorProcess& proc) {
    if (!proc.running || !proc.pi.hProcess) return;
    DWORD code = 0;
    if (GetExitCodeProcess(proc.pi.hProcess, &code) && code == STILL_ACTIVE) {
        TerminateProcess(proc.pi.hProcess, 0);
    }
    CloseHandle(proc.pi.hProcess);
    CloseHandle(proc.pi.hThread);
    proc.pi = {};
    proc.running = false;
}

}  // namespace

namespace MirrorLauncher {

bool LaunchAndroidMirror(const DockConfig& cfg) {
    const std::wstring exe = ResolveEnginePath(cfg.androidMirrorExePath, L"scrcpy", L"scrcpy.exe");
    if (exe.empty()) {
        // 引擎没装：不要弹假窗口、不要写“已启动”。用户按 BUILD.md 装好引擎再点即可。
        LOG(L"MirrorLauncher: scrcpy.exe not found (config / engines\\scrcpy / PATH)");
        return false;
    }
    // USB 默认；配了 androidMirrorTcpIp（如 192.168.1.50:5555）则走 Wi-Fi。
    // Android 11+ 的 Wi-Fi 调试需先在手机上做无线调试配对（见 BUILD.md），
    // scrcpy --tcpip 本身不做配对，配对失败时 scrcpy 自己会报错退出。
    std::wstring args = L"--max-size 1920";
    if (!cfg.androidMirrorTcpIp.empty()) {
        args += L" --tcpip=" + cfg.androidMirrorTcpIp;
    }
    if (!LaunchProcess(exe, args, g_android)) return false;
    LOG(L"MirrorLauncher: scrcpy started (%s)", args.c_str());
    return true;
}

bool LaunchIPhoneMirror(const DockConfig& cfg) {
    const std::wstring exe = ResolveEnginePath(cfg.iPhoneMirrorExePath, L"uxplay", L"uxplay.exe");
    if (exe.empty()) {
        LOG(L"MirrorLauncher: uxplay.exe not found (config / engines\\uxplay / PATH)");
        return false;
    }
    // Wi-Fi AirPlay 接收器：iPhone 与电脑须在同一 Wi-Fi，防火墙放行 uxplay.exe，
    // 且 Wi-Fi 须为“专用”网络；随后在 iPhone 控制中心 → 屏幕镜像里选服务器名。
    // USB 直连 AirPlay：UxPlay 不支持，MacDock 也不另写一套——这是明确未实现项，
    // 不是“点了没反应”的 bug（见 PATCH_NOTES.md）。
    std::wstring name = cfg.iPhoneMirrorServerName.empty() ? L"MacDock" : cfg.iPhoneMirrorServerName;
    const std::wstring args = L"-n \"" + name + L"\"";
    if (!LaunchProcess(exe, args, g_iphone)) return false;
    LOG(L"MirrorLauncher: uxplay started as AirPlay receiver \"%s\"", name.c_str());
    return true;
}

void StopMirrors() {
    StopProcess(g_android);
    StopProcess(g_iphone);
}

bool IsMirrorRunning() { return IsAndroidMirrorRunning() || IsIPhoneMirrorRunning(); }
bool IsAndroidMirrorRunning() { return IsRunning(g_android); }
bool IsIPhoneMirrorRunning() { return IsRunning(g_iphone); }

}  // namespace MirrorLauncher
