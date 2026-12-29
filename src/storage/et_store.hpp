#pragma once
#include "../domain/et_model.hpp"
#include "../domain/et_error.hpp"
#include "et_sqlite.hpp"
#include <functional>
#include <memory>
#include <string>

namespace et {

// 打开结果的模式 (规格 9.2 启动顺序)
enum class OpenMode { CreatedFresh, OpenedExisting };

// 数据库仓储 + 写入协议。单实例、UI 线程使用 (首轮偏差见 HANDOFF)。
class Store {
public:
    Store() = default;

    // dataDirUtf8 必须已存在且可写。失败时 error 带原因, 绝不回落到其他目录。
    Result<OpenMode> open(const std::string& dataDirUtf8, IdGenerator& ids, FaultInjector* fi = nullptr);
    void close();
    bool isOpen() const { return db_.isOpen(); }
    const std::string& path() const { return dbPath_; }

    // 全量读入内存快照。
    Result<DbSnapshot> loadSnapshot();

    // 写入协议 (规格 4.3): 校验 → BEGIN IMMEDIATE → 写入 → 域复核 → COMMIT。
    // body 返回 Result<void>; 复核在提交前对当前事务内重读的数据执行。
    Result<DbSnapshot> runWrite(const std::function<Result<void>(Store& s)>& body);

    // 供 body 使用的原语 ------------------------------------------------
    bool exec(const char* sql, std::string& err);
    Stmt prepare(const char* sql);
    int64_t nextWriteSeq() { return ++writeSeq_; }
    FaultInjector* fault() const { return fi_; }

    // 便捷: upsert 偏好
    Result<void> setPref(const std::string& key, const std::string& value);
    // 在写事务内保存已提交状态，先核验快照，再进行不可逆操作。
    Result<void> backupBeforeCleanup();

    // 最近一次成功读入或提交的快照，不包含事务内未提交状态。
    const DbSnapshot& cached() const { return cache_; }
    void invalidateCache() { cacheValid_ = false; }

private:
    Result<DbSnapshot> readSnapshot();
    bool identifyExisting(std::string& err);   // 只读识别 (9.2 第2步)
    Result<void> createCurrent(std::string& err);
    Result<void> migrateV1();
    Result<void> protectionBackup(const char* reason, int version);

    Db db_;
    std::string dbPath_;
    IdGenerator* ids_ = nullptr;
    FaultInjector* fi_ = nullptr;
    int64_t writeSeq_ = 0;
    DbSnapshot cache_;
    bool cacheValid_ = false;
};

// 域层写入命令的公共校验辅助 (Store 与 services 共用)
Result<void> checkNameUnique(const DbSnapshot& snap, std::string_view name, std::string_view selfId);
Result<void> checkPositionUniqueInCollections(const DbSnapshot& snap);

}  // namespace et
