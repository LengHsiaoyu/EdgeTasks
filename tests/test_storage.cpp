#include "../src/storage/et_store.hpp"
#include "../src/application/et_services.hpp"
#include "../src/domain/et_rules.hpp"
#include "sqlite3.h"
#include "test_util.hpp"
#include <cstdio>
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

int main() {
    RUN(test_fresh_create_and_persist);
    RUN(test_services_roundtrip_utf8);
    RUN(test_fault_injection_rollback);
    RUN(test_reject_foreign_db);
    RUN(test_reject_higher_version);
    RUN(test_reject_empty_file_and_bad_dir);
    RUN(test_position_rules);
    return report("storage");
}
