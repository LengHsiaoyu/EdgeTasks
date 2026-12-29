#pragma once
#include <windows.h>
#include <chrono>
#include <condition_variable>
#include <deque>
#include <functional>
#include <mutex>
#include <string>
#include <thread>
#include "et_services.hpp"

namespace et {

// 调试日志: 环境变量 ET_DEBUG_LOG=完整路径 时启用
void dbLog(const char* fmt, ...);

// UI 通知消息: wParam=0 表示有结果可 drain
inline constexpr UINT WM_APP_DB = WM_APP + 21;

// 命令在 worker 线程执行; Store& 由 worker 提供, revision 是提交前的已提交修订号。
struct CmdOutcome {
    Result<DbSnapshot> snap;
    std::string note;            // 附带数据: 新任务ID / 确认影响数 / 错误码等
    std::optional<CompletionUndo> undo;  // 仅实际改变完成态并提交后产生
    bool invalidateUndo = false;        // 成功恢复时，所有在途撤销失效
    CmdOutcome(Result<DbSnapshot> s) : snap(std::move(s)) {}
    CmdOutcome(Result<DbSnapshot> s, std::string n) : snap(std::move(s)), note(std::move(n)) {}
};
using DbCmd = std::function<CmdOutcome(Store&, int64_t revision)>;

struct DbDone {
    uint64_t reqId = 0;
    CmdOutcome out;
    int64_t revision = 0;        // 提交后的修订号 (失败时 = 提交前)
    DbDone() : out(Result<DbSnapshot>{Error{ErrKind::Io, "db.empty", {}, {}}}) {}
};

// 串行数据库工作线程 (规格 §5)。
// 规则: Store 仅在 worker 线程访问; 例外 = start 之前与 stop 之后由原线程同步使用。
class DbWorker {
public:
    using TickSource = ULONGLONG (*)();
    explicit DbWorker(TickSource ticks = []() { return GetTickCount64(); }) : ticks_(ticks) {}
    ~DbWorker() { stop(); }
    DbWorker(const DbWorker&) = delete;

    bool start(Store* store, IdGenerator* ids, HWND notifyWnd, const IClock* cleanupClock = nullptr,
               std::chrono::milliseconds cleanupInterval = std::chrono::hours(1));
    // 排空队列 -> join -> 之后调用方可安全直接使用 *store。
    void stop();

    uint64_t post(DbCmd fn);
    uint64_t postToggle(std::string id, bool target, const IClock& clock,
                        std::optional<int64_t> confirmedRevision = std::nullopt);
    uint64_t postUndo(const IClock& clock);
    uint64_t postRestore(std::string id, const IClock& clock);
    bool drainOne(DbDone& out);                    // UI 线程
    // UI 线程: 阻塞等待指定请求完成 (用于模态表单保存; 消息泵由调用方循环处理时改用 pump)
    bool wait(uint64_t reqId, DWORD ms, DbDone& out);
    bool idle();
    int64_t revision() const;

private:
    void threadMain();

    Store* store_ = nullptr;
    IdGenerator* ids_ = nullptr;
    HWND notify_ = nullptr;
    const IClock* cleanupClock_ = nullptr;
    std::chrono::milliseconds cleanupInterval_{};
    std::thread th_;
    bool quit_ = false;

    mutable std::mutex mx_;
    std::condition_variable cv_;
    std::deque<std::pair<uint64_t, DbCmd>> queue_;
    std::deque<DbDone> done_;
    uint64_t nextId_ = 0;
    uint64_t running_ = 0;   // queued + executing
    int64_t revision_ = 0;
    // 只在 worker 线程读写，按数据库提交顺序更新，不依赖 UI 回包时机。
    std::optional<CompletionUndo> undo_;
    ULONGLONG undoDeadline_ = 0;
    TickSource ticks_;
};

}  // namespace et
