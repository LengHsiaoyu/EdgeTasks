#include "../src/application/et_markdown.hpp"
#include "../src/application/et_services.hpp"
#include "../src/domain/et_rules.hpp"
#include "test_util.hpp"
#include <algorithm>
#include <filesystem>
#include <random>
#include <tuple>

using namespace et;

namespace {

struct ImportIds : IdGenerator {
    unsigned n = 0;
    std::string newId() override {
        char buf[40];
        std::snprintf(buf, sizeof buf, "%08x-1000-4000-8000-000000000000", ++n);
        return buf;
    }
};

struct ImportDb {
    std::filesystem::path dir;
    ImportIds ids;
    FixedClock clock{5000};
    Store store;
    Services services{store, ids, clock};

    explicit ImportDb(FaultInjector* fault = nullptr) {
        std::random_device random;
        dir = std::filesystem::temp_directory_path() /
              ("edgetasks-markdown-" + std::to_string(random()) + "-" + std::to_string(random()));
        std::filesystem::create_directory(dir);
        CHECK(store.open(dir.string(), ids, fault).ok());
    }
    ~ImportDb() {
        store.close();
        std::error_code ec;
        std::filesystem::remove_all(dir, ec);
    }
};

const TaskRow* findByTitle(const DbSnapshot& snap, std::string_view title) {
    const auto it = std::find_if(snap.tasks.begin(), snap.tasks.end(),
                                 [&](const TaskRow& task) { return task.title == title; });
    return it == snap.tasks.end() ? nullptr : &*it;
}

}  // namespace

static void test_parse_two_levels() {
    auto result = parseMarkdownTasks("\xef\xbb\xbf" "- [ ]  Cafe\xcc\x81  \r\n"
                                     "  - [ ] 第一步\r\n\r\n"
                                     "- [ ] 下一项");
    CHECK(result.ok());
    if (!result.ok()) return;
    CHECK_EQ(result->size(), 3u);
    if (result->size() != 3) return;
    const auto& [root, child, next] = std::tie((*result)[0], (*result)[1], (*result)[2]);
    CHECK_EQ(root.title, "Café");
    CHECK(!root.parent);
    CHECK(root.due.empty() && !root.dueAt);
    CHECK_EQ(root.priority, 1);
    CHECK_EQ(root.line, 1u);
    CHECK_EQ(child.title, "第一步");
    CHECK(child.parent == 0u);
    CHECK_EQ(child.line, 2u);
    CHECK_EQ(next.title, "下一项");
    CHECK(!next.parent);
    CHECK_EQ(next.line, 4u);
}

static void test_template_and_fields() {
    const auto sample = parseMarkdownTasks(markdownTemplate());
    CHECK(sample.ok() && sample->size() >= 2);
    if (sample.ok() && sample->size() >= 2) {
        CHECK_EQ((*sample)[1].parent, 0u);
        CHECK(!(*sample)[0].due.empty());
    }

    auto result = parseMarkdownTasks("- [ ] 根\n  - 日期: 2028-02-29\n  - 优先级: 高\n"
                                     "  - [ ] 步骤\n    - 优先级: 低\n    - 日期: 2026-12-31 18:00\n"
                                     "- [ ] 另一组\n  - 优先级: 普通\n  - [ ] 子项");
    CHECK(result.ok());
    if (!result.ok()) return;
    CHECK_EQ(result->size(), 4u);
    if (result->size() != 4) return;
    CHECK_EQ((*result)[0].due, "2028-02-29");
    CHECK_EQ((*result)[0].priority, 2);
    CHECK_EQ((*result)[1].due, "2026-12-31 18:00");
    CHECK_EQ((*result)[1].priority, 0);
    CHECK(!(*result)[1].dueAt);
    CHECK_EQ((*result)[2].priority, 1);
    CHECK_EQ((*result)[3].parent, 2u);
    auto canonical = parseMarkdownTasks("- [ ] 根\n  - 优先级: 中");
    CHECK(canonical.ok() && canonical->front().priority==1);
}

static void test_rejects_invalid_documents() {
    const struct { std::string text; const char* code; int line; } cases[] = {
        {"\r\n \t\n", "markdown.empty", 0},
        {"\n  - [ ] 孤儿", "markdown.parent", 2},
        {"- [ ] 根\n  - [ ] 子\n    - [ ] 孙", "markdown.syntax", 3},
        {"- [ ] 根\n\t- [ ] 步骤", "markdown.syntax", 2},
        {"- [x] 完成", "markdown.syntax", 1},
        {"- [ ] ", "title.empty", 1},
        {"- [ ] " + std::string(121, 'a'), "title.toolong", 1},
        {"- [ ] 根\n  - [ ] 子\n  - 日期: 2026-12-31", "markdown.syntax", 3},
        {"- [ ] 根\n  - 日期: 2026-02-29", "markdown.due", 2},
        {"- [ ] 根\n  - 日期: 2026-12-31 24:00", "markdown.due", 2},
        {"- [ ] 根\n  - 日期: 2026-12-31 18:60", "markdown.due", 2},
        {"- [ ] 根\n  - 日期: 2026-1-01", "markdown.due", 2},
        {"- [ ] 根\n  - 日期: 2026-01-01Z", "markdown.due", 2},
        {"- [ ] 根\n  - 日期: ", "markdown.due", 2},
        {"- [ ] 根\n  - 日期: 2026-01-01\n  - 日期: 2026-02-01", "markdown.duplicate", 3},
        {"- [ ] 根\n  - 优先级: 普通\n  - 优先级: 良", "markdown.duplicate", 3},
        {"- [ ] 根\n  - 优先级: 特高", "markdown.priority", 2},
    };
    for (const auto& test : cases) {
        auto result = parseMarkdownTasks(test.text);
        CHECK(!result.ok());
        if (!result.ok()) {
            CHECK_EQ(result.error().code, test.code);
            if (test.line) CHECK(result.error().message.starts_with("第 " + std::to_string(test.line) + " 行："));
        }
    }
    CHECK(!parseMarkdownTasks("- [ ] \xf0\x9f\x98").ok());
    CHECK(!parseMarkdownTasks(std::string_view("- [ ] a\0b", 9)).ok());
}

static void test_import_appends_in_order() {
    ImportDb db;
    if (!db.store.isOpen()) return;
    const std::string inbox = db.store.cached().pref("activeListId");
    std::string existing;
    Services::TaskForm form;
    form.title = "已有";
    CHECK(db.services.addTask(inbox, std::nullopt, form, existing).ok());
    auto other = db.services.createList("其他");
    CHECK(other.ok());
    if (!other.ok()) return;
    const auto prefs = other->prefs;
    const auto revision = db.services.revision();

    auto parsed = parseMarkdownTasks("- [ ] 主项\n  - 日期: 2026-12-31\n"
                                     "  - [ ] 步骤一\n    - 优先级: 高\n"
                                     "  - [ ] 步骤二\n- [ ] 下一项");
    CHECK(parsed.ok());
    if (!parsed.ok()) return;
    (*parsed)[0].dueAt = 1798732799999;
    auto imported = db.services.importMarkdownTasks(inbox, *parsed);
    CHECK(imported.ok());
    if (!imported.ok()) return;
    CHECK_EQ(imported->tasks.size(), 5u);
    CHECK_EQ(db.services.revision(), revision + 1);
    CHECK_EQ(imported->prefs, prefs);
    const auto* root = findByTitle(*imported, "主项");
    const auto* next = findByTitle(*imported, "下一项");
    const auto* first = findByTitle(*imported, "步骤一");
    const auto* second = findByTitle(*imported, "步骤二");
    CHECK(root && next && first && second);
    if (!root || !next || !first || !second) return;
    CHECK(root->isRoot() && next->isRoot());
    CHECK_EQ(root->position, 1);
    CHECK_EQ(next->position, 2);
    CHECK_EQ(root->dueAt, (*parsed)[0].dueAt);
    CHECK_EQ(first->position, 0);
    CHECK_EQ(second->position, 1);
    CHECK_EQ(first->parentId, root->id);
    CHECK_EQ(second->parentId, root->id);
    CHECK_EQ(first->priority, 2);
    CHECK_EQ(second->priority, 1);
    for (auto task : {root, next, first, second}) {
        CHECK_EQ(task->listId, inbox);
        CHECK(isValidUuid(task->id));
        CHECK_EQ(task->createdAt, db.clock.ms);
        CHECK_EQ(task->updatedAt, db.clock.ms);
        CHECK(!task->done() && !task->removed() && !task->remindBeforeMin && task->notes.empty());
    }
    db.store.close();
    CHECK(db.store.open(db.dir.string(), db.ids).ok());
    auto reloaded = db.store.loadSnapshot();
    CHECK(reloaded.ok() && reloaded->tasks == imported->tasks);
}

static void test_import_revalidates_input() {
    ImportDb db;
    if (!db.store.isOpen()) return;
    const std::string listId = db.store.cached().pref("activeListId");
    auto parsed = parseMarkdownTasks("- [ ] Root\n  - [ ] Child\n    - 日期: 2026-12-31\n  - [ ] Sibling");
    CHECK(parsed.ok());
    if (!parsed.ok()) return;
    const auto rejects = [&](const auto& tasks, const char* code, std::string_view list, int line = 0) {
        const auto revision = db.services.revision();
        const auto idCount = db.ids.n;
        auto r = db.services.importMarkdownTasks(list, tasks);
        CHECK(!r.ok());
        if (!r.ok()) {
            CHECK_EQ(r.error().kind, ErrKind::Validation);
            CHECK_EQ(r.error().code, code);
            if (line) CHECK(r.error().message.starts_with("第 " + std::to_string(line) + " 行："));
        }
        CHECK_EQ(db.services.revision(), revision);
        CHECK_EQ(db.ids.n, idCount);
        CHECK(db.store.cached().tasks.empty());
        const auto saved = db.store.loadSnapshot();
        CHECK(saved.ok() && saved->tasks.empty());
    };
    rejects(std::vector<MarkdownTask>{}, "markdown.empty", listId);
    rejects(*parsed, "markdown.dueUnresolved", listId, 2);
    (*parsed)[1].dueAt = -1;
    rejects(*parsed, "markdown.dueRange", listId, 2);
    (*parsed)[1].dueAt = 1798732799999;
    auto modified = *parsed;
    modified[1].due = "2026-02-29";
    rejects(modified, "markdown.due", listId, 2);
    modified = *parsed;
    modified[2].dueAt = 1798732799999;
    rejects(modified, "markdown.dueUnexpected", listId, 4);
    modified = *parsed;
    modified[2].parent = 1u;
    rejects(modified, "markdown.parent", listId, 4);
    modified[2].parent = 900u;
    rejects(modified, "markdown.parent", listId, 4);
    modified = *parsed;
    modified[2].priority = 3;
    rejects(modified, "markdown.priority", listId, 4);
    modified = *parsed;
    modified[2].title = " ";
    rejects(modified, "title.empty", listId, 4);
    rejects(*parsed, "list.inactive", "not-a-list");
    CHECK(db.services.createList("其他").ok());
    CHECK(db.services.archiveList(listId, true).ok());
    rejects(*parsed, "list.inactive", listId);
}

static void test_compacts_root_positions_when_batch_wont_fit() {
    ImportDb db;
    if (!db.store.isOpen()) return;
    const std::string listId = db.store.cached().pref("activeListId");
    auto seed = parseMarkdownTasks("- [ ] Keep\n- [ ] Hide\n  - [ ] Child");
    CHECK(seed.ok());
    if (!seed.ok()) return;
    auto seeded = db.services.importMarkdownTasks(listId, *seed);
    CHECK(seeded.ok());
    if (!seeded.ok()) return;
    const auto* hidden = findByTitle(*seeded, "Hide");
    CHECK(hidden);
    if (!hidden) return;
    int impact = 0;
    CHECK(db.services.deleteTask(hidden->id, true, impact).ok());
    std::string e;
    CHECK(db.store.exec("UPDATE tasks SET position=2147483646 WHERE title='Hide'", e));
    auto parsed = parseMarkdownTasks("- [ ] First\n- [ ] Second");
    CHECK(parsed.ok());
    if (!parsed.ok()) return;
    auto r = db.services.importMarkdownTasks(listId, *parsed);
    CHECK(r.ok());
    if (!r.ok()) return;
    const auto* kept = findByTitle(*r, "Keep");
    const auto* removed = r->findTask(hidden->id);
    const auto* first = findByTitle(*r, "First");
    const auto* second = findByTitle(*r, "Second");
    CHECK(kept && kept->position == 0);
    CHECK(removed && removed->removed() && removed->position == 1);
    CHECK(first && first->position == 2);
    CHECK(second && second->position == 3);
}

static void test_import_rolls_back_on_insert_or_commit_failure() {
    struct Fault : FaultInjector {
        bool armed = false;
        int commits = 0;
        bool failBeforeCommit(int) override { ++commits; return armed; }
    } fault;
    ImportDb db(&fault);
    if (!db.store.isOpen()) return;
    const std::string listId = db.store.cached().pref("activeListId");
    std::string e;
    CHECK(db.store.exec("CREATE TEMP TRIGGER reject_import BEFORE INSERT ON tasks "
                        "WHEN new.title='Rejected' BEGIN SELECT RAISE(ABORT,'test'); END", e));
    auto parsed = parseMarkdownTasks("- [ ] Root\n  - [ ] Rejected\n- [ ] Next");
    CHECK(parsed.ok());
    if (!parsed.ok()) return;
    const auto before = db.store.cached();
    const auto revision = db.services.revision();
    const int commits = fault.commits;
    const auto verifyUnchanged = [&] {
        CHECK_EQ(db.services.revision(), revision);
        CHECK_EQ(db.store.cached().tasks, before.tasks);
        CHECK_EQ(db.store.cached().prefs, before.prefs);
        auto saved = db.store.loadSnapshot();
        CHECK(saved.ok() && saved->tasks == before.tasks && saved->prefs == before.prefs);
    };
    auto r = db.services.importMarkdownTasks(listId, *parsed);
    CHECK(!r.ok() && r.error().code == "markdown.insert");
    CHECK(!r.ok() && r.error().message.starts_with("第 2 行："));
    CHECK_EQ(fault.commits, commits);
    verifyUnchanged();

    CHECK(db.store.exec("DROP TRIGGER reject_import", e));
    fault.armed = true;
    r = db.services.importMarkdownTasks(listId, *parsed);
    CHECK(!r.ok() && r.error().code == "fault.commit");
    CHECK_EQ(fault.commits, commits + 1);
    verifyUnchanged();
}

int main() {
    RUN(test_parse_two_levels);
    RUN(test_template_and_fields);
    RUN(test_rejects_invalid_documents);
    RUN(test_import_appends_in_order);
    RUN(test_import_revalidates_input);
    RUN(test_compacts_root_positions_when_batch_wont_fit);
    RUN(test_import_rolls_back_on_insert_or_commit_failure);
    return report("markdown");
}
