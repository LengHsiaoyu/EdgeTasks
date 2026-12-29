#pragma once
#include <windows.h>
#include <shellapi.h>
#include <string>
#include "../domain/et_model.hpp"

namespace et {

// ---- 编码转换 ----
std::wstring u8to16(const std::string& s);
std::string u16to8(const std::wstring& s);
bool copyText(HWND owner,const std::wstring& text);

// ---- 时钟与 ID ----
struct WinClock : IClock { int64_t nowMs() const override; };
struct WinUuid : IdGenerator { std::string newId() override; };

// ---- 数据目录 (规格 4.1 / 2.3) ----
// 解析命令行 --data-dir; 未提供时用 %LOCALAPPDATA%\EdgeTasks (自动创建)。
// 显式目录无效 -> ok=false, 不回退。
struct DataRoot {
    bool ok = false;
    std::wstring pathW;
    std::string pathU8;
    bool fromArg = false;
    std::string error;
};
DataRoot resolveDataRoot(const std::wstring& cmdLine);

// ---- 单实例 (规格 6.1) ----
class SingleInstance {
public:
    ~SingleInstance();
    // 返回 false 表示已有实例 (已向其发送唤回), 本进程应退出。
    bool acquire(const std::wstring& dataDirW);
    void release();
    bool isSecond = false;
private:
    HANDLE mutex_ = nullptr;
    HANDLE lockFile_ = INVALID_HANDLE_VALUE;
    HWND ipcWnd_ = nullptr;
    std::wstring tag_;
};
// IPC 消息: 第二实例请求唤回
inline constexpr UINT WM_APP_REOPEN = WM_APP + 16;

// ---- DPI / 工作区 (规格 6.2) ----
inline int dip2px(int dip, int dpi) { return MulDiv(dip, dpi, 96); }
inline int px2dip(int px, int dpi) { return MulDiv(px, 96, dpi); }
// 目标显示器工作区: 包含 pt 的显示器, 否则主显示器
RECT workAreaFor(HWND forWnd);
int dpiFor(HWND forWnd);

// ---- 托盘 ----
class Tray {
public:
    bool registerIcon(HWND owner, HICON icon, const wchar_t* tip);
    void unregister();
    void setTip(const wchar_t* tip);
    bool available() const { return ok_; }
    static constexpr UINT kMsg = WM_APP + 17;
private:
    bool ok_ = false;
    NOTIFYICONDATAW nid_{};
};

// 本地时区: 无时间日期 -> 00:00; 夏令时不存在 -> 错误。
bool localDateTimeToUtcMs(const SYSTEMTIME& st, bool hasTime, int64_t& outMs, std::string& errUtf8);
bool utcMsToLocalSystemTime(int64_t ms, SYSTEMTIME& out);

}  // namespace et
