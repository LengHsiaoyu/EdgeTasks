#include "et_rules.hpp"
#include "et_unicode.hpp"
#include <algorithm>

namespace et {

// ---------- 校验 ----------
static Result<std::string> validateOneLine(std::string_view raw, int minLen, int maxLen,
                                           const char* what, const char* field) {
    if (hasControlOrLineBreak(raw))
        return Error{ErrKind::Validation, std::string(field) + ".control",
                     std::string(what) + "不能包含换行或控制字符", field};
    std::string trimmed = trimUnicode(raw);
    if (hasControlOrLineBreak(trimmed))
        return Error{ErrKind::Validation, std::string(field) + ".control",
                     std::string(what) + "不能包含换行或控制字符", field};
    std::string norm = nfc(trimmed);
    size_t n = scalarCount(norm);
    if (n == SIZE_MAX)
        return Error{ErrKind::Validation, std::string(field) + ".encoding", "文本编码无效", field};
    if ((int)n < minLen)
        return Error{ErrKind::Validation, std::string(field) + ".empty",
                     std::string(what) + "不能为空", field};
    if ((int)n > maxLen)
        return Error{ErrKind::Validation, std::string(field) + ".toolong",
                     std::string(what) + "不能超过 " + std::to_string(maxLen) + " 个字符", field};
    return norm;
}

Result<std::string> validateListName(std::string_view raw) {
    return validateOneLine(raw, kNameMin, kNameMax, "清单名称", "name");
}
Result<std::string> validateTaskTitle(std::string_view raw) {
    return validateOneLine(raw, kTitleMin, kTitleMax, "任务标题", "title");
}
Result<std::string> validateNotes(std::string_view raw) {
    std::vector<uint32_t> cps;
    if (!utf8Decode(raw, cps))
        return Error{ErrKind::Validation, "notes.encoding", "备注编码无效", "notes"};
    for (uint32_t cp : cps)
        if (cp == 0 || (cp < 0x20 && cp != 0x09 && cp != 0x0A && cp != 0x0D) ||
            (cp >= 0x7F && cp <= 0x9F))
            return Error{ErrKind::Validation, "notes.control", "备注包含控制字符", "notes"};
    std::string norm = nfc(raw);
    if ((int)scalarCount(norm) > kNotesMax)
        return Error{ErrKind::Validation, "notes.toolong", "备注不能超过 10000 个字符", "notes"};
    return norm;
}

bool isValidUuid(std::string_view s) {
    if (s.size() != 36) return false;
    auto hex = [](char c) {
        return (c >= '0' && c <= '9') || (c >= 'a' && c <= 'f');
    };
    for (size_t i = 0; i < 36; i++) {
        if (i == 8 || i == 13 || i == 18 || i == 23) { if (s[i] != '-') return false; }
        else if (!hex(s[i])) return false;
    }
    return true;
}

bool isValidTime(int64_t ms) { return ms >= 0 && ms <= kTimeMax; }

// ---------- 进度与排序 ----------
Progress computeProgress(std::span<const TaskRow* const> steps) {
    Progress p;
    for (auto* t : steps) {
        if (t->removed()) continue;
        p.total++;
        if (t->done()) p.done++;
    }
    return p;
}

std::optional<int64_t> effectiveDue(const TaskRow& root, std::span<const TaskRow* const> steps) {
    std::optional<int64_t> best = root.dueAt;
    for (auto* t : steps) {
        if (t->removed() || t->done() || !t->dueAt) continue;
        if (!best || *t->dueAt < *best) best = t->dueAt;
    }
    return best;
}

bool rootLess(SortMode mode, const TaskRow& a, std::span<const TaskRow* const> aSteps,
              const TaskRow& b, std::span<const TaskRow* const> bSteps) {
    auto due = [](const TaskRow& t, std::span<const TaskRow* const> st) -> int64_t {
        auto e = effectiveDue(t, st);
        return e ? *e : INT64_MAX;  // 无值视为正无穷
    };
    switch (mode) {
    case SortMode::Manual:
        if (a.position != b.position) return a.position < b.position;
        return a.id < b.id;
    case SortMode::Priority: {
        if (a.priority != b.priority) return a.priority > b.priority;  // -priority 升序
        int64_t da = due(a, aSteps), db = due(b, bSteps);
        if (da != db) return da < db;
        if (a.position != b.position) return a.position < b.position;
        return a.id < b.id;
    }
    case SortMode::Due: {
        int64_t da = due(a, aSteps), db = due(b, bSteps);
        if (da != db) return da < db;
        if (a.priority != b.priority) return a.priority > b.priority;
        if (a.position != b.position) return a.position < b.position;
        return a.id < b.id;
    }
    }
    return false;
}

static std::vector<const TaskRow*> rootsIn(const ListRow& list, std::span<const TaskRow* const> all,
                                           bool wantDone) {
    std::vector<const TaskRow*> v;
    for (auto* t : all)
        if (t->listId == list.id && t->isRoot() && !t->removed() && t->done() == wantDone)
            v.push_back(t);
    return v;
}

std::vector<const TaskRow*> orderedPendingRoots(const ListRow& list, std::span<const TaskRow* const> all) {
    auto v = rootsIn(list, all, false);
    // 每个根的子项集合先算一次 (规格: 主项排序只算一次)
    struct Item { const TaskRow* row; std::vector<const TaskRow*> steps; };
    std::vector<Item> items;
    items.reserve(v.size());
    for (auto* r : v) items.push_back({r, childrenOf(r->id, all)});
    std::stable_sort(items.begin(), items.end(), [&](const Item& a, const Item& b) {
        return rootLess(list.sortMode, *a.row, a.steps, *b.row, b.steps);
    });
    std::vector<const TaskRow*> out;
    out.reserve(items.size());
    for (auto& it : items) out.push_back(it.row);
    return out;
}

std::vector<const TaskRow*> orderedDoneRoots(const ListRow& list, std::span<const TaskRow* const> all) {
    auto v = rootsIn(list, all, true);
    std::stable_sort(v.begin(), v.end(), [](const TaskRow* a, const TaskRow* b) {
        if (a->position != b->position) return a->position < b->position;
        return a->id < b->id;
    });
    return v;
}

std::vector<const TaskRow*> childrenOf(std::string_view rootId, std::span<const TaskRow* const> all) {
    std::vector<const TaskRow*> v;
    for (auto* t : all)
        if (t->parentId && *t->parentId == rootId) v.push_back(t);
    std::stable_sort(v.begin(), v.end(), [](const TaskRow* a, const TaskRow* b) {
        if (a->position != b->position) return a->position < b->position;
        return a->id < b->id;
    });
    return v;
}

// ---------- 小条 ----------
StripModel buildStrip(const DbSnapshot& snap, std::string_view activeListId, bool privacy) {
    StripModel m;
    m.privacy = privacy;
    std::vector<const TaskRow*> all;
    all.reserve(snap.tasks.size());
    for (auto& t : snap.tasks) all.push_back(&t);

    const ListRow* active = snap.findList(activeListId);
    if (active && active->active()) {
        auto ordered = orderedPendingRoots(*active, all);
        if (!ordered.empty()) {
            m.state = StripModel::State::HasTask;
            const TaskRow* first = ordered[0];
            m.title = first->title;
            auto steps = childrenOf(first->id, all);
            m.progress = computeProgress(steps);
            m.dueAt = effectiveDue(*first, steps);
            if (first->dueAt && m.dueAt && *m.dueAt < *first->dueAt) m.dueFromStep = true;
            else if (!first->dueAt && m.dueAt) m.dueFromStep = true;
        } else {
            m.state = StripModel::State::ListEmpty;
        }
    } else {
        m.state = StripModel::State::ListEmpty;
    }
    // 其他活动清单的未完成主项总数
    for (auto& l : snap.lists) {
        if (!l.active() || l.id == activeListId) continue;
        for (auto* t : all)
            if (t->listId == l.id && t->isRoot() && !t->removed() && !t->done())
                m.otherPendingCount++;
    }
    return m;
}

// ---------- 完成/重开 ----------
int pendingStepsForRoot(const DbSnapshot& snap, std::string_view rootId) {
    int n = 0;
    for (auto& t : snap.tasks)
        if (t.parentId && *t.parentId == rootId && !t.removed() && !t.done()) n++;
    return n;
}

int doneStepsForRoot(const DbSnapshot& snap, std::string_view rootId) {
    int n = 0;
    for (auto& t : snap.tasks)
        if (t.parentId && *t.parentId == rootId && !t.removed() && t.done()) n++;
    return n;
}

Result<void> checkCompletionConsistency(const DbSnapshot& snap) {
    for (auto& r : snap.tasks) {
        if (!r.isRoot() || r.removed()) continue;
        int total = 0, done = 0;
        for (auto& s : snap.tasks) {
            if (s.parentId && *s.parentId == r.id && !s.removed()) {
                total++;
                if (s.done()) done++;
            }
        }
        if (total > 0 && r.done() != (done == total))
            return Error{ErrKind::Corrupt, "task.parentCompletion",
                         "任务“" + r.title + "”的完成状态与步骤不一致", "completedAt"};
    }
    return okResult();
}

std::string resolveActiveList(const DbSnapshot& snap, std::string_view preferredId) {
    const ListRow* p = snap.findList(preferredId);
    if (p && p->active()) return std::string(preferredId);
    const ListRow* first = nullptr;
    for (auto& l : snap.lists)
        if (l.active() && (!first || l.position < first->position)) first = &l;
    return first ? first->id : std::string();
}

}  // namespace et
