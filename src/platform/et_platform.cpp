#include "et_platform.hpp"
#include <shellscalingapi.h>
#include <shlobj.h>
#include <objbase.h>
#include <algorithm>
#include <cwchar>

#pragma comment(lib, "shell32.lib")
#pragma comment(lib, "ole32.lib")

namespace et {

std::wstring u8to16(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), (int)s.size(), nullptr, 0);
    if (n <= 0) return {};
    std::wstring w((size_t)n, L'\0');
    if (!MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, s.data(), (int)s.size(), w.data(), n))
        return {};
    return w;
}

std::string u16to8(const std::wstring& s) {
    if (s.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, s.data(), (int)s.size(),
                                nullptr, 0, nullptr, nullptr);
    if (n <= 0) return {};
    std::string v((size_t)n, '\0');
    if (!WideCharToMultiByte(CP_UTF8, WC_ERR_INVALID_CHARS, s.data(), (int)s.size(),
                             v.data(), n, nullptr, nullptr))
        return {};
    return v;
}

bool copyText(HWND owner,const std::wstring& text) {
    auto clip=GlobalAlloc(GMEM_MOVEABLE,(text.size()+1)*sizeof(wchar_t));
    if (!clip) return false;
    auto* buffer=static_cast<wchar_t*>(GlobalLock(clip));
    if (!buffer) { GlobalFree(clip); return false; }
    std::copy_n(text.c_str(),text.size()+1,buffer);
    GlobalUnlock(clip);
    if (!OpenClipboard(owner)) { GlobalFree(clip); return false; }
    const bool success=EmptyClipboard() && SetClipboardData(CF_UNICODETEXT,clip);
    CloseClipboard();
    if (!success) GlobalFree(clip);
    return success;
}

int64_t WinClock::nowMs() const {
    FILETIME ft;
    GetSystemTimePreciseAsFileTime(&ft);
    ULARGE_INTEGER u;
    u.LowPart = ft.dwLowDateTime; u.HighPart = ft.dwHighDateTime;
    // 1601->1970 差 116444736000000000 *100ns
    return (int64_t)((u.QuadPart - 116444736000000000ULL) / 10000ULL);
}

std::string WinUuid::newId() {
    GUID g;
    if (FAILED(CoCreateGuid(&g))) return {};
    wchar_t buf[40];
    // 无大括号小写 36 字符串
    swprintf(buf, 40, L"%08lx-%04x-%04x-%02x%02x-%02x%02x%02x%02x%02x%02x",
             g.Data1, g.Data2, g.Data3,
             g.Data4[0], g.Data4[1], g.Data4[2], g.Data4[3],
             g.Data4[4], g.Data4[5], g.Data4[6], g.Data4[7]);
    return u16to8(buf);
}

// ---- 命令行解析: 支持 --data-dir "path" 与 --data-dir=path ----
static std::wstring unquoteToken(std::wstring tok) {
    if (tok.size() >= 2 && tok.front() == L'"' && tok.back() == L'"')
        return tok.substr(1, tok.size() - 2);
    return tok;
}

DataRoot resolveDataRoot(const std::wstring& cmdLine) {
    DataRoot r;
    // 简单分词 (引号感知)
    std::vector<std::wstring> toks;
    {
        std::wstring cur; bool inQ = false; bool any = false;
        for (size_t i = 0; i < cmdLine.size(); i++) {
            wchar_t c = cmdLine[i];
            if (c == L'"') { inQ = !inQ; any = true; continue; }
            if ((c == L' ' || c == L'\t') && !inQ) {
                if (any || !cur.empty()) { toks.push_back(cur); cur.clear(); any = false; }
                continue;
            }
            cur.push_back(c); any = true;
        }
        if (any || !cur.empty()) toks.push_back(cur);
    }
    std::wstring argDir;
    for (size_t i = 0; i < toks.size(); i++) {
        std::wstring t = toks[i];
        if (t == L"--data-dir" && i + 1 < toks.size()) { argDir = toks[i + 1]; break; }
        if (t.rfind(L"--data-dir=", 0) == 0) { argDir = t.substr(11); break; }
    }
    if (!argDir.empty()) {
        r.fromArg = true;
        std::wstring p = unquoteToken(argDir);
        // 去尾部分隔符
        while (p.size() > 2 && (p.back() == L'\\' || p.back() == L'/')) p.pop_back();
        DWORD attr = GetFileAttributesW(p.c_str());
        if (attr == INVALID_FILE_ATTRIBUTES || !(attr & FILE_ATTRIBUTE_DIRECTORY)) {
            r.error = u16to8(L"显式数据目录无效或不存在: " + p);
            r.pathW = p;
            r.pathU8 = u16to8(p);
            return r;   // ok=false, 不回退 (规格 2.3)
        }
        r.ok = true; r.pathW = p; r.pathU8 = u16to8(p);
        return r;
    }
    PWSTR local = nullptr;
    if (FAILED(SHGetKnownFolderPath(FOLDERID_LocalAppData, 0, nullptr, &local))) {
        r.error = "无法定位 %LOCALAPPDATA%"; return r;
    }
    std::wstring p = std::wstring(local) + L"\\EdgeTasks";
    CoTaskMemFree(local);
    if (!CreateDirectoryW(p.c_str(), nullptr) && GetLastError() != ERROR_ALREADY_EXISTS) {
        r.error = u16to8(L"无法创建数据目录: " + p); return r;
    }
    r.ok = true; r.pathW = p; r.pathU8 = u16to8(p);
    return r;
}

// ---- 单实例 ----
static std::wstring hashDir(const std::wstring& dir) {
    std::wstring d = dir;
    for (auto& c : d) c = towlower(c);
    uint64_t h = 1469598103934665603ULL;
    for (wchar_t c : d) { h ^= (uint64_t)c; h *= 1099511628211ULL; }
    wchar_t buf[32];
    swprintf(buf, 32, L"%016llx", (unsigned long long)h);
    return buf;
}

static LRESULT CALLBACK IpcProc(HWND h, UINT m, WPARAM w, LPARAM l) {
    return DefWindowProcW(h, m, w, l);
}

SingleInstance::~SingleInstance() { release(); }

bool SingleInstance::acquire(const std::wstring& dataDirW) {
    tag_ = hashDir(dataDirW);
    // 1. 同用户会话互斥体
    std::wstring mName = L"Local\\EdgeTasks-" + tag_;
    mutex_ = CreateMutexW(nullptr, TRUE, mName.c_str());
    DWORD le = GetLastError();
    if (!mutex_) return false;
    // 2. 数据目录独占锁文件 (跨会话)
    std::wstring lockPath = dataDirW + L"\\.instance.lock";
    lockFile_ = CreateFileW(lockPath.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr,
                            OPEN_ALWAYS, FILE_ATTRIBUTE_HIDDEN, nullptr);
    bool dirLocked = (lockFile_ != INVALID_HANDLE_VALUE);
    if (le == ERROR_ALREADY_EXISTS) {
        // 持锁者可能已死: 目录锁拿不到才算真冲突; 拿得到说明旧进程实际已退出
        if (dirLocked) {
            // 通知第一实例唤回
            std::wstring title = L"EdgeTasks-IPC-" + tag_;
            HWND first = FindWindowW(L"EdgeTasksIPCClass", title.c_str());
            if (first) { PostMessageW(first, WM_APP_REOPEN, 0, 0); isSecond = true; return false; }
            // 互斥体存在但窗口没了: 持有者正在启动或已损坏, 保守退出
            isSecond = true;
            return false;
        }
    }
    if (!dirLocked && le == ERROR_ALREADY_EXISTS) { isSecond = true; return false; }
    // 注册 IPC 隐藏窗口
    WNDCLASSW wc{};
    wc.lpfnWndProc = IpcProc; wc.hInstance = GetModuleHandleW(nullptr);
    wc.lpszClassName = L"EdgeTasksIPCClass";
    static bool reg = false;
    if (!reg) { RegisterClassW(&wc); reg = true; }
    std::wstring title = L"EdgeTasks-IPC-" + tag_;
    ipcWnd_ = CreateWindowExW(0, L"EdgeTasksIPCClass", title.c_str(), 0,
                              0, 0, 0, 0, HWND_MESSAGE, nullptr, wc.hInstance, nullptr);
    return true;
}

void SingleInstance::release() {
    if (ipcWnd_) { DestroyWindow(ipcWnd_); ipcWnd_ = nullptr; }
    if (lockFile_ != INVALID_HANDLE_VALUE) { CloseHandle(lockFile_); lockFile_ = INVALID_HANDLE_VALUE; }
    if (mutex_) { ReleaseMutex(mutex_); CloseHandle(mutex_); mutex_ = nullptr; }
}

// ---- DPI / 工作区 ----
int dpiFor(HWND forWnd) {
    if (forWnd) {
        UINT d = GetDpiForWindow(forWnd);
        if (d) return (int)d;
    }
    HDC dc = GetDC(nullptr);
    int dpi = GetDeviceCaps(dc, LOGPIXELSX);
    ReleaseDC(nullptr, dc);
    return dpi ? dpi : 96;
}

RECT workAreaFor(HWND forWnd) {
    MONITORINFO mi{}; mi.cbSize = sizeof(mi);
    HMONITOR hm = nullptr;
    if (forWnd) {
        POINT pt{0, 0};
        RECT rc;
        if (GetWindowRect(forWnd, &rc)) pt = { rc.left + 8, rc.top + 8 };
        hm = MonitorFromPoint(pt, MONITOR_DEFAULTTONEAREST);
    }
    if (!hm) hm = MonitorFromPoint(POINT{0, 0}, MONITOR_DEFAULTTOPRIMARY);
    if (GetMonitorInfoW(hm, &mi)) return mi.rcWork;
    RECT d{0, 0, 1280, 720};
    return d;
}

// ---- 托盘 ----
bool Tray::registerIcon(HWND owner, HICON icon, const wchar_t* tip) {
    ZeroMemory(&nid_, sizeof(nid_));
    nid_.cbSize = sizeof(nid_);
    nid_.hWnd = owner;
    nid_.uID = 1;
    nid_.uFlags = NIF_MESSAGE | NIF_ICON | NIF_TIP;
    nid_.uCallbackMessage = kMsg;
    nid_.hIcon = icon;
    wcscpy_s(nid_.szTip, tip);
    DWORD ver = (DWORD)LOBYTE(LOWORD(GetVersion()));
    nid_.uVersion = NOTIFYICON_VERSION_4;
    ok_ = Shell_NotifyIconW(NIM_ADD, &nid_);
    if (!ok_) nid_.uVersion = 0, ok_ = Shell_NotifyIconW(NIM_ADD, &nid_);
    return ok_;
}

void Tray::unregister() {
    if (ok_) { Shell_NotifyIconW(NIM_DELETE, &nid_); ok_ = false; }
}

void Tray::setTip(const wchar_t* tip) {
    if (!ok_) return;
    wcscpy_s(nid_.szTip, tip);
    nid_.uFlags = NIF_TIP;
    Shell_NotifyIconW(NIM_MODIFY, &nid_);
}

// ---- 时区换算 ----
bool localDateTimeToUtcMs(const SYSTEMTIME& stIn, bool hasTime, int64_t& outMs, std::string& errUtf8) {
    SYSTEMTIME st = stIn;
    // 旧默认 23:59；只填日期时现在取当天开始。
    if (!hasTime) { st.wHour = 0; st.wMinute = 0; st.wSecond = 0; st.wMilliseconds = 0; }
    SYSTEMTIME stUtc;
    if (!TzSpecificLocalTimeToSystemTime(nullptr, &st, &stUtc)) {
        errUtf8 = "该时间在本地时区中不存在（夏令时跳变），请重选";
        return false;
    }
    // 反向核对: 不存在的时刻会被平移映射, 往返后与原值不同
    SYSTEMTIME back;
    if (SystemTimeToTzSpecificLocalTime(nullptr, &stUtc, &back)) {
        if (back.wYear != st.wYear || back.wMonth != st.wMonth || back.wDay != st.wDay ||
            back.wHour != st.wHour || back.wMinute != st.wMinute) {
            errUtf8 = "该时间在本地时区中不存在（夏令时跳变），请重选";
            return false;
        }
    }
    FILETIME ft;
    if (!SystemTimeToFileTime(&stUtc, &ft)) { errUtf8 = "时间超出范围"; return false; }
    ULARGE_INTEGER u; u.LowPart = ft.dwLowDateTime; u.HighPart = ft.dwHighDateTime;
    if (u.QuadPart < 116444736000000000ULL) { errUtf8 = "时间早于 1970"; return false; }
    outMs = (int64_t)((u.QuadPart - 116444736000000000ULL) / 10000ULL);
    return true;
}

bool utcMsToLocalSystemTime(int64_t ms, SYSTEMTIME& out) {
    ULARGE_INTEGER u;
    u.QuadPart = (uint64_t)ms * 10000ULL + 116444736000000000ULL;
    FILETIME ft{(DWORD)u.LowPart, (DWORD)u.HighPart};
    SYSTEMTIME utc;
    if (!FileTimeToSystemTime(&ft, &utc)) return false;
    return SystemTimeToTzSpecificLocalTime(nullptr, &utc, &out) != 0;
}

}  // namespace et
