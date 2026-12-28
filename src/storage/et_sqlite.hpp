#pragma once
#include <cstdint>
#include <string>
#include <vector>
#include <optional>

struct sqlite3;
struct sqlite3_stmt;

namespace et {

// 故障注入钩子 (规格 4.1/5)
struct FaultInjector {
    virtual ~FaultInjector() = default;
    // runWrite 在 COMMIT 前询问; 返回 true 则模拟写入失败并回滚。
    virtual bool failBeforeCommit(int writeSeq) { (void)writeSeq; return false; }
};

// SQLite 连接 RAII。每个连接单独启用外键 (规格 4.2)。
class Db {
public:
    Db() = default;
    ~Db();
    Db(const Db&) = delete;
    Db& operator=(const Db&) = delete;
    Db(Db&& o) noexcept;
    Db& operator=(Db&& o) noexcept;

    // flags: SQLITE_OPEN_* 组合。失败返回 false 并填 err。
    bool open(const std::string& utf8Path, int flags, std::string& err);
    void close();
    bool isOpen() const { return db_ != nullptr; }
    sqlite3* raw() const { return db_; }

    // 简单执行(无绑定)。失败填 err 与 errCode。
    bool exec(const char* sql, std::string& err, int* errCode = nullptr);
    // 读取单列文本结果。
    std::optional<std::string> queryOneText(const char* sql);
    std::optional<int64_t> queryOneInt(const char* sql);

    static std::string lastErr(sqlite3* db);

private:
    sqlite3* db_ = nullptr;
};

// 预处理语句 RAII。
class Stmt {
public:
    Stmt() = default;
    ~Stmt();
    Stmt(const Stmt&) = delete;
    Stmt& operator=(const Stmt&) = delete;
    Stmt(Stmt&& o) noexcept;
    Stmt& operator=(Stmt&& o) noexcept;

    bool prepare(Db& db, const char* sqlUtf8);
    void finalize();
    bool bindText(int i, const std::string& v);
    bool bindInt64(int i, int64_t v);
    bool bindInt(int i, int v);
    bool bindNull(int i);
    // 返回 true=SQLITE_ROW, false=SQLITE_DONE 或错误
    bool step(std::string& err);
    // 无返回行的语句: 成功 = 一次 step 得到 SQLITE_DONE
    bool exec(std::string& err) { if (step(err)) { err = "unexpected row"; return false; } return err.empty(); }
    void reset();
    const char* colText(int i);      // NULL 返回空串
    std::optional<std::string> colTextOpt(int i);
    int64_t colInt64(int i);
    int colInt(int i);
    std::optional<int64_t> colInt64Opt(int i);
    std::optional<int> colIntOpt(int i);

private:
    sqlite3_stmt* st_ = nullptr;
};

}  // namespace et
