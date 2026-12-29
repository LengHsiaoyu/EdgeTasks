#include "et_worker.hpp"
#include <chrono>
#include <objbase.h>
#include <cstdarg>
#include <cstdio>
#include <cstdlib>

namespace et {

void dbLog(const char* fmt, ...) {
    static const char* path = getenv("ET_DEBUG_LOG");
    if (!path || !*path) return;
    FILE* f = fopen(path, "a");
    if (!f) return;
    SYSTEMTIME st; GetLocalTime(&st);
    fprintf(f, "%02d:%02d:%02d.%03d ", st.wHour, st.wMinute, st.wSecond, st.wMilliseconds);
    va_list ap; va_start(ap, fmt); vfprintf(f, fmt, ap); va_end(ap);
    fputc('\n', f); fclose(f);
}

bool DbWorker::start(Store* store, IdGenerator* ids, HWND notifyWnd, const IClock* cleanupClock,
                     std::chrono::milliseconds cleanupInterval) {
    store_ = store; ids_ = ids; notify_ = notifyWnd;
    cleanupClock_ = cleanupClock;
    cleanupInterval_ = cleanupInterval.count() > 0 ? cleanupInterval : std::chrono::hours(1);
    th_ = std::thread(&DbWorker::threadMain, this);
    return th_.joinable();
}

void DbWorker::threadMain() {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    using Timer = std::chrono::steady_clock;
    auto nextCleanup = Timer::now();
    for (;;) {
        std::pair<uint64_t, DbCmd> item;
        bool maintenance = false;
        {
            std::unique_lock<std::mutex> lk(mx_);
            const auto ready = [&] { return quit_ || !queue_.empty(); };
            if (cleanupClock_) cv_.wait_until(lk, nextCleanup, ready);
            else cv_.wait(lk, ready);
            if (quit_ && queue_.empty()) break;
            maintenance = cleanupClock_ && !quit_ && Timer::now() >= nextCleanup;
            if (maintenance) {
                item.first = ++nextId_;  // 0 被 UI 用作“没有等待中的请求”。
                ++running_;
            } else if (!queue_.empty()) {
                item = std::move(queue_.front());
                queue_.pop_front();
            } else continue;
        }
        DbDone d;
        d.reqId = item.first;
        dbLog("exec id=%llu begin", (unsigned long long)item.first);
        int64_t revBefore;
        {
            std::lock_guard<std::mutex> lk(mx_);
            revBefore = revision_;
        }
        try {
            if (maintenance) {
                auto cleaned = Services(*store_, *ids_, *cleanupClock_).cleanupTrash();
                if (cleaned.ok() && !cleaned->has_value()) {
                    nextCleanup = Timer::now() + cleanupInterval_;
                    { std::lock_guard<std::mutex> lk(mx_); --running_; }
                    cv_.notify_all();
                    continue;
                }
                if (cleaned.ok()) d.out = CmdOutcome(std::move(cleaned->value()));
                else d.out = CmdOutcome(cleaned.error());
            } else d.out = item.second(*store_, revBefore);
        } catch (...) {
            d.out = CmdOutcome(Result<DbSnapshot>{
                Error{ErrKind::Corrupt, "cmd.exception", "内部异常，写入已中止", {}}});
        }
        if (maintenance) nextCleanup = Timer::now() + cleanupInterval_;
        if (d.out.snap.ok()) {
            if (d.out.undo) {
                undo_ = std::move(d.out.undo);
                d.out.undo.reset();
                undoDeadline_ = ticks_() + 5000;
            } else if (d.out.invalidateUndo || (undo_ && !undo_->matches(*d.out.snap))) {
                undo_.reset();
            }
        }
        {
            std::lock_guard<std::mutex> lk(mx_);
            if (d.out.snap.ok()) revision_++;
            d.revision = revision_;
            done_.push_back(std::move(d));
            running_--;
        }
        cv_.notify_all();
        // 通知 UI 取结果; WM_APP 不合并, 空闲时重复消息无害 (drain 一次取空)
        if (notify_) PostMessageW(notify_, WM_APP_DB, 0, 0);
    }
    undo_.reset();  // 会话结束，撤销记录不跨启动保留。
    CoUninitialize();
}

uint64_t DbWorker::post(DbCmd fn) {
    uint64_t id;
    {
        std::lock_guard<std::mutex> lk(mx_);
        id = ++nextId_;
        queue_.emplace_back(id, std::move(fn));
        running_++;
    }
    dbLog("post id=%llu", (unsigned long long)id);
    cv_.notify_all();
    return id;
}

uint64_t DbWorker::postToggle(std::string id, bool target, const IClock& clock,
                              std::optional<int64_t> confirmedRevision) {
    return post([this, id = std::move(id), target, &clock, confirmedRevision](Store& st, int64_t revision) {
        // (void)exp; 旧重放忽略了版本；不能用旧影响数授权当前批量修改。
        if (confirmedRevision && *confirmedRevision != revision)
            return CmdOutcome(Error{ErrKind::Validation, "task.confirmChanged", "数据已变更，请重新勾选并确认", {}});
        Services svc(st, *ids_, clock);
        CompletionUndo record;
        int impact = 0;
        auto result = svc.setCompleted(id, target, confirmedRevision.has_value(), impact, &record);
        if (!result.ok() && result.error().code == kNeedConfirm) {
            Error error = result.error();
            error.field = id;
            return CmdOutcome(std::move(error), target ? "complete" : "reopen");
        }
        CmdOutcome out(std::move(result));
        if (!record.before.empty()) out.undo = std::move(record);
        return out;
    });
}

uint64_t DbWorker::postUndo(const IClock& clock) {
    auto pressedAt = ticks_();
    return post([this, &clock, pressedAt](Store& st, int64_t) {
        if (!undo_ || pressedAt >= undoDeadline_) {
            undo_.reset();
            return CmdOutcome(Error{ErrKind::Validation, "undo.empty", "没有可撤销的操作", {}});
        }
        Services svc(st, *ids_, clock);
        auto result = svc.undoToggle(*undo_);
        if (result.ok() || result.error().code == "undo.changed") undo_.reset();
        return CmdOutcome(std::move(result));
    });
}

uint64_t DbWorker::postRestore(std::string id, const IClock& clock) {
    return post([this, id = std::move(id), &clock](Store& st, int64_t) {
        Services svc(st, *ids_, clock);
        CmdOutcome out(svc.restoreTask(id));
        out.invalidateUndo = true;
        return out;
    });
}

bool DbWorker::drainOne(DbDone& out) {
    std::lock_guard<std::mutex> lk(mx_);
    if (done_.empty()) return false;
    out = std::move(done_.front());
    done_.pop_front();
    return true;
}

bool DbWorker::wait(uint64_t reqId, DWORD ms, DbDone& out) {
    // 从已完成队列中找 reqId; 期间消息由调用方消息泵处理, 这里只等队列。
    // 简化: 轮询 done_ (带条件变量超时), 找到即返回。
    auto deadline = std::chrono::steady_clock::now() + std::chrono::milliseconds(ms);
    std::unique_lock<std::mutex> lk(mx_);
    for (;;) {
        for (size_t i = 0; i < done_.size(); i++) {
            if (done_[i].reqId == reqId) { out = std::move(done_[i]); done_.erase(done_.begin() + i); return true; }
        }
        if (cv_.wait_until(lk, deadline) == std::cv_status::timeout) {
            // 最后再查一次
            for (size_t i = 0; i < done_.size(); i++)
                if (done_[i].reqId == reqId) { out = std::move(done_[i]); done_.erase(done_.begin() + i); return true; }
            return false;
        }
    }
}

bool DbWorker::idle() {
    std::lock_guard<std::mutex> lk(mx_);
    return running_ == 0 && queue_.empty();
}

int64_t DbWorker::revision() const {
    std::lock_guard<std::mutex> lk(mx_);
    return revision_;
}

void DbWorker::stop() {
    if (th_.joinable()) {
        {
            std::lock_guard<std::mutex> lk(mx_);
            quit_ = true;
        }
        cv_.notify_all();
        th_.join();
    }
}

}  // namespace et
