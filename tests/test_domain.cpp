#include "../src/domain/et_unicode.hpp"
#include "../src/domain/et_rules.hpp"
#include "test_util.hpp"
#include "nfc_vectors.hpp"
#include <string>

using namespace et;

static void test_utf8_strict() {
    std::vector<uint32_t> cps;
    CHECK(utf8Decode("Hello你好", cps));
    CHECK_EQ(scalarCount("Hello你好"), (size_t)7);
    // 过长编码
    CHECK(!utf8Decode(std::string("\xc0\x80"), cps));
    // 代理区
    CHECK(!utf8Decode(std::string("\xed\xa0\x80"), cps));
    // 截断
    CHECK(!utf8Decode(std::string("\xe4\xbd"), cps));
    // 超过 U+10FFFF
    CHECK(!utf8Decode(std::string("\xf4\x90\x80\x80"), cps));
    // U+0000 可解码
    CHECK(utf8Decode(std::string("a\0b", 3), cps));
    CHECK_EQ(cps.size(), (size_t)3);
}

static void test_nfc_vectors() {
    int bad = 0;
    for (size_t i = 0; i < kNfcCaseCount; i++) {
        std::string got = nfc(kNfcCases[i].in);
        if (got != kNfcCases[i].want) {
            if (bad < 5)
                std::printf("NFC mismatch: in=[%s] want=[%s] got=[%s]\n",
                            kNfcCases[i].in, kNfcCases[i].want, got.c_str());
            bad++;
        }
    }
    CHECK_EQ(bad, 0);
    // 幂等
    CHECK(nfc("实验室") == "实验室");
    CHECK(nfc(nfc("e\u0301\u0301")) == nfc("e\u0301\u0301"));
    // 预组合 + 分解混合
    CHECK(nfc("\xc3\xa9" "e\xcc\x81") == "\xc3\xa9" "\xc3\xa9");  // é + e+́ -> é é
}

static void test_trim_and_controls() {
    CHECK_EQ(trimUnicode(" \t 实验室 \n"), std::string("实验室"));
    CHECK_EQ(trimUnicode("\xe3\x80\x80" "abc"), std::string("abc"));  // 全角空格 U+3000
    CHECK_EQ(trimUnicode("\xc2\xa0x"), std::string("x"));          // NBSP
    CHECK(hasControlOrLineBreak("a\nb"));
    CHECK(hasControlOrLineBreak(std::string("a\x01" "b")));
    CHECK(!hasControlOrLineBreak("正常文本"));
    CHECK(!hasNewline("正常文本"));
    CHECK(hasNewline(std::string("a\xe2\x80\xa8" "b")));  // U+2028
}

static std::string repeatCp(char32_t cp, int n) {
    std::string s;
    for (int i = 0; i < n; i++) utf8EncodeCp((uint32_t)cp, s);
    return s;
}

static void test_name_validation() {
    auto r = validateListName(" 实验室 ");
    CHECK(r.ok());
    if (r.ok()) CHECK_EQ(r.value(), std::string("实验室"));
    CHECK(!validateListName("   ").ok());                       // 空
    CHECK(!validateListName("a\nb").ok());                      // 换行
    CHECK(!validateListName(repeatCp(U'字', 31)).ok());         // 31 字
    CHECK(validateListName(repeatCp(U'字', 30)).ok());          // 30 字通过
    CHECK(!validateTaskTitle(repeatCp(U'题', 121)).ok());
    CHECK(validateTaskTitle(repeatCp(U'题', 120)).ok());
    CHECK(!validateNotes(repeatCp(U'注', 10001)).ok());
    CHECK(validateNotes("多行\n备注可以换行").ok());
    // NFC 后长度按标量计: 组合序列 e+́ 是 2 标量
    CHECK_EQ(scalarCount("e\xcc\x81"), (size_t)2);
    auto rn = validateListName("e\xcc\x81");
    CHECK(rn.ok());
    if (rn.ok()) CHECK_EQ(rn.value(), std::string("\xc3\xa9"));  // 合成后 1 字符
}

static void test_uuid() {
    CHECK(isValidUuid("00000001-1000-4000-8000-000000000001"));
    CHECK(!isValidUuid("00000001-1000-4000-8000-00000000000"));   // 短
    CHECK(!isValidUuid("00000001-1000-4000-8000-00000000000G"));  // 非 hex
    CHECK(!isValidUuid("0000000110004000 800000000000001"));
}

// ---------- 规则测试 ----------
static TaskRow mkTask(std::string id, std::string list, int pos, bool done = false,
                      std::optional<std::string> parent = {}, std::optional<int64_t> due = {},
                      int prio = 1, std::optional<int64_t> deleted = {}) {
    TaskRow t;
    t.id = std::move(id); t.listId = std::move(list); t.parentId = std::move(parent);
    t.title = t.id;
    t.position = pos; t.priority = prio; t.dueAt = due;
    t.completedAt = done ? std::optional<int64_t>(900) : std::nullopt;
    t.deletedAt = deleted;
    t.createdAt = 1; t.updatedAt = 1;
    return t;
}

static void test_progress() {
    std::vector<TaskRow> v = {
        mkTask("s1", "L", 0, true, "r"),
        mkTask("s2", "L", 1, false, "r"),
        mkTask("s3", "L", 2, false, "r", {}, 1, 500),  // 已删除
    };
    std::vector<const TaskRow*> all;
    for (auto& t : v) all.push_back(&t);
    auto steps = childrenOf("r", all);
    auto p = computeProgress(steps);
    CHECK_EQ(p.done, 1);
    CHECK_EQ(p.total, 2);   // 删除项不计分母
}

static void test_sort_keys() {
    // B01 场景: A 低优先周五截止有子项周三到期; B 高优先周四; C 普通无期限
    std::vector<TaskRow> v = {
        mkTask("A", "L", 0, false, {}, 5000, 0),
        mkTask("As", "L", 0, false, "A", 3000),
        mkTask("B", "L", 1, false, {}, 4000, 2),
        mkTask("C", "L", 2, false, {}, std::nullopt, 1),
    };
    std::vector<const TaskRow*> all;
    for (auto& t : v) all.push_back(&t);
    ListRow l; l.id = "L"; l.name = "x"; l.sortMode = SortMode::Manual;
    auto m = orderedPendingRoots(l, all);
    CHECK_EQ(std::string(m[0]->id), std::string("A"));
    CHECK_EQ(std::string(m[1]->id), std::string("B"));
    CHECK_EQ(std::string(m[2]->id), std::string("C"));
    l.sortMode = SortMode::Priority;
    auto p = orderedPendingRoots(l, all);
    CHECK_EQ(std::string(p[0]->id), std::string("B"));
    CHECK_EQ(std::string(p[1]->id), std::string("C"));
    CHECK_EQ(std::string(p[2]->id), std::string("A"));
    l.sortMode = SortMode::Due;
    auto d = orderedPendingRoots(l, all);
    CHECK_EQ(std::string(d[0]->id), std::string("A"));  // effectiveDue=3000 (步骤)
    CHECK_EQ(std::string(d[1]->id), std::string("B"));
    CHECK_EQ(std::string(d[2]->id), std::string("C"));
    // 完成 A 的到期步骤后: A 有效期限变 5000 -> 顺序 B/A/C
    v[1].completedAt = 900;
    d = orderedPendingRoots(l, all);
    CHECK_EQ(std::string(d[0]->id), std::string("B"));
    CHECK_EQ(std::string(d[1]->id), std::string("A"));
    CHECK_EQ(std::string(d[2]->id), std::string("C"));
}

static void test_strip() {
    DbSnapshot snap;
    ListRow l1; l1.id = "L1"; l1.name = "实验室"; l1.position = 0;
    ListRow l2; l2.id = "L2"; l2.name = "生活"; l2.position = 1;
    snap.lists = {l1, l2};
    snap.tasks = {
        mkTask("t1", "L1", 0, false, {}, 8000, 2),
        mkTask("t2", "L1", 1, false, {}),
        mkTask("t3", "L2", 0, false, {}),
    };
    auto m = buildStrip(snap, "L1", false);
    CHECK(m.state == StripModel::State::HasTask);
    CHECK_EQ(m.title, std::string("t1"));
    CHECK_EQ(m.otherPendingCount, 1);
    // 清空 L1 后: 显示其他清单待办数
    snap.tasks[0].completedAt = 900; snap.tasks[1].completedAt = 900;
    m = buildStrip(snap, "L1", false);
    CHECK(m.state == StripModel::State::ListEmpty);
    CHECK_EQ(m.otherPendingCount, 1);
    // 全部完成
    snap.tasks[2].completedAt = 900;
    m = buildStrip(snap, "L1", false);
    CHECK_EQ(m.otherPendingCount, 0);
}

static void test_resolve_active() {
    DbSnapshot snap;
    ListRow a; a.id = "A"; a.position = 1;
    ListRow b; b.id = "B"; b.position = 0;
    ListRow c; c.id = "C"; c.position = 2; c.archivedAt = 10;
    snap.lists = {a, b, c};
    CHECK_EQ(resolveActiveList(snap, "A"), std::string("A"));
    CHECK_EQ(resolveActiveList(snap, "nope"), std::string("B"));  // 回退 position 第一
    CHECK_EQ(resolveActiveList(snap, "C"), std::string("B"));     // 归档不可用
}

static void test_completion_consistency() {
    DbSnapshot snap;
    ListRow l; l.id = "L"; l.position = 0;
    snap.lists = {l};
    snap.tasks = {
        mkTask("r", "L", 0, true, {}),          // 父已完成
        mkTask("s", "L", 0, false, "r"),        // 步骤未完成 -> 不一致
    };
    auto r = checkCompletionConsistency(snap);
    CHECK(!r.ok());
    snap.tasks[1].completedAt = 900;
    CHECK(checkCompletionConsistency(snap).ok());
    // 无步骤的父可独立完成
    DbSnapshot s2;
    s2.lists = {l};
    s2.tasks = {mkTask("solo", "L", 0, true, {})};
    CHECK(checkCompletionConsistency(s2).ok());
}

int main() {
    RUN(test_utf8_strict);
    RUN(test_nfc_vectors);
    RUN(test_trim_and_controls);
    RUN(test_name_validation);
    RUN(test_uuid);
    RUN(test_progress);
    RUN(test_sort_keys);
    RUN(test_strip);
    RUN(test_resolve_active);
    RUN(test_completion_consistency);
    return report("domain");
}
