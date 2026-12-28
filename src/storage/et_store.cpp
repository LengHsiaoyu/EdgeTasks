#include "et_store.hpp"
#include "../domain/et_rules.hpp"
#include "sqlite3.h"
#include <filesystem>
#include <set>

#ifdef _WIN32
#include <windows.h>
// Windows 的 std::filesystem 对窄字符串按 ANSI 码页解释; UTF-8 中文路径必须先转宽字符。
static std::filesystem::path u8tofs(const std::string& u8) {
    int n = MultiByteToWideChar(CP_UTF8, 0, u8.data(), (int)u8.size(), nullptr, 0);
    std::wstring w((size_t)n, L'\0');
    if (n > 0) MultiByteToWideChar(CP_UTF8, 0, u8.data(), (int)u8.size(), w.data(), n);
    return std::filesystem::path(w);
}
#else
static std::filesystem::path u8tofs(const std::string& u8) { return std::filesystem::path(u8); }
#endif

namespace et {

// 规格 4.2 参考结构, 一次建表
static const char* kSchemaV1 = R"SQL(
CREATE TABLE lists (
  id TEXT PRIMARY KEY NOT NULL,
  name TEXT NOT NULL UNIQUE CHECK(length(name) BETWEEN 1 AND 30),
  position INTEGER NOT NULL CHECK(position BETWEEN 0 AND 2147483647),
  sort_mode TEXT NOT NULL CHECK(sort_mode IN ('manual','priority','due')),
  archived_at INTEGER
);
CREATE TABLE tasks (
  id TEXT PRIMARY KEY NOT NULL,
  list_id TEXT NOT NULL REFERENCES lists(id) ON DELETE RESTRICT,
  parent_id TEXT,
  title TEXT NOT NULL CHECK(length(title) BETWEEN 1 AND 120),
  notes TEXT NOT NULL DEFAULT '' CHECK(length(notes)<=10000),
  position INTEGER NOT NULL CHECK(position BETWEEN 0 AND 2147483647),
  priority INTEGER NOT NULL DEFAULT 1 CHECK(priority IN (0,1,2)),
  due_at INTEGER,
  remind_before_min INTEGER CHECK(remind_before_min IN (0,10,30)),
  completed_at INTEGER, deleted_at INTEGER,
  created_at INTEGER NOT NULL, updated_at INTEGER NOT NULL,
  UNIQUE(id,list_id),
  CHECK(parent_id IS NULL OR parent_id<>id),
  CHECK(remind_before_min IS NULL OR due_at IS NOT NULL),
  FOREIGN KEY(parent_id,list_id) REFERENCES tasks(id,list_id)
    DEFERRABLE INITIALLY DEFERRED
);
CREATE INDEX tasks_list_order ON tasks(list_id,parent_id,position,id);
CREATE INDEX tasks_pending ON tasks(due_at) WHERE completed_at IS NULL AND deleted_at IS NULL;
CREATE TABLE preferences(key TEXT PRIMARY KEY NOT NULL, value TEXT NOT NULL);
CREATE TABLE reminder_receipts(
  task_id TEXT NOT NULL REFERENCES tasks(id) ON DELETE CASCADE,
  trigger_at INTEGER NOT NULL, status TEXT NOT NULL CHECK(status IN ('shown','suppressed')),
  PRIMARY KEY(task_id,trigger_at)
);
)SQL";

static Error mkErr(ErrKind k, const char* code, const std::string& msg) {
    return Error{k, code, msg, {}};
}

static Error mapSqlite(int rc, const std::string& detail) {
    switch (rc & 0xFF) {
    case SQLITE_BUSY:
    case SQLITE_LOCKED: return mkErr(ErrKind::Busy, "db.busy", "数据库正被占用: " + detail);
    case SQLITE_FULL:   return mkErr(ErrKind::DiskFull, "db.diskfull", "磁盘空间不足");
    case SQLITE_READONLY: return mkErr(ErrKind::ReadOnly, "db.readonly", "数据库或目录不可写");
    case SQLITE_CORRUPT: return mkErr(ErrKind::Corrupt, "db.corrupt", "数据库损坏: " + detail);
    case SQLITE_NOTADB:  return mkErr(ErrKind::Corrupt, "db.notadb", "不是有效的 SQLite 数据库");
    default:             return mkErr(ErrKind::Io, "db.io", "数据库错误(" + std::to_string(rc) + "): " + detail);
    }
}

Result<OpenMode> Store::open(const std::string& dataDirUtf8, IdGenerator& ids, FaultInjector* fi) {
    fi_ = fi;
    ids_ = &ids;
    std::error_code ec;
    if (!std::filesystem::exists(u8tofs(dataDirUtf8), ec) || !std::filesystem::is_directory(u8tofs(dataDirUtf8), ec))
        return mkErr(ErrKind::Io, "dataDir.missing", "数据目录不存在或不是目录: " + dataDirUtf8);
    dbPath_ = dataDirUtf8 + "/tasks.db";
    bool exists = std::filesystem::exists(u8tofs(dbPath_), ec);

    if (!exists) {
        std::string err;
        // 显式 CREATE; 若同秒被并发抢先, open 仍成功但 identify 会拒绝非本应用文件
        if (!db_.open(dbPath_, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, err))
            return mkErr(ErrKind::Io, "db.open", "无法打开数据库: " + err);
        std::string e2;
        if (!db_.exec("PRAGMA foreign_keys=ON", e2)) { db_.close(); return mapSqlite(SQLITE_ERROR, e2); }
        auto fk = db_.queryOneInt("PRAGMA foreign_keys");
        if (!fk || *fk != 1) { db_.close(); return mkErr(ErrKind::Io, "db.fk", "外键开关验证失败"); }
        db_.exec("PRAGMA journal_mode=DELETE", e2);
        db_.exec("PRAGMA synchronous=FULL", e2);
        std::string ce;
        auto cr = createV1(ce);
        if (!cr.ok()) { db_.close(); return cr.error(); }
        auto snap = loadIntoCache();
        if (!snap.ok()) { db_.close(); return mkErr(ErrKind::Corrupt, "db.fresh", "新建库读取失败"); }
        return OpenMode::CreatedFresh;
    }

    // 已有文件: 先只读识别 (规格 9.2 第 2 步), 不运行建库脚本
    {
        Db ro;
        std::string err;
        if (!ro.open(dbPath_, SQLITE_OPEN_READONLY, err))
            return mkErr(ErrKind::ReadOnly, "db.open", "无法只读打开: " + err);
        db_ = std::move(ro);
        auto id = identifyExisting(err);
        db_.close();
        if (!id) return mkErr(ErrKind::Corrupt, "db.identify", err);
    }
    std::string err;
    if (!db_.open(dbPath_, SQLITE_OPEN_READWRITE, err))
        return mkErr(ErrKind::Io, "db.open", "无法打开: " + err);
    std::string e2;
    if (!db_.exec("PRAGMA foreign_keys=ON", e2)) { db_.close(); return mapSqlite(SQLITE_ERROR, e2); }
    auto fk = db_.queryOneInt("PRAGMA foreign_keys");
    if (!fk || *fk != 1) { db_.close(); return mkErr(ErrKind::Io, "db.fk", "外键开关验证失败"); }
    db_.exec("PRAGMA busy_timeout=5000", e2);
    auto snap = loadIntoCache();
    if (!snap.ok()) { db_.close(); return snap.error(); }
    return OpenMode::OpenedExisting;
}

bool Store::identifyExisting(std::string& err) {
    // 1. 是 SQLite 吗
    auto probe = db_.queryOneText("SELECT count(*) FROM sqlite_master WHERE type='table'");
    if (!probe) { err = "不是有效的 SQLite 数据库"; return false; }
    // 2. 应用标识
    auto app = db_.queryOneInt("PRAGMA application_id");
    if (!app) { err = "无法读取应用标识"; return false; }
    if (*app != kAppId) {
        if (*app == 0) err = "数据库缺少 EdgeTasks 应用标识，可能是其他程序的文件";
        else err = "应用标识不匹配 (0x" + [] (int64_t v){ static const char* h="0123456789ABCDEF"; std::string s; for(int i=7;i>=0;i--) s+=h[(v>>(i*4))&0xF]; return s; }(*app) + ")，不是本程序的数据库";
        return false;
    }
    // 3. 版本
    auto ver = db_.queryOneInt("PRAGMA user_version");
    if (!ver) { err = "无法读取数据库版本"; return false; }
    if (*ver > kDbVersion) { err = "数据库版本 " + std::to_string(*ver) + " 高于本程序支持的版本 " + std::to_string(kDbVersion) + "，请升级程序"; return false; }
    if (*ver < kDbVersion) { err = "数据库版本 " + std::to_string(*ver) + " 需要迁移，本原型未携带迁移链"; return false; }
    // 4. 基础结构
    auto has = [&](const char* t) {
        Stmt st;
        if (!st.prepare(db_, "SELECT 1 FROM sqlite_master WHERE type='table' AND name=?")) return false;
        st.bindText(1, t);
        std::string e;
        return st.step(e);
    };
    if (!has("lists") || !has("tasks") || !has("preferences")) {
        err = "数据库缺少必需的表 (lists/tasks/preferences)";
        return false;
    }
    return true;
}

Result<void> Store::createV1(std::string& errOut) {
    // 建表、写标识、插入收件箱和活动 ID、user_version=1 —— 同一事务 (规格 4.2)
    std::string err;
    if (!db_.exec("BEGIN IMMEDIATE", err)) { errOut = err; return mapSqlite(SQLITE_BUSY, err); }
    char* msg = nullptr;
    if (sqlite3_exec(db_.raw(), kSchemaV1, nullptr, nullptr, &msg) != SQLITE_OK) {
        errOut = msg ? msg : "schema error"; sqlite3_free(msg);
        db_.exec("ROLLBACK", err);
        return mkErr(ErrKind::Io, "db.schema", "建表失败: " + errOut);
    }
    db_.exec("PRAGMA application_id=0x45544731", err);   // 'ETG1' (规格 4.2)
    db_.exec("PRAGMA user_version=1", err);
    // 首次启动创建可改名收件箱, 不灌示例数据
    Stmt insL;
    insL.prepare(db_, "INSERT INTO lists(id,name,position,sort_mode) VALUES(?,?,0,'manual')");
    std::string inboxId = ids_->newId();
    insL.bindText(1, inboxId);
    insL.bindText(2, "\xe6\x94\xb6\xe4\xbb\xb6\xe7\xae\xb1");  // 收件箱
    std::string e;
    if (!insL.exec(e)) { errOut = e; db_.exec("ROLLBACK", err); return mkErr(ErrKind::Io, "db.inbox", "创建收件箱失败"); }
    Stmt insP;
    insP.prepare(db_, "INSERT INTO preferences(key,value) VALUES('activeListId',?)");
    insP.bindText(1, inboxId);
    if (!insP.exec(e)) { errOut = e; db_.exec("ROLLBACK", err); return mkErr(ErrKind::Io, "db.inbox", "写入活动清单失败"); }
    if (!db_.exec("COMMIT", err)) {
        errOut = err; db_.exec("ROLLBACK", err);
        return mkErr(ErrKind::Io, "db.commit", "提交建库事务失败: " + errOut);
    }
    return okResult();
}

void Store::close() { db_.close(); cacheValid_ = false; }

bool Store::exec(const char* sql, std::string& err) {
    return db_.exec(sql, err);
}

Stmt Store::prepare(const char* sqlUtf8) {
    Stmt st;
    st.prepare(db_, sqlUtf8);
    return st;
}

Result<DbSnapshot> Store::loadIntoCache() {
    DbSnapshot s;
    {
        Stmt st = prepare("SELECT id,name,position,sort_mode,archived_at FROM lists");
        std::string e;
        while (st.step(e)) {
            ListRow l;
            l.id = st.colText(0);
            l.name = st.colText(1);
            l.position = (int32_t)st.colInt(2);
            auto sm = parseSortMode(st.colText(3));
            if (!sm) return mkErr(ErrKind::Corrupt, "db.sortmode", "清单排序模式非法: " + std::string(st.colText(3)));
            l.sortMode = *sm;
            l.archivedAt = st.colInt64Opt(4);
            s.lists.push_back(std::move(l));
        }
    }
    {
        Stmt st = prepare("SELECT id,list_id,parent_id,title,notes,position,priority,due_at,"
                          "remind_before_min,completed_at,deleted_at,created_at,updated_at FROM tasks");
        std::string e;
        while (st.step(e)) {
            TaskRow t;
            t.id = st.colText(0);
            t.listId = st.colText(1);
            t.parentId = st.colTextOpt(2);
            t.title = st.colText(3);
            t.notes = st.colText(4);
            t.position = (int32_t)st.colInt(5);
            t.priority = st.colInt(6);
            t.dueAt = st.colInt64Opt(7);
            t.remindBeforeMin = st.colIntOpt(8);
            t.completedAt = st.colInt64Opt(9);
            t.deletedAt = st.colInt64Opt(10);
            t.createdAt = st.colInt64(11);
            t.updatedAt = st.colInt64(12);
            s.tasks.push_back(std::move(t));
        }
    }
    {
        Stmt st = prepare("SELECT key,value FROM preferences");
        std::string e2;
        while (st.step(e2))
            s.prefs.emplace_back(st.colText(0), st.colText(1));
    }
    // 域完整性复核 (规格 4.2: 数据库外键单独无法覆盖这些约束)
    if (s.lists.empty())
        return mkErr(ErrKind::Corrupt, "db.noLists", "数据库中没有任何清单");
    std::set<std::string> listIds, taskIds;
    for (auto& l : s.lists) {
        if (!isValidUuid(l.id)) return mkErr(ErrKind::Corrupt, "db.listId", "清单 ID 非法: " + l.id);
        if (!listIds.insert(l.id).second) return mkErr(ErrKind::Corrupt, "db.dupListId", "清单 ID 重复: " + l.id);
        if (auto r = validateListName(l.name); !r.ok())
            return mkErr(ErrKind::Corrupt, "db.listName", "清单名称非法: " + r.error().message);
    }
    for (auto& t : s.tasks) {
        if (!isValidUuid(t.id)) return mkErr(ErrKind::Corrupt, "db.taskId", "任务 ID 非法: " + t.id);
        if (!taskIds.insert(t.id).second) return mkErr(ErrKind::Corrupt, "db.dupTaskId", "任务 ID 重复: " + t.id);
        if (listIds.count(t.listId) == 0) return mkErr(ErrKind::Corrupt, "db.orphan", "任务引用不存在的清单: " + t.id);
        if (t.parentId) {
            if (*t.parentId == t.id) return mkErr(ErrKind::Corrupt, "db.selfParent", "任务的父项是自己: " + t.id);
        }
        if (!isValidTime(t.createdAt) || !isValidTime(t.updatedAt))
            return mkErr(ErrKind::Corrupt, "db.time", "任务时间戳越界: " + t.id);
    }
    // 两层上限 + 父存在 + 同清单
    for (auto& t : s.tasks) {
        if (!t.parentId) continue;
        const TaskRow* p = nullptr;
        for (auto& x : s.tasks) if (x.id == *t.parentId) { p = &x; break; }
        if (!p) return mkErr(ErrKind::Corrupt, "db.orphanParent", "子项引用不存在的父项: " + t.id);
        if (!p->isRoot()) return mkErr(ErrKind::Corrupt, "db.deepTree", "超过两层任务结构: " + t.id);
        if (p->listId != t.listId) return mkErr(ErrKind::Corrupt, "db.crossList", "子项与父项不同清单: " + t.id);
    }
    bool anyActive = false;
    for (auto& l : s.lists) if (l.active()) anyActive = true;
    if (!anyActive) return mkErr(ErrKind::Corrupt, "db.noActive", "没有任何活动清单");
    if (auto r = checkCompletionConsistency(s); !r.ok()) return r.error();
    if (auto r = checkPositionUniqueInCollections(s); !r.ok()) return r.error();

    cache_ = std::move(s);
    cacheValid_ = true;
    return cache_;
}

Result<DbSnapshot> Store::loadSnapshot() {
    if (!db_.isOpen()) return mkErr(ErrKind::Io, "db.closed", "数据库未打开");
    return loadIntoCache();
}

Result<DbSnapshot> Store::runWrite(const std::function<Result<void>(Store&)>& body) {
    if (!db_.isOpen()) return mkErr(ErrKind::Io, "db.closed", "数据库未打开");
    std::string err;
    if (!db_.exec("BEGIN IMMEDIATE", err)) {
        int rc = sqlite3_extended_errcode(db_.raw());
        return mapSqlite(rc, err);
    }
    auto r = body(*this);
    if (!r.ok()) {
        std::string e2;
        if (!db_.exec("ROLLBACK", e2)) return r.error();  // 回滚失败优先报告
        return r.error();
    }
    // 事务内重读并复核域约束, 再提交
    DbSnapshot fresh;
    {
        auto load = loadIntoCache();  // 同一连接, 读到的即事务内状态
        if (!load.ok()) {
            std::string e2; db_.exec("ROLLBACK", e2);
            return load;
        }
        fresh = *load;
    }
    if (fi_ && fi_->failBeforeCommit(nextWriteSeq())) {
        std::string e2;
        bool rb = db_.exec("ROLLBACK", e2);
        (void)rb;  // 检查回滚结果: 失败时保留错误信息
        return mkErr(ErrKind::Io, rb ? "fault.commit" : "db.rollback",
                     rb ? "按故障注入要求在提交前失败并回滚" : ("回滚失败: " + e2));
    }
    if (!db_.exec("COMMIT", err)) {
        std::string e2;
        db_.exec("ROLLBACK", e2);
        int rc = sqlite3_extended_errcode(db_.raw());
        return mapSqlite(rc, err);
    }
    cacheValid_ = true;
    cache_ = std::move(fresh);
    return cache_;
}

Result<void> Store::setPref(const std::string& key, const std::string& value) {
    std::string e;
    Stmt st = prepare("INSERT INTO preferences(key,value) VALUES(?,?) "
                      "ON CONFLICT(key) DO UPDATE SET value=excluded.value");
    if (!st.bindText(1, key) || !st.bindText(2, value))
        return mkErr(ErrKind::Io, "db.bind", "绑定偏好失败");
    if (!st.exec(e)) return mkErr(ErrKind::Io, "db.pref", e);
    return okResult();
}

// ---------- 公共域校验 ----------
Result<void> checkNameUnique(const DbSnapshot& snap, std::string_view name, std::string_view selfId) {
    for (auto& l : snap.lists) {
        if (l.id == selfId) continue;
        if (l.name == name)  // NFC 后精确比较, 区分大小写, 归档清单也占名 (规格 4.1)
            return Error{ErrKind::Validation, "name.duplicate", "已存在同名清单", "name"};
    }
    return okResult();
}

Result<void> checkPositionUniqueInCollections(const DbSnapshot& snap) {
    std::set<std::pair<std::string, int32_t>> seen;
    for (auto& l : snap.lists) {
        if (!seen.emplace(std::string("__list__"), l.position).second)
            return Error{ErrKind::Corrupt, "pos.dupList", "清单序号重复", "position"};
    }
    seen.clear();
    // 规格 4.2: 序号唯一性包含隐藏、归档、回收站记录, 因此不跳过任何行
    for (auto& t : snap.tasks) {
        std::string coll = t.listId + "|" + (t.parentId ? *t.parentId : std::string("_"));
        if (!seen.emplace(coll, t.position).second)
            return Error{ErrKind::Corrupt, "pos.dup", "同一集合内任务序号重复: " + t.id, "position"};
    }
    return okResult();
}

}  // namespace et
