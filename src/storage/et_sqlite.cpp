#include "et_sqlite.hpp"
#include "sqlite3.h"

namespace et {

Db::~Db() { close(); }
Db::Db(Db&& o) noexcept : db_(o.db_) { o.db_ = nullptr; }
Db& Db::operator=(Db&& o) noexcept {
    if (this != &o) { close(); db_ = o.db_; o.db_ = nullptr; }
    return *this;
}

bool Db::open(const std::string& utf8Path, int flags, std::string& err) {
    close();
    int rc = sqlite3_open_v2(utf8Path.c_str(), &db_, flags, nullptr);
    if (rc != SQLITE_OK) {
        err = lastErr(db_);
        sqlite3_close(db_);
        db_ = nullptr;
        return false;
    }
    sqlite3_busy_timeout(db_, 5000);
    return true;
}

void Db::close() {
    if (db_) { sqlite3_close(db_); db_ = nullptr; }
}

std::string Db::lastErr(sqlite3* db) {
    return db ? std::string(sqlite3_errmsg(db)) : std::string("closed");
}

bool Db::exec(const char* sql, std::string& err, int* errCode) {
    char* msg = nullptr;
    int rc = sqlite3_exec(db_, sql, nullptr, nullptr, &msg);
    if (errCode) *errCode = rc;
    if (rc != SQLITE_OK) {
        err = msg ? msg : "sqlite error";
        sqlite3_free(msg);
        return false;
    }
    return true;
}

std::optional<std::string> Db::queryOneText(const char* sql) {
    Stmt st;
    if (!st.prepare(*this, sql)) return std::nullopt;
    std::string e;
    if (!st.step(e)) return std::nullopt;
    return std::string(st.colText(0));
}

std::optional<int64_t> Db::queryOneInt(const char* sql) {
    Stmt st;
    if (!st.prepare(*this, sql)) return std::nullopt;
    std::string e;
    if (!st.step(e)) return std::nullopt;
    return st.colInt64(0);
}

Stmt::~Stmt() { finalize(); }
Stmt::Stmt(Stmt&& o) noexcept : st_(o.st_) { o.st_ = nullptr; }
Stmt& Stmt::operator=(Stmt&& o) noexcept {
    if (this != &o) { finalize(); st_ = o.st_; o.st_ = nullptr; }
    return *this;
}

bool Stmt::prepare(Db& db, const char* sqlUtf8) {
    finalize();
    return sqlite3_prepare_v2(db.raw(), sqlUtf8, -1, &st_, nullptr) == SQLITE_OK;
}
void Stmt::finalize() {
    if (st_) { sqlite3_finalize(st_); st_ = nullptr; }
}
bool Stmt::bindText(int i, const std::string& v) {
    return sqlite3_bind_text(st_, i, v.data(), (int)v.size(), SQLITE_TRANSIENT) == SQLITE_OK;
}
bool Stmt::bindInt64(int i, int64_t v) { return sqlite3_bind_int64(st_, i, v) == SQLITE_OK; }
bool Stmt::bindInt(int i, int v) { return sqlite3_bind_int(st_, i, v) == SQLITE_OK; }
bool Stmt::bindNull(int i) { return sqlite3_bind_null(st_, i) == SQLITE_OK; }
bool Stmt::step(std::string& err) {
    int rc = sqlite3_step(st_);
    if (rc == SQLITE_ROW) return true;
    if (rc == SQLITE_DONE) return false;
    err = sqlite3_errstr(rc);
    return false;
}
void Stmt::reset() { sqlite3_reset(st_); }
const char* Stmt::colText(int i) {
    const unsigned char* p = sqlite3_column_text(st_, i);
    return p ? (const char*)p : "";
}
std::optional<std::string> Stmt::colTextOpt(int i) {
    if (sqlite3_column_type(st_, i) == SQLITE_NULL) return std::nullopt;
    const unsigned char* p = sqlite3_column_text(st_, i);
    return std::string((const char*)p, (size_t)sqlite3_column_bytes(st_, i));
}
int64_t Stmt::colInt64(int i) { return sqlite3_column_int64(st_, i); }
int Stmt::colInt(int i) { return sqlite3_column_int(st_, i); }
std::optional<int64_t> Stmt::colInt64Opt(int i) {
    if (sqlite3_column_type(st_, i) == SQLITE_NULL) return std::nullopt;
    return sqlite3_column_int64(st_, i);
}
std::optional<int> Stmt::colIntOpt(int i) {
    if (sqlite3_column_type(st_, i) == SQLITE_NULL) return std::nullopt;
    return sqlite3_column_int(st_, i);
}

}  // namespace et
