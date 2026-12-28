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

bool DbWorker::start(Store* store, IdGenerator* ids, HWND notifyWnd) {
    store_ = store; ids_ = ids; notify_ = notifyWnd;
    th_ = std::thread(&DbWorker::threadMain, this);
    return th_.joinable();
}

void DbWorker::threadMain() {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    for (;;) {
        std::pair<uint64_t, DbCmd> item;
        {
            std::unique_lock<std::mutex> lk(mx_);
            cv_.wait(lk, [&] { return quit_ || !queue_.empty(); });
            if (queue_.empty()) { if (quit_) break; continue; }
            item = std::move(queue_.front());
            queue_.pop_front();
            // running_ 已在 post() 递增, 此处不再重复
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
            d.out = item.second(*store_, revBefore);
        } catch (...) {
            d.out = CmdOutcome(Result<DbSnapshot>{
                Error{ErrKind::Corrupt, "cmd.exception", "内部异常，写入已中止", {}}});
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
        PostMessageW(notify_, WM_APP_DB, 0, 0);
    }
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
