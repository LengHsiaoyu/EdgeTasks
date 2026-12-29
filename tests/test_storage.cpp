#include "../src/storage/et_store.hpp"
#include "../src/application/et_services.hpp"
#include "../src/domain/et_rules.hpp"
#include "sqlite3.h"
#include "test_util.hpp"
#include <cstdio>
#include <algorithm>
#include <filesystem>
#include <fstream>
#include <random>

using namespace et;

// 顺序 UUID 生成器 (测试可复现)
class SeqId : public IdGenerator {
    int n = 0;
public:
    std::string newId() override {
        n++;
        char buf[40];
        std::snprintf(buf, sizeof buf, "%08x-1000-4000-8000-000000000000", n);
        return buf;
    }
};

class TestFault : public FaultInjector {
    int failAt;
public:
    int hits = 0;
    explicit TestFault(int at) : failAt(at) {}
    bool failBeforeCommit(int seq) override {
        if (seq == failAt) { hits++; return true; }
        return false;
    }
};

struct TmpDir {
    std::filesystem::path p;
    TmpDir() {
        std::random_device rd;
        auto name = "edgetasks-test-" + std::to_string(rd()) + "-" +
                    std::to_string(g_pass + g_fail);
        p = std::filesystem::temp_directory_path() / name;
        std::filesystem::create_directories(p);
    }
    ~TmpDir() { std::error_code ec; std::filesystem::remove_all(p, ec); }
};

static void test_fresh_create_and_persist() {
    TmpDir dir;
    SeqId ids; FixedClock clk(1000);
    {
        Store st;
        auto o = st.open(dir.p.string(), ids);
        CHECK(o.ok());
        CHECK(o.ok() && o.value() == OpenMode::CreatedFresh);
        auto snap = st.loadSnapshot();
        CHECK(snap.ok());
        if (snap.ok()) {
            CHECK_EQ(snap->lists.size(), (size_t)1);
            CHECK_EQ(snap->lists[0].name, std::string("收件箱"));
            CHECK_EQ(snap->pref("activeListId"), snap->lists[0].id);
            CHECK_EQ(snap->tasks.size(), (size_t)0);   // 不灌示例数据
        }
        st.close();
    }
    // 重开不重复创建
    {
        Store st;
        auto o = st.open(dir.p.string(), ids);
        CHECK(o.ok());
        CHECK(o.ok() && o.value() == OpenMode::OpenedExisting);
        auto snap = st.loadSnapshot();
        CHECK(snap.ok());
        CHECK(snap.ok() && snap->lists.size() == 1);
    }
}

static void test_services_roundtrip_utf8() {
    TmpDir dir;
    SeqId ids; FixedClock clk(1000);
    Store st;
    CHECK(st.open(dir.p.string(), ids).ok());
    Services svc(st, ids, clk);

    auto snap = st.loadSnapshot();
    std::string inboxId = snap->lists[0].id;

    // 新建"实验室"
    auto r1 = svc.createList(" 实验室 ");
    CHECK(r1.ok());
    CHECK(r1.ok() && r1->lists.size() == 2);
    CHECK(r1.ok() && r1->pref("activeListId") != inboxId);
    std::string labId;
    for (auto& l : r1->lists) if (l.name == "实验室") labId = l.id;
    CHECK(!labId.empty());

    // 重名拒绝 (NFC 后精确, 区分大小写)
    auto dup = svc.createList("实验室");
    CHECK(!dup.ok());
    CHECK(!dup.ok() && dup.error().code == "name.duplicate");

    // 主任务 + 两个步骤
    std::string newId;
    Services::TaskForm f;
    f.title = "提交实验报告"; f.notes = "表格、图注与中文路径\n第二行：α / β";
    f.priority = 2; f.dueAt = 2000;
    auto r2 = svc.addTask(labId, std::nullopt, f, newId);
    CHECK(r2.ok());
    CHECK(r2.ok() && !newId.empty());
    std::string rootId0 = newId;
    f.title = "整理实验数据"; f.notes = ""; f.priority = 1; f.dueAt = std::nullopt;
    auto r3 = svc.addTask(labId, rootId0, f, newId);
    CHECK(r3.ok());
    std::string step1 = newId;
    f.title = "补齐结论和图注";
    auto r4a = svc.addTask(labId, rootId0, f, newId);
    CHECK(r4a.ok());
    // 两层上限: 向步骤再加子步骤被拒
    auto r4 = svc.addTask(labId, step1, f, newId);
    CHECK(!r4.ok());

    // 关闭重开, 中文完好
    st.close();
    CHECK(st.open(dir.p.string(), ids).ok());
    auto snap2 = st.loadSnapshot();
    CHECK(snap2.ok());
    if (snap2.ok()) {
        CHECK_EQ(snap2->tasks.size(), (size_t)3);
        const TaskRow* root = nullptr;
        for (auto& t : snap2->tasks) if (t.isRoot()) root = &t;
        CHECK(root && root->title == "提交实验报告");
        CHECK(root && root->notes == "表格、图注与中文路径\n第二行：α / β");
        CHECK(root && root->priority == 2 && root->dueAt && *root->dueAt == 2000);
    }

    // 勾选第一步 -> 步骤完成, 父半选(未完成)
    int impact = 0;
    std::string rootId;
    for (auto& t : snap2->tasks) if (t.isRoot()) rootId = t.id;
    auto r5 = svc.setCompleted(step1, true, false, impact);
    CHECK(r5.ok());
    if (r5.ok()) {
        const TaskRow* s1 = r5->findTask(step1);
        CHECK(s1 && s1->done());
        const TaskRow* rt = r5->findTask(rootId);
        CHECK(rt && !rt->done());   // 父半选: 未完成
        auto steps = childrenOf(rootId, [&]{ std::vector<const TaskRow*> v; for (auto& t : r5->tasks) v.push_back(&t); return v; }());
        auto pg = computeProgress(steps);
        CHECK(pg.done == 1 && pg.total == 2);
    }
    // 勾第二步 -> 父自动完成
    std::string step2;
    for (auto& t : r5->tasks) if (!t.isRoot() && !t.done()) step2 = t.id;
    auto r6 = svc.setCompleted(step2, true, false, impact);
    CHECK(r6.ok());
    if (r6.ok()) {
        const TaskRow* rt = r6->findTask(rootId);
        CHECK(rt && rt->done());
        // 步骤1保留原完成时刻
        const TaskRow* s1 = r6->findTask(step1);
        CHECK(s1 && s1->completedAt && *s1->completedAt == 1000);
    }
    // 重开父项需确认: 先不带 confirmed
    auto r7 = svc.setCompleted(rootId, false, false, impact);
    CHECK(!r7.ok());
    CHECK(!r7.ok() && r7.error().code == kNeedConfirm);
    CHECK(!r7.ok() && r7.error().message == "2");
    auto r8 = svc.setCompleted(rootId, false, true, impact);
    if (!r8.ok()) std::printf("  r8 err: [%s] %s\n", r8.error().code.c_str(), r8.error().message.c_str());
    CHECK(r8.ok());
    if (r8.ok()) {
        const TaskRow* rt = r8->findTask(rootId);
        CHECK(rt && !rt->done());
        for (auto& t : r8->tasks) if (!t.isRoot()) CHECK(!t.done());
    }
    st.close();
}

static void test_fault_injection_rollback() {
    TmpDir dir;
    SeqId ids; FixedClock clk(1000);
    Store st;
    TestFault fault(2);   // 第 2 次写入在提交前失败
    CHECK(st.open(dir.p.string(), ids, &fault).ok());
    Services svc(st, ids, clk);
    auto snap = st.loadSnapshot();
    std::string inboxId = snap->lists[0].id;

    // 写入1: 建清单成功 (writeSeq=1)
    auto r1 = svc.createList("实验室");
    CHECK(r1.ok());
    size_t listsBefore = r1->lists.size(), tasksBefore = r1->tasks.size();

    // 写入2: 注入失败 -> 整组回滚
    std::string newId;
    Services::TaskForm f; f.title = "任务A";
    auto r2 = svc.addTask(inboxId, std::nullopt, f, newId);
    CHECK(!r2.ok());
    CHECK(fault.hits == 1);
    CHECK_EQ(st.cached().tasks.size(), tasksBefore);

    // 重开库复查: 数据与写入前一致, 无重复
    st.close();
    Store st2;
    CHECK(st2.open(dir.p.string(), ids).ok());
    auto snap2 = st2.loadSnapshot();
    CHECK(snap2.ok());
    CHECK(snap2.ok() && snap2->lists.size() == listsBefore);
    CHECK(snap2.ok() && snap2->tasks.size() == tasksBefore);

    // 重试成功且无重复
    st2.close();
    Store st3;
    CHECK(st3.open(dir.p.string(), ids).ok());
    Services svc3(st3, ids, clk);
    auto r3 = svc3.addTask(inboxId, std::nullopt, f, newId);
    CHECK(r3.ok());
    auto snap3 = st3.loadSnapshot();
    CHECK(snap3.ok() && snap3->tasks.size() == tasksBefore + 1);
    st3.close();
}

static void test_reject_foreign_db() {
    TmpDir dir;
    SeqId ids;
    // 其他应用的 SQLite (无应用标识)
    {
        std::string p = dir.p.string() + "/tasks.db";
        Db db; std::string e;
        CHECK(db.open(p, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, e));
        CHECK(db.exec("CREATE TABLE something(x)", e));
    }
    {
        Store st;
        auto o = st.open(dir.p.string(), ids);
        CHECK(!o.ok());
        CHECK(!o.ok() && o.error().kind == ErrKind::Corrupt);
        // 原文件未被覆盖: 仍有 something 表
        Db db; std::string e;
        CHECK(db.open(dir.p.string() + "/tasks.db", SQLITE_OPEN_READONLY, e));
        auto v = db.queryOneText("SELECT name FROM sqlite_master WHERE name='something'");
        CHECK(v.has_value());
    }
}

static void test_reject_higher_version() {
    TmpDir dir;
    SeqId ids;
    {
        std::string p = dir.p.string() + "/tasks.db";
        Db db; std::string e;
        CHECK(db.open(p, SQLITE_OPEN_READWRITE | SQLITE_OPEN_CREATE, e));
        db.exec("PRAGMA application_id=0x45544731", e);
        db.exec("PRAGMA user_version=99", e);
        db.exec("CREATE TABLE lists(id TEXT)", e);
        db.exec("CREATE TABLE tasks(id TEXT)", e);
        db.exec("CREATE TABLE preferences(k TEXT)", e);
    }
    Store st;
    auto o = st.open(dir.p.string(), ids);
    CHECK(!o.ok());
    CHECK(!o.ok() && o.error().kind == ErrKind::Corrupt);
    CHECK(!o.ok() && o.error().message.find("99") != std::string::npos);
}

static void test_busy_commit_keeps_committed_cache() {
    TmpDir dir; SeqId ids;
    Store st; CHECK(st.open(dir.p.string(), ids).ok());
    std::string e;
    CHECK(st.exec("PRAGMA busy_timeout=0", e));
    Db reader;
    CHECK(reader.open(st.path(), SQLITE_OPEN_READONLY, e));
    CHECK(reader.exec("BEGIN; SELECT * FROM preferences", e));
    auto result = st.runWrite([](Store& s) -> Result<void> {
        auto pref = s.setPref("test", "uncommitted");
        if (!pref.ok()) return pref;
        // 即使事务内主动读取，也不能发布未提交的缓存。
        auto pending = s.loadSnapshot();
        if (!pending.ok()) return pending.error();
        CHECK(pending->pref("test") == "uncommitted");
        CHECK(s.cached().pref("test").empty());
        return okResult();
    });
    CHECK(!result.ok() && result.error().kind == ErrKind::Busy);
    CHECK(st.cached().pref("test").empty());
    CHECK(reader.exec("ROLLBACK", e));
    auto after = st.loadSnapshot();
    CHECK(after.ok() && after->pref("test").empty());
}

static void test_snapshot_read_failure_rolls_back_write() {
    TmpDir dir; SeqId ids;
    Store st; CHECK(st.open(dir.p.string(), ids).ok());
    auto before = st.loadSnapshot();
    auto write = st.runWrite([](Store& s) -> Result<void> {
        std::string e;
        if (!s.exec("ALTER TABLE preferences RENAME COLUMN value TO wrong_value", e))
            return Error{ErrKind::Io, "test.setup", e, {}};
        return okResult();
    });
    CHECK(!write.ok() && write.error().code == "db.io");
    auto after = st.loadSnapshot();
    CHECK(after.ok() && before.ok() && after->prefs == before->prefs);
}

static void test_reject_empty_file_and_bad_dir() {
    TmpDir dir;
    SeqId ids;
    {   // 0 字节文件: SQLite 视为空库, 但应用标识为 0 -> 拒绝
        std::ofstream(dir.p.string() + "/tasks.db");
    }
    {
        Store st;
        auto o = st.open(dir.p.string(), ids);
        CHECK(!o.ok());
    }
    {   // 不存在的显式目录 -> 报错, 不回落
        Store st;
        auto o = st.open((dir.p / "nope").string(), ids);
        CHECK(!o.ok());
        CHECK(!o.ok() && o.error().code == "dataDir.missing");
        CHECK(!st.isOpen());
    }
}

static void test_position_rules() {
    TmpDir dir;
    SeqId ids; FixedClock clk(1000);
    Store st;
    CHECK(st.open(dir.p.string(), ids).ok());
    Services svc(st, ids, clk);
    auto snap = st.loadSnapshot();
    std::string L = snap->lists[0].id;
    std::string id;
    Services::TaskForm f;
    f.title = "r1"; auto a = svc.addTask(L, std::nullopt, f, id); CHECK(a.ok());
    std::string r1 = id;
    f.title = "r2"; CHECK(svc.addTask(L, std::nullopt, f, id).ok());
    f.title = "s1"; CHECK(svc.addTask(L, r1, f, id).ok());
    std::string s1 = id;
    f.title = "s2"; CHECK(svc.addTask(L, r1, f, id).ok());
    auto sn = st.loadSnapshot();
    // 主项位置 0,1; 子项位置 0,1 (独立集合)
    const TaskRow* t = sn->findTask(s1);
    CHECK(t && t->position == 0);
    // 重命名后 ID 不变
    auto rn = svc.renameList(L, "改名后的收件箱");
    CHECK(rn.ok());
    CHECK(rn.ok() && rn->lists[0].id == L);
    st.close();
}


static void test_append_compacts_list_positions_at_limit() {
    TmpDir dir; SeqId ids; FixedClock clk(1000);
    Store st; CHECK(st.open(dir.p.string(), ids).ok());
    Services svc(st, ids, clk);
    auto first = st.loadSnapshot()->pref("activeListId");
    auto second = svc.createList("archived");
    CHECK(second.ok());
    if (!second.ok()) return;
    auto archived = second->pref("activeListId");
    CHECK(svc.archiveList(archived, true).ok());
    std::string e;
    CHECK(st.exec("UPDATE lists SET position=2147483647 WHERE archived_at IS NOT NULL", e));
    auto created = svc.createList("third");
    CHECK(created.ok());
    CHECK(created.ok() && created->findList(first)->position == 0);
    CHECK(created.ok() && created->findList(archived)->position == 1);
    CHECK(created.ok() && created->findList(created->pref("activeListId"))->position == 2);
}

static void test_move_compacts_target_positions_at_limit() {
    TmpDir dir; SeqId ids; FixedClock clk(1000);
    Store st; CHECK(st.open(dir.p.string(), ids).ok());
    Services svc(st, ids, clk);
    auto target = st.loadSnapshot()->pref("activeListId");
    std::string trashed, root, step;
    Services::TaskForm form; form.title = "trash";
    CHECK(svc.addTask(target, std::nullopt, form, trashed).ok());
    int impact = 0;
    CHECK(svc.deleteTask(trashed, false, impact).ok());
    std::string e;
    CHECK(st.exec("UPDATE tasks SET position=2147483647 WHERE deleted_at IS NOT NULL", e));
    auto source = svc.createList("source");
    CHECK(source.ok());
    if (!source.ok()) return;
    auto sourceId = source->pref("activeListId");
    form.title = "moving";
    CHECK(svc.addTask(sourceId, std::nullopt, form, root).ok());
    CHECK(svc.addTask(sourceId, root, form, step).ok());
    auto moved = svc.moveTask(root, target);
    CHECK(moved.ok());
    CHECK(moved.ok() && moved->findTask(trashed)->position == 0 && moved->findTask(trashed)->removed());
    CHECK(moved.ok() && moved->findTask(root)->position == 1 && moved->findTask(root)->listId == target);
    CHECK(moved.ok() && moved->findTask(step)->position == 0 && moved->findTask(step)->listId == target);
}

static void test_append_compacts_only_matching_steps() {
    TmpDir dir; SeqId ids; FixedClock clk(1000);
    Store st; CHECK(st.open(dir.p.string(), ids).ok());
    Services svc(st, ids, clk);
    auto list = st.loadSnapshot()->pref("activeListId");
    std::string root, step, added;
    Services::TaskForm form; form.title = "task";
    CHECK(svc.addTask(list, std::nullopt, form, root).ok());
    CHECK(svc.addTask(list, root, form, step).ok());
    std::string e;
    CHECK(st.exec("UPDATE tasks SET position=2147483647", e));
    auto result = svc.addTask(list, root, form, added);
    CHECK(result.ok());
    CHECK(result.ok() && result->findTask(root)->position == kPosMax);
    CHECK(result.ok() && result->findTask(step)->position == 0);
    CHECK(result.ok() && result->findTask(added)->position == 1);
}

// ---------- M2: 回收站 / 移动 / 排序 / 归档 / 撤销 ----------
static void test_m2_trash() {
    TmpDir dir; SeqId ids; FixedClock clk(1000);
    Store st; CHECK(st.open(dir.p.string(), ids).ok());
    Services svc(st, ids, clk);
    auto snap = st.loadSnapshot();
    std::string L = snap->lists[0].id;
    std::string id, r1, s1, s2;
    Services::TaskForm f;
    f.title = "r1"; CHECK(svc.addTask(L, std::nullopt, f, id).ok()); r1 = id;
    f.title = "s1"; CHECK(svc.addTask(L, r1, f, id).ok()); s1 = id;
    f.title = "s2"; CHECK(svc.addTask(L, r1, f, id).ok()); s2 = id;
    int impact = 0;
    // 根删除需确认 (有 2 个活动步骤)
    auto d0 = svc.deleteTask(r1, false, impact);
    CHECK(!d0.ok() && d0.error().code == kNeedConfirm && d0.error().message == "2");
    // 单删 s1: mark=1000
    CHECK(svc.deleteTask(s1, true, impact).ok());
    auto sn = st.loadSnapshot();
    const TaskRow* t1 = sn->findTask(s1);
    CHECK(t1 && t1->removed() && *t1->deletedAt == 1000);
    // 父仍删除前, 单独恢复子项被拒? 不 — 这里父未删; 测 s1 恢复
    // 根删除: mark 须避让 1000 -> 1001
    CHECK(svc.deleteTask(r1, true, impact).ok());
    sn = st.loadSnapshot();
    const TaskRow* tr = sn->findTask(r1);
    const TaskRow* t2 = sn->findTask(s2);
    CHECK(tr && *tr->deletedAt == 1001);
    CHECK(t2 && *t2->deletedAt == 1001);        // 同批
    t1 = sn->findTask(s1);                      // 快照替换后重新取行
    CHECK(t1 && t1->deletedAt == 1000);        // 保留原时间
    // 回收站任务不可勾选
    auto tg = svc.setCompleted(r1, false, true, impact);
    CHECK(!tg.ok() && tg.error().code == "task.deleted");
    // 恢复根: 只还原同批 (s2), s1 仍在回收站
    CHECK(svc.restoreTask(r1).ok());
    sn = st.loadSnapshot();
    CHECK(!sn->findTask(r1)->removed() && !sn->findTask(s2)->removed());
    CHECK(sn->findTask(s1)->removed());
    // s1 的父未删 -> 可单独恢复
    CHECK(svc.restoreTask(s1).ok());
    sn = st.loadSnapshot();
    CHECK(!sn->findTask(s1)->removed());
    // 父删后单独恢复子项被拒
    CHECK(svc.deleteTask(s1, true, impact).ok());
    CHECK(svc.deleteTask(r1, true, impact).ok());
    auto rs = svc.restoreTask(s1);
    CHECK(!rs.ok() && rs.error().code == "task.parentDeleted");
    // 彻底删除: 根连同步骤
    CHECK(svc.purgeTask(r1).ok());
    sn = st.loadSnapshot();
    CHECK(!sn->findTask(r1) && !sn->findTask(s1) && !sn->findTask(s2));
    st.close();
}

static void test_reopening_pending_root_preserves_completed_steps() {
    TmpDir dir; SeqId ids; FixedClock clk(1000);
    Store st; CHECK(st.open(dir.p.string(), ids).ok());
    Services svc(st, ids, clk);
    auto list = st.loadSnapshot()->pref("activeListId");
    std::string root, done, pending;
    Services::TaskForm form; form.title = "task";
    CHECK(svc.addTask(list, std::nullopt, form, root).ok());
    CHECK(svc.addTask(list, root, form, done).ok());
    CHECK(svc.addTask(list, root, form, pending).ok());
    int impact = 0;
    CHECK(svc.setCompleted(done, true, false, impact).ok());
    clk.ms = 2000;
    auto result = svc.setCompleted(root, false, false, impact);
    CHECK(result.ok());
    CHECK_EQ(impact, 0);
    CHECK(result.ok() && result->findTask(done)->completedAt == 1000);
    CHECK(result.ok() && result->findTask(root)->updatedAt == 1000);
}

static void test_restore_completed_step_completes_parent() {
    TmpDir dir; SeqId ids; FixedClock clk(1000);
    Store st; CHECK(st.open(dir.p.string(), ids).ok());
    Services svc(st, ids, clk);
    auto list = st.loadSnapshot()->pref("activeListId");
    std::string root, step;
    Services::TaskForm form; form.title = "task";
    CHECK(svc.addTask(list, std::nullopt, form, root).ok());
    CHECK(svc.addTask(list, root, form, step).ok());
    int impact = 0;
    CHECK(svc.setCompleted(step, true, false, impact).ok());
    CHECK(svc.deleteTask(step, false, impact).ok());
    CHECK(svc.setCompleted(root, false, false, impact).ok());
    clk.ms = 2000;
    auto restored = svc.restoreTask(step);
    CHECK(restored.ok());
    st.close();
    CHECK(st.open(dir.p.string(), ids).ok());
    auto snap = st.loadSnapshot();
    CHECK(snap.ok() && snap->findTask(step) && !snap->findTask(step)->removed() &&
          snap->findTask(step)->completedAt == 1000);
    CHECK(snap.ok() && snap->findTask(root) && snap->findTask(root)->completedAt == 2000);
}

static void test_purge_rejects_live_task_group() {
    TmpDir dir; SeqId ids; FixedClock clk(1000);
    Store st; CHECK(st.open(dir.p.string(), ids).ok());
    Services svc(st, ids, clk);
    auto list = st.loadSnapshot()->pref("activeListId");
    std::string root, step;
    Services::TaskForm form; form.title = "task";
    CHECK(svc.addTask(list, std::nullopt, form, root).ok());
    CHECK(svc.addTask(list, root, form, step).ok());
    int impact = 0;
    CHECK(svc.deleteTask(root, true, impact).ok());
    CHECK(svc.restoreTask(root).ok());
    auto revision = svc.revision();
    auto purge = svc.purgeTask(root);
    CHECK(!purge.ok() && purge.error().code == "task.notDeleted");
    CHECK_EQ(svc.revision(), revision);
    auto snap = st.loadSnapshot();
    CHECK(snap.ok() && snap->findTask(root) && !snap->findTask(root)->removed());
    CHECK(snap.ok() && snap->findTask(step) && !snap->findTask(step)->removed());
}

static void test_m2_move_nudge() {
    TmpDir dir; SeqId ids; FixedClock clk(2000);
    Store st; CHECK(st.open(dir.p.string(), ids).ok());
    Services svc(st, ids, clk);
    auto snap = st.loadSnapshot();
    std::string L = snap->lists[0].id;
    std::string id, r1, r2;
    Services::TaskForm f;
    f.title = "r1"; CHECK(svc.addTask(L, std::nullopt, f, id).ok()); r1 = id;
    f.title = "s1"; CHECK(svc.addTask(L, r1, f, id).ok()); std::string s1 = id;
    f.title = "r2"; CHECK(svc.addTask(L, std::nullopt, f, id).ok()); r2 = id;
    auto cl = svc.createList("第二清单");
    CHECK(cl.ok());
    std::string L2 = cl->lists[1].id;
    // 跨清单移动: 步骤随行, 目标 max+1
    CHECK(svc.moveTask(r1, L2).ok());
    auto sn = st.loadSnapshot();
    const TaskRow* t = sn->findTask(r1);
    const TaskRow* ts = sn->findTask(s1);
    CHECK(t && t->listId == L2 && t->position == 0);
    CHECK(ts && ts->listId == L2);
    // 子任务不能单独移动
    auto mv = svc.moveTask(s1, L);
    CHECK(!mv.ok() && mv.error().code == "task.stepMove");
    // 归档清单拒绝作为目标
    CHECK(svc.archiveList(L2, true).ok());
    auto mv2 = svc.moveTask(r2, L2);
    CHECK(!mv2.ok() && mv2.error().code == "list.inactive");
    // 归档的当前清单自动切走
    sn = st.loadSnapshot();
    CHECK(sn->pref("activeListId") == L);
    CHECK(svc.archiveList(L2, false).ok());
    // r1 移回后追加到末位 (r2=0, r1=1); nudge 上移交换
    CHECK(svc.moveTask(r1, L).ok());
    sn = st.loadSnapshot();
    // 序号允许间隙: r2 保持 1, r1 追加 max+1=2
    CHECK(sn->findTask(r1)->position == 2 && sn->findTask(r2)->position == 1);
    CHECK(svc.nudgeTask(r1, -1).ok());
    sn = st.loadSnapshot();
    CHECK(sn->findTask(r1)->position == 1 && sn->findTask(r2)->position == 2);
    // 自动模式拒绝 nudge
    CHECK(svc.setSortMode(L, SortMode::Priority).ok());
    auto nd = svc.nudgeTask(r1, -1);
    CHECK(!nd.ok() && nd.error().code == "sort.auto");
    st.close();
}

static void test_m2_list_ops() {
    TmpDir dir; SeqId ids; FixedClock clk(3000);
    Store st; CHECK(st.open(dir.p.string(), ids).ok());
    Services svc(st, ids, clk);
    auto snap = st.loadSnapshot();
    std::string L = snap->lists[0].id;
    auto c2 = svc.createList("临时"); CHECK(c2.ok()); std::string L2 = c2->lists[1].id;
    int impact = 0;
    // 空清单删除需确认
    impact = -1;
    auto dl0 = svc.deleteList(L2, false, impact);
    CHECK(!dl0.ok() && dl0.error().code == kNeedConfirm && dl0.error().message == "0");
    CHECK_EQ(impact, 0);
    CHECK(svc.deleteList(L2, true, impact).ok());
    snap = st.loadSnapshot();
    CHECK(snap->findList(L2) && snap->findList(L2)->removed());
    // 最后一个活动清单不可归档/删除
    auto ar = svc.archiveList(L, true);
    CHECK(!ar.ok() && ar.error().code == "list.lastActive");
    auto dl2 = svc.deleteList(L, true, impact);
    CHECK(!dl2.ok() && dl2.error().code == "list.lastActive");
    // 重排: 三清单 A(0) B(1) C(2), B 上移 -> B(0) A(1)
    auto cb = svc.createList("B"); auto cc = svc.createList("C");
    std::string LB = cb->pref("activeListId"), LC = cc->pref("activeListId");
    CHECK(svc.reorderList(LB, -1).ok());
    snap = st.loadSnapshot();
    std::vector<const ListRow*> all;
    for (auto& l : snap->lists) if (!l.removed()) all.push_back(&l);
    std::stable_sort(all.begin(), all.end(), [](auto a, auto b){ return a->position < b->position; });
    CHECK(all[0]->id == LB && all[1]->id == L && all[2]->id == LC);
    st.close();
}

static void test_delete_nonempty_list_can_restore_all_original_rows() {
    TmpDir dir; SeqId ids; FixedClock clk(3000);
    Store st; CHECK(st.open(dir.p.string(), ids).ok());
    Services svc(st, ids, clk);
    auto keep = st.loadSnapshot()->pref("activeListId");
    auto created = svc.createList("delete me");
    CHECK(created.ok());
    if (!created.ok()) return;
    auto list = created->pref("activeListId");

    Services::TaskForm f; f.title = "task";
    std::string root, step, done, trash, other;
    CHECK(svc.addTask(list, std::nullopt, f, root).ok());
    CHECK(svc.addTask(list, root, f, step).ok());
    CHECK(svc.addTask(list, std::nullopt, f, done).ok());
    CHECK(svc.addTask(list, std::nullopt, f, trash).ok());
    CHECK(svc.addTask(keep, std::nullopt, f, other).ok());
    int impact = -1;
    CHECK(svc.setCompleted(done, true, false, impact).ok());
    CHECK(svc.deleteTask(trash, false, impact).ok());
    std::string e;
    CHECK(st.exec("INSERT INTO reminder_receipts SELECT id, 1, 'shown' FROM tasks", e));

    auto revision = svc.revision();
    auto preview = svc.deleteList(list, false, impact);
    CHECK(!preview.ok() && preview.error().code == kNeedConfirm && preview.error().message == "4");
    CHECK_EQ(impact, 4);
    CHECK_EQ(svc.revision(), revision);
    auto before = st.loadSnapshot();
    CHECK(before.ok() && before->findList(list) && before->tasks.size() == 5);
    CHECK(before.ok() && before->pref("activeListId") == list);

    auto removed = svc.deleteList(list, true, impact, impact);
    CHECK(removed.ok() && removed->findList(list) && removed->findList(list)->removed());
    CHECK_EQ(impact, 4);
    CHECK_EQ(svc.revision(), revision + 1);
    CHECK(removed.ok() && removed->tasks == before->tasks);
    CHECK(removed.ok() && removed->pref("activeListId") == keep);
    CHECK(!svc.restoreTask(trash).ok());
    CHECK(!svc.purgeTask(trash).ok());
    CHECK(!svc.editTask(root, f).ok());
    CHECK(!svc.moveTask(root, keep).ok());
    st.close();
    CHECK(st.open(dir.p.string(), ids).ok());
    auto restored = svc.restoreList(list);
    CHECK(restored.ok() && restored->findList(list)->active() && restored->tasks == before->tasks);
    CHECK(restored.ok() && restored->pref("activeListId") == keep);
    CHECK(!svc.purgeList(list).ok());
    CHECK(svc.deleteList(list, true, impact, 4).ok());
    auto purged = svc.purgeList(list);
    CHECK(purged.ok() && !purged->findList(list) && purged->tasks.size() == 1 && purged->findTask(other));
    auto receipt = st.prepare("SELECT task_id FROM reminder_receipts");
    CHECK(receipt.step(e) && receipt.colText(0) == other);
    CHECK(!receipt.step(e) && e.empty());
}

static void test_delete_list_rejects_stale_impact() {
    TmpDir dir; SeqId ids; FixedClock clk(3000);
    Store st; CHECK(st.open(dir.p.string(), ids).ok());
    Services svc(st, ids, clk);
    auto created = svc.createList("initially empty");
    CHECK(created.ok());
    if (!created.ok()) return;
    auto list = created->pref("activeListId");
    int shown = -1;
    auto preview = svc.deleteList(list, false, shown);
    CHECK(!preview.ok() && preview.error().code == kNeedConfirm);
    CHECK_EQ(shown, 0);

    Services::TaskForm f; f.title = "added after confirmation preview";
    std::string task;
    CHECK(svc.addTask(list, std::nullopt, f, task).ok());
    const auto revision = svc.revision();
    int impact = -1;
    auto stale = svc.deleteList(list, true, impact, shown);
    CHECK(!stale.ok() && stale.error().code == "list.confirmChanged");
    CHECK_EQ(impact, 1);
    CHECK_EQ(svc.revision(), revision);
    auto after = st.loadSnapshot();
    CHECK(after.ok() && after->findList(list) && after->findTask(task));
    CHECK(after.ok() && after->pref("activeListId") == list);
}

static void test_delete_list_rechecks_last_active_and_allows_archived_list_with_trash() {
    TmpDir dir; SeqId ids; FixedClock clk(3000);
    Store st; CHECK(st.open(dir.p.string(), ids).ok());
    Services svc(st, ids, clk);
    auto active = st.loadSnapshot()->pref("activeListId");
    auto created = svc.createList("second");
    CHECK(created.ok());
    if (!created.ok()) return;
    auto archived = created->pref("activeListId");
    Services::TaskForm f; f.title = "task";
    std::string keep, trash;
    CHECK(svc.addTask(active, std::nullopt, f, keep).ok());
    CHECK(svc.addTask(archived, std::nullopt, f, trash).ok());
    int impact = 0;
    CHECK(svc.deleteTask(trash, false, impact).ok());
    auto preview = svc.deleteList(active, false, impact);
    CHECK(!preview.ok() && preview.error().code == kNeedConfirm && impact == 1);
    CHECK(svc.archiveList(archived, true).ok());

    const auto revision = svc.revision();
    auto blocked = svc.deleteList(active, true, impact, 1);
    CHECK(!blocked.ok() && blocked.error().code == "list.lastActive");
    CHECK_EQ(svc.revision(), revision);
    auto stored = st.loadSnapshot();
    CHECK(stored.ok() && stored->findList(active) && stored->findTask(keep));

    auto trashPreview = svc.deleteList(archived, false, impact);
    CHECK(!trashPreview.ok() && trashPreview.error().code == kNeedConfirm && impact == 1);
    auto removed = svc.deleteList(archived, true, impact, 1);
    CHECK(removed.ok() && removed->findList(archived)->removed() && removed->findTask(trash)->removed());
    CHECK(removed.ok() && removed->pref("activeListId") == active && removed->findTask(keep));
    auto missing = svc.deleteList(archived, true, impact, 1);
    CHECK(!missing.ok() && missing.error().code == "list.deleted" && impact == 0);
    auto restored = svc.restoreList(archived);
    CHECK(restored.ok() && !restored->findList(archived)->removed() && !restored->findList(archived)->active());
    CHECK(restored.ok() && restored->findTask(trash)->removed());
}

static void test_list_removal_rolls_back_if_active_selection_fails() {
    for (bool archive : {true, false}) {
        TmpDir dir; SeqId ids; FixedClock clk(1000);
        Store st; CHECK(st.open(dir.p.string(), ids).ok());
        Services svc(st, ids, clk);
        auto created = svc.createList("second");
        CHECK(created.ok());
        auto list = created->pref("activeListId");
        Services::TaskForm f; f.title = "task";
        std::string root, step;
        CHECK(svc.addTask(list, std::nullopt, f, root).ok());
        CHECK(svc.addTask(list, root, f, step).ok());
        std::string e;
        CHECK(st.exec("INSERT INTO reminder_receipts SELECT id, 1, 'shown' FROM tasks", e));
        CHECK(st.exec("CREATE TRIGGER fail_selection BEFORE UPDATE ON preferences "
                      "WHEN NEW.key='activeListId' BEGIN SELECT RAISE(ABORT,'failed'); END", e));
        const auto revision = svc.revision();
        int impact = 0;
        auto result = archive ? svc.archiveList(list, true) : svc.deleteList(list, true, impact, 2);
        CHECK(!result.ok() && result.error().code == "db.pref");
        CHECK_EQ(svc.revision(), revision);
        auto after = st.loadSnapshot();
        CHECK(after.ok() && after->findList(list) && after->findList(list)->active());
        CHECK(after.ok() && after->pref("activeListId") == list);
        CHECK(after.ok() && after->findTask(root) && after->findTask(step));
        auto receipts = st.prepare("SELECT count(*) FROM reminder_receipts");
        CHECK(receipts.step(e) && receipts.colInt(0) == 2);
    }
}

static void test_list_removal_selects_fallback_at_max_position() {
    for (bool archive : {true, false}) {
        TmpDir dir; SeqId ids; FixedClock clk(1000);
        Store st; CHECK(st.open(dir.p.string(), ids).ok());
        Services svc(st, ids, clk);
        auto first = st.loadSnapshot()->pref("activeListId");
        auto created = svc.createList("second");
        CHECK(created.ok());
        auto list = created->pref("activeListId");
        std::string e;
        CHECK(st.exec("UPDATE lists SET position=2147483647 WHERE position=0", e));
        int impact = 0;
        auto result = archive ? svc.archiveList(list, true) : svc.deleteList(list, true, impact);
        CHECK(result.ok() && result->pref("activeListId") == first);
    }
}

static void test_recycle_migrates_existing_v1_without_losing_records() {
    TmpDir dir; SeqId ids; FixedClock clk(1000);
    Store st;
    if (!st.open(dir.p.string(), ids).ok()) { CHECK(false); return; }
    const auto active = st.cached().pref("activeListId");
    Services svc(st, ids, clk);
    Services::TaskForm form; form.title = "existing task";
    std::string task;
    CHECK(svc.addTask(active, std::nullopt, form, task).ok());
    int impact = 0;
    CHECK(svc.deleteTask(task, false, impact).ok());
    auto before = st.loadSnapshot();
    CHECK(before.ok());
    std::string e;
    CHECK(st.exec("ALTER TABLE lists DROP COLUMN deleted_at; PRAGMA user_version=1", e));
    const auto path = st.path();
    st.close();
    { std::ofstream blocker(dir.p / "Backups"); blocker << "not a directory"; }
    auto blocked = st.open(dir.p.string(), ids);
    CHECK(!blocked.ok() && blocked.error().kind == ErrKind::BackupFailed && !st.isOpen());
    {
        Db old;
        CHECK(old.open(path, SQLITE_OPEN_READONLY, e));
        CHECK(old.queryOneInt("PRAGMA user_version") == 1);
        CHECK(!old.queryOneInt("SELECT deleted_at FROM lists"));
    }
    std::filesystem::remove(dir.p / "Backups");
    auto opened = st.open(dir.p.string(), ids);
    CHECK(opened.ok());
    if (!opened.ok()) return;
    const auto& snap = st.cached();
    CHECK(snap.pref("activeListId") == active && snap.findList(active) && !snap.findList(active)->removed());
    CHECK(before.ok() && snap.tasks == before->tasks);
    auto version = st.prepare("PRAGMA user_version");
    CHECK(version.step(e) && version.colInt(0) == kDbVersion);
    bool checked = false;
    for (const auto& f : std::filesystem::directory_iterator(dir.p / "Backups")) {
        Db backup;
        CHECK(backup.open(f.path().string(), SQLITE_OPEN_READONLY, e));
        CHECK(backup.queryOneInt("PRAGMA user_version") == 1);
        CHECK(backup.queryOneInt("SELECT count(*) FROM tasks") == 1);
        checked = true;
    }
    CHECK(checked);
}

static void test_recycle_cleanup_waits_for_retention_and_keeps_a_valid_backup() {
    constexpr int64_t day = 86400000;
    TmpDir dir; SeqId ids; FixedClock clk(40 * day);
    Store st;
    if (!st.open(dir.p.string(), ids).ok()) { CHECK(false); return; }
    Services svc(st, ids, clk);
    const auto keep = st.cached().pref("activeListId");
    auto created = svc.createList("expired list");
    if (!created.ok()) { CHECK(false); return; }
    const auto list = created->pref("activeListId");
    Services::TaskForm form; form.title = "task";
    std::string contained, group, step, live;
    CHECK(svc.addTask(list, std::nullopt, form, contained).ok());
    CHECK(svc.addTask(keep, std::nullopt, form, group).ok());
    CHECK(svc.addTask(keep, group, form, step).ok());
    CHECK(svc.addTask(keep, std::nullopt, form, live).ok());
    int impact = 0;
    CHECK(svc.deleteList(list, true, impact).ok());
    CHECK(svc.deleteTask(group, true, impact).ok());
    auto rev = svc.revision();
    clk.ms += 30 * day - 1;
    auto before = svc.cleanupTrash();
    CHECK(before.ok() && !before->has_value() && svc.revision() == rev);
    CHECK(!std::filesystem::exists(dir.p / "Backups"));
    ++clk.ms;
    auto result = svc.cleanupTrash();
    CHECK(result.ok() && result->has_value());
    if (!result.ok() || !result->has_value()) return;
    const auto& snap = result->value();
    CHECK(!snap.findList(list) && !snap.findTask(contained));
    CHECK(!snap.findTask(group) && !snap.findTask(step) && snap.findTask(live));
    CHECK_EQ(svc.revision(), rev + 1);
    std::string e;
    auto fk = st.prepare("PRAGMA foreign_key_check");
    CHECK(!fk.step(e) && e.empty());
    bool checked = false;
    for (const auto& f : std::filesystem::directory_iterator(dir.p / "Backups")) {
        Db backup;
        if (!backup.open(f.path().string(), SQLITE_OPEN_READONLY, e)) { CHECK(false); continue; }
        CHECK(backup.queryOneText("PRAGMA integrity_check") == "ok");
        CHECK(backup.queryOneInt("SELECT count(*) FROM tasks") == 4);
        checked = true;
    }
    CHECK(checked);
}

static void test_recycle_cleanup_preserves_younger_children_and_removed_list_contents() {
    constexpr int64_t day = 86400000;
    TmpDir dir; SeqId ids; FixedClock clk(1);
    Store st;
    if (!st.open(dir.p.string(), ids).ok()) { CHECK(false); return; }
    Services svc(st, ids, clk);
    const auto keep = st.cached().pref("activeListId");
    const auto list = svc.createList("recent list")->pref("activeListId");
    Services::TaskForm form; form.title = "task";
    std::string contained, group, step;
    CHECK(svc.addTask(list, std::nullopt, form, contained).ok());
    CHECK(svc.addTask(keep, std::nullopt, form, group).ok());
    CHECK(svc.addTask(keep, group, form, step).ok());
    int impact = 0;
    CHECK(svc.deleteTask(contained, false, impact).ok());
    clk.ms += day;
    CHECK(svc.deleteTask(step, false, impact).ok());
    CHECK(svc.deleteList(list, true, impact).ok());
    // 时间回拨：父任务比之前单独删除的子项先到期。
    clk.ms -= day;
    CHECK(svc.deleteTask(group, false, impact).ok());
    clk.ms += 30 * day;
    auto first = svc.cleanupTrash();
    CHECK(first.ok() && !first->has_value());
    CHECK(st.cached().findTask(group) && st.cached().findTask(step));
    CHECK(st.cached().findList(list) && st.cached().findTask(contained));
    clk.ms += day;
    auto second = svc.cleanupTrash();
    CHECK(second.ok() && second->has_value());
    CHECK(!st.cached().findTask(group) && !st.cached().findTask(step));
    CHECK(!st.cached().findList(list) && !st.cached().findTask(contained));
}

static void test_custom_retention_rolls_back_if_backup_cannot_be_created() {
    constexpr int64_t day = 86400000;
    TmpDir dir; SeqId ids; FixedClock clk(day);
    Store st;
    if (!st.open(dir.p.string(), ids).ok()) { CHECK(false); return; }
    Services svc(st, ids, clk);
    auto created = svc.createList("old list");
    if (!created.ok()) { CHECK(false); return; }
    const auto list = created->pref("activeListId");
    int impact = 0;
    CHECK(svc.deleteList(list, true, impact).ok());
    CHECK(svc.setTrashRetentionDays(0).ok());
    clk.ms += 90 * day;
    auto unlimited = svc.cleanupTrash();
    CHECK(unlimited.ok() && !unlimited->has_value());
    CHECK(!svc.setTrashRetentionDays(-1).ok());
    { std::ofstream blocker(dir.p / "Backups"); blocker << "not a directory"; }
    auto failed = svc.setTrashRetentionDays(7);
    CHECK(!failed.ok() && failed.error().kind == ErrKind::BackupFailed);
    auto unchanged = st.loadSnapshot();
    CHECK(unchanged.ok() && trashRetentionDays(*unchanged) == 0 && unchanged->findList(list));
    std::filesystem::remove(dir.p / "Backups");
    auto saved = svc.setTrashRetentionDays(7);
    CHECK(saved.ok() && trashRetentionDays(*saved) == 7 && !saved->findList(list));
    st.close();
    CHECK(st.open(dir.p.string(), ids).ok() && trashRetentionDays(st.cached()) == 7);
}

static void test_m2_sort_undo() {
    TmpDir dir; SeqId ids; FixedClock clk(4000);
    Store st; CHECK(st.open(dir.p.string(), ids).ok());
    Services svc(st, ids, clk);
    auto snap = st.loadSnapshot();
    std::string L = snap->lists[0].id;
    std::vector<std::string> ids2;
    std::string fid;
    Services::TaskForm f;
    f.title = "低优先"; f.priority = 0; f.dueAt = 9000; CHECK(svc.addTask(L, std::nullopt, f, fid).ok()); ids2.push_back(fid);
    f.title = "高优先"; f.priority = 2; f.dueAt = 7000; CHECK(svc.addTask(L, std::nullopt, f, fid).ok()); ids2.push_back(fid);
    f.title = "无期限普通"; f.priority = 1; f.dueAt = std::nullopt; CHECK(svc.addTask(L, std::nullopt, f, fid).ok()); ids2.push_back(fid);
    std::vector<const TaskRow*> all;
    auto sn = st.loadSnapshot();
    for (auto& x : sn->tasks) all.push_back(&x);
    const ListRow* lr = sn->findList(L);
    // 手动: 创建顺序
    auto ord = orderedPendingRoots(*lr, std::span<const TaskRow* const>(all));
    CHECK(ord.size() == 3 && ord[0]->id == ids2[0]);
    // 优先级: 高优先 第一
    CHECK(svc.setSortMode(L, SortMode::Priority).ok());
    sn = st.loadSnapshot(); all.clear();
    for (auto& x : sn->tasks) all.push_back(&x);
    lr = sn->findList(L);
    ord = orderedPendingRoots(*lr, std::span<const TaskRow* const>(all));
    CHECK(ord[0]->id == ids2[1] && ord[2]->id == ids2[0]);
    // 期限: 最早 7000 第一, 无期限最后
    CHECK(svc.setSortMode(L, SortMode::Due).ok());
    sn = st.loadSnapshot(); all.clear();
    for (auto& x : sn->tasks) all.push_back(&x);
    lr = sn->findList(L);
    ord = orderedPendingRoots(*lr, std::span<const TaskRow* const>(all));
    CHECK(ord[0]->id == ids2[1] && ord.back()->id == ids2[2]);
    // 撤销勾选: 缓存写前组状态 -> undoToggle 恢复
    int impact = 0;
    CompletionUndo undo;
    CHECK(svc.setCompleted(ids2[1], true, true, impact, &undo).ok());
    sn = st.loadSnapshot();
    CHECK(sn->findTask(ids2[1])->done());
    CHECK(svc.undoToggle(undo).ok());
    sn = st.loadSnapshot();
    CHECK(!sn->findTask(ids2[1])->done());
    auto u2 = svc.undoToggle(undo);  // 已恢复的快照与操作后状态不同，不可再次消费。
    CHECK(!u2.ok() && u2.error().code == "undo.changed");
    st.close();
}

static void test_undo_rejects_edited_group() {
    TmpDir dir; SeqId ids; FixedClock clk(4000);
    Store st; CHECK(st.open(dir.p.string(), ids).ok());
    Services svc(st, ids, clk);
    auto snap = st.loadSnapshot();
    if (!snap.ok()) return;
    auto list = snap->lists.front().id;
    std::string root, step;
    Services::TaskForm f; f.title = "主任务";
    CHECK(svc.addTask(list, std::nullopt, f, root).ok());
    f.title = "步骤";
    auto initial = svc.addTask(list, root, f, step);
    CHECK(initial.ok());
    if (!initial.ok()) return;
    int impact = 0;
    CompletionUndo undo;
    auto completed = svc.setCompleted(root, true, true, impact, &undo);
    CHECK(completed.ok());
    f.title = "已修改的步骤";
    CHECK(svc.editTask(step, f).ok());  // 同一毫秒，不能只看 updatedAt。
    auto result = svc.undoToggle(undo);
    CHECK(!result.ok() && result.error().code == "undo.changed");
    auto after = st.loadSnapshot();
    CHECK(after.ok() && after->findTask(root)->done() && after->findTask(step)->done());
    CHECK(after.ok() && after->findTask(step)->title == f.title);
}

static void test_undo_restores_exact_completion_times() {
    TmpDir dir; SeqId ids; FixedClock clk(1000);
    Store st; auto open = st.open(dir.p.string(), ids); CHECK(open.ok());
    if (!open.ok()) return;
    Services svc(st, ids, clk);
    auto snap = st.loadSnapshot();
    if (!snap.ok()) return;
    auto list = snap->lists.front().id;
    std::string root, done, pending, trashed;
    Services::TaskForm f; f.title = "任务";
    CHECK(svc.addTask(list, {}, f, root).ok());
    CHECK(svc.addTask(list, root, f, done).ok());
    CHECK(svc.addTask(list, root, f, pending).ok());
    CHECK(svc.addTask(list, root, f, trashed).ok());
    int impact = 0;
    CHECK(svc.deleteTask(trashed, false, impact).ok());
    clk.ms = 2000;
    CHECK(svc.setCompleted(done, true, false, impact).ok());
    clk.ms = 3000;
    CompletionUndo undo;
    auto completed = svc.setCompleted(root, true, true, impact, &undo);
    CHECK(completed.ok());
    if (!completed.ok()) return;
    clk.ms = 4000;
    auto result = svc.undoToggle(undo);
    CHECK(result.ok());
    if (!result.ok()) return;
    CHECK(!result->findTask(root)->done() && !result->findTask(pending)->done());
    CHECK_EQ(result->findTask(done)->completedAt, 2000);
    CHECK_EQ(result->findTask(done)->updatedAt, 2000);
    CHECK(*result->findTask(trashed) == *completed->findTask(trashed));
}

int main() {
    RUN(test_undo_rejects_edited_group);
    RUN(test_undo_restores_exact_completion_times);
    RUN(test_fresh_create_and_persist);
    RUN(test_services_roundtrip_utf8);
    RUN(test_fault_injection_rollback);
    RUN(test_reject_foreign_db);
    RUN(test_reject_higher_version);
    RUN(test_busy_commit_keeps_committed_cache);
    RUN(test_snapshot_read_failure_rolls_back_write);
    RUN(test_reject_empty_file_and_bad_dir);
    RUN(test_position_rules);
    RUN(test_append_compacts_list_positions_at_limit);
    RUN(test_move_compacts_target_positions_at_limit);
    RUN(test_append_compacts_only_matching_steps);
    RUN(test_m2_trash);
    RUN(test_reopening_pending_root_preserves_completed_steps);
    RUN(test_restore_completed_step_completes_parent);
    RUN(test_purge_rejects_live_task_group);
    RUN(test_m2_move_nudge);
    RUN(test_m2_list_ops);
    RUN(test_delete_nonempty_list_can_restore_all_original_rows);
    RUN(test_delete_list_rejects_stale_impact);
    RUN(test_delete_list_rechecks_last_active_and_allows_archived_list_with_trash);
    RUN(test_recycle_migrates_existing_v1_without_losing_records);
    RUN(test_recycle_cleanup_waits_for_retention_and_keeps_a_valid_backup);
    RUN(test_recycle_cleanup_preserves_younger_children_and_removed_list_contents);
    RUN(test_custom_retention_rolls_back_if_backup_cannot_be_created);
    RUN(test_list_removal_rolls_back_if_active_selection_fails);
    RUN(test_list_removal_selects_fallback_at_max_position);
    RUN(test_m2_sort_undo);
    return report("storage");
}
