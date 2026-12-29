#include "et_services.hpp"
#include "../domain/et_rules.hpp"
#include <algorithm>
#include <charconv>
#include <set>
#include <unordered_set>

namespace et {

static Error err(ErrKind k, const char* code, std::string msg, std::string field = {}) {
    return Error{k, code, std::move(msg), std::move(field)};
}

// 事务内从同一连接重读；未提交数据不写入 Store 缓存。
static Result<DbSnapshot> current(Store& s) { return s.loadSnapshot(); }

static bool inRemovedList(const DbSnapshot& snap, const TaskRow& task) {
    const auto* list = snap.findList(task.listId);
    return list && list->removed();
}

static Error listDeleted() { return err(ErrKind::Validation, "list.deleted", "清单已在回收站"); }

static constexpr auto kTrashRetentionPref = "trash.retentionDays";

int trashRetentionDays(const DbSnapshot& snapshot) {
    const auto raw = snapshot.pref(kTrashRetentionPref, std::to_string(kDefaultTrashRetentionDays));
    int days = 0;
    const auto parsed = std::from_chars(raw.data(), raw.data() + raw.size(), days);
    if (parsed.ec != std::errc{} || parsed.ptr != raw.data() + raw.size() ||
        days < 0 || days > kMaxTrashRetentionDays) return 0;
    return days;
}

template <typename Row, typename Matches>
static Result<int32_t> appendPosition(Store& s, const std::vector<Row>& rows,
                                      Matches matches, const char* updateSql) {
    int32_t mx = -1;
    for (const auto& row : rows)
        if (matches(row)) mx = std::max(mx, row.position);
    if (mx < kPosMax) return mx + 1;   // 允许间隙; 空集合从 0 开始

    // 原先直接 max+1 会溢出；按旧序号压紧整个集合（含隐藏记录）。
    std::vector<const Row*> ordered;
    for (const auto& row : rows)
        if (matches(row)) ordered.push_back(&row);
    if (ordered.size() > static_cast<size_t>(kPosMax))
        return err(ErrKind::Validation, "pos.full", "没有可用的排序序号", "position");
    std::sort(ordered.begin(), ordered.end(), [](const Row* a, const Row* b) {
        return a->position < b->position;
    });
    Stmt st = s.prepare(updateSql);
    int32_t pos = 0;
    for (const Row* row : ordered) {
        if (row->position != pos) {
            std::string e;
            if (!st.bindInt(1, pos) || !st.bindText(2, row->id) || !st.exec(e))
                return err(ErrKind::Io, "pos.compact", "整理排序序号失败: " + e);
            st.reset();
        }
        ++pos;
    }
    return pos;
}

static Result<int32_t> appendTaskPosition(Store& s, const DbSnapshot& snap, std::string_view listId,
                                         const std::optional<std::string>& parentId) {
    return appendPosition(s, snap.tasks, [&](const TaskRow& t) {
        return t.listId == listId && t.parentId == parentId;
    }, "UPDATE tasks SET position=? WHERE id=?");
}

static Result<void> checkForm(const Services::TaskForm& f) {
    if (f.priority < 0 || f.priority > 2)
        return err(ErrKind::Validation, "priority.range", "优先级只能是高/中/低", "priority");
    if (f.dueAt && !isValidTime(*f.dueAt))
        return err(ErrKind::Validation, "due.range", "期限超出允许范围", "dueAt");
    if (!f.dueAt && f.remindBeforeMin)
        return err(ErrKind::Validation, "remind.noDue", "无期限时不能设置提前提醒", "remindBeforeMin");
    if (f.remindBeforeMin && *f.remindBeforeMin != 0 && *f.remindBeforeMin != 10 && *f.remindBeforeMin != 30)
        return err(ErrKind::Validation, "remind.range", "提前量仅支持 0/10/30 分钟", "remindBeforeMin");
    return okResult();
}

// ---------- ListService ----------
Result<DbSnapshot> Services::createList(std::string_view rawName) {
    auto nameR = validateListName(rawName);
    if (!nameR.ok()) return nameR.error();
    std::string name = std::move(nameR.value());
    std::string id = ids_.newId();
    return finish(store_.runWrite([&](Store& s) -> Result<void> {
        auto snap = current(s);
        if (!snap.ok()) return snap.error();
        if (auto r = checkNameUnique(*snap, name, id); !r.ok()) return r;
        auto pos = appendPosition(s, snap->lists, [](const ListRow&) { return true; },
                                  "UPDATE lists SET position=? WHERE id=?");
        if (!pos.ok()) return pos.error();
        std::string e;
        Stmt st = s.prepare("INSERT INTO lists(id,name,position,sort_mode) VALUES(?,?,?,'manual')");
        st.bindText(1, id); st.bindText(2, name); st.bindInt(3, *pos);
        if (!st.exec(e)) return err(ErrKind::Io, "list.insert", "创建清单失败: " + e);
        // 新建即选中 (规格 5: 首次创建立即选中; 交互上后续新建同样切换)
        if (auto r = s.setPref("activeListId", id); !r.ok()) return r;
        return okResult();
    }));
}

Result<DbSnapshot> Services::renameList(std::string_view listId, std::string_view rawName) {
    auto nameR = validateListName(rawName);
    if (!nameR.ok()) return nameR.error();
    std::string name = std::move(nameR.value());
    return finish(store_.runWrite([&](Store& s) -> Result<void> {
        auto snap = current(s);
        if (!snap.ok()) return snap.error();
        const ListRow* l = snap->findList(listId);
        if (!l) return err(ErrKind::NotFound, "list.missing", "清单不存在", "name");
        if (l->removed()) return listDeleted();
        if (auto r = checkNameUnique(*snap, name, l->id); !r.ok()) return r;
        std::string e;
        Stmt st = s.prepare("UPDATE lists SET name=? WHERE id=?");
        st.bindText(1, name); st.bindText(2, std::string(listId));
        if (!st.exec(e)) return err(ErrKind::Io, "list.update", "改名失败: " + e);
        return okResult();
    }));
}

Result<DbSnapshot> Services::selectList(std::string_view listId) {
    return finish(store_.runWrite([&](Store& s) -> Result<void> {
        auto snap = current(s);
        if (!snap.ok()) return snap.error();
        const ListRow* l = snap->findList(listId);
        if (!l || !l->active()) return err(ErrKind::Validation, "list.unselectable", "清单不存在或已归档");
        return s.setPref("activeListId", std::string(listId));
    }));
}

// ---------- TaskService ----------
Result<DbSnapshot> Services::addTask(std::string_view listId, std::optional<std::string> parentId,
                                     const TaskForm& form, std::string& outNewId) {
    auto titleR = validateTaskTitle(form.title);
    if (!titleR.ok()) return titleR.error();
    std::string title = std::move(titleR.value());
    std::string notes;
    {
        auto nR = validateNotes(form.notes);
        if (!nR.ok()) return nR.error();
        notes = std::move(nR.value());
    }
    if (auto r = checkForm(form); !r.ok()) return r.error();
    std::string id = ids_.newId();
    int64_t now = clock_.nowMs();
    outNewId = id;
    return finish(store_.runWrite([&](Store& s) -> Result<void> {
        auto snap = current(s);
        if (!snap.ok()) return snap.error();
        const ListRow* l = snap->findList(listId);
        if (!l || !l->active()) return err(ErrKind::Validation, "list.inactive", "目标清单不存在或已归档");
        std::string parentCheck;
        if (parentId) {
            const TaskRow* p = snap->findTask(*parentId);
            if (!p || p->listId != std::string(listId))
                return err(ErrKind::Validation, "task.parent", "父任务不存在或不属于该清单");
            if (!p->isRoot()) return err(ErrKind::Validation, "task.depth", "任务只支持两层");
            if (p->removed()) return err(ErrKind::Validation, "task.parentDeleted", "父任务在回收站中");
            parentCheck = p->id;
        }
        auto pos = appendTaskPosition(s, *snap, listId, parentId);
        if (!pos.ok()) return pos.error();
        std::string e;
        Stmt st = s.prepare("INSERT INTO tasks(id,list_id,parent_id,title,notes,position,priority,"
                            "due_at,remind_before_min,created_at,updated_at) "
                            "VALUES(?,?,?,?,?,?,?,?,?,?,?)");
        st.bindText(1, id); st.bindText(2, std::string(listId));
        if (parentId) st.bindText(3, parentCheck); else st.bindNull(3);
        st.bindText(4, title); st.bindText(5, notes);
        st.bindInt(6, *pos); st.bindInt(7, form.priority);
        if (form.dueAt) st.bindInt64(8, *form.dueAt); else st.bindNull(8);
        if (form.remindBeforeMin) st.bindInt(9, *form.remindBeforeMin); else st.bindNull(9);
        st.bindInt64(10, now); st.bindInt64(11, now);
        if (!st.exec(e)) return err(ErrKind::Io, "task.insert", "新建任务失败: " + e);
        // 向已完成父项新增步骤则父项重开 (规格 5)
        if (parentId) {
            const TaskRow* p = snap->findTask(parentCheck);
            if (p && p->done()) {
                Stmt up = s.prepare("UPDATE tasks SET completed_at=NULL, updated_at=? WHERE id=?");
                up.bindInt64(1, now); up.bindText(2, parentCheck);
                if (!up.exec(e)) return err(ErrKind::Io, "task.reopen", "重开父任务失败");
            }
        }
        return okResult();
    }));
}

Result<DbSnapshot> Services::editTask(std::string_view taskId, const TaskForm& form) {
    auto titleR = validateTaskTitle(form.title);
    if (!titleR.ok()) return titleR.error();
    std::string title = std::move(titleR.value());
    std::string notes;
    {
        auto nR = validateNotes(form.notes);
        if (!nR.ok()) return nR.error();
        notes = std::move(nR.value());
    }
    if (auto r = checkForm(form); !r.ok()) return r.error();
    int64_t now = clock_.nowMs();
    return finish(store_.runWrite([&](Store& s) -> Result<void> {
        auto snap = current(s);
        if (!snap.ok()) return snap.error();
        const TaskRow* t = snap->findTask(taskId);
        if (!t) return err(ErrKind::NotFound, "task.missing", "任务不存在");
        if (inRemovedList(*snap, *t)) return listDeleted();
        std::string e;
        Stmt st = s.prepare("UPDATE tasks SET title=?, notes=?, priority=?, due_at=?, "
                            "remind_before_min=?, updated_at=? WHERE id=?");
        st.bindText(1, title); st.bindText(2, notes); st.bindInt(3, form.priority);
        if (form.dueAt) st.bindInt64(4, *form.dueAt); else st.bindNull(4);
        if (form.remindBeforeMin) st.bindInt(5, *form.remindBeforeMin); else st.bindNull(5);
        st.bindInt64(6, now); st.bindText(7, std::string(taskId));
        if (!st.exec(e)) return err(ErrKind::Io, "task.update", "保存失败: " + e);
        return okResult();
    }));
}

static bool inTaskGroup(const TaskRow& row, std::string_view rootId) {
    return row.id == rootId || (row.parentId && *row.parentId == rootId);
}

static std::vector<TaskRow> taskGroup(const DbSnapshot& snap, std::string_view rootId) {
    std::vector<TaskRow> group;
    for (const auto& t : snap.tasks)
        if (inTaskGroup(t, rootId)) group.push_back(t);
    std::sort(group.begin(), group.end(), [](const TaskRow& a, const TaskRow& b) { return a.id < b.id; });
    return group;
}

bool CompletionUndo::matches(const DbSnapshot& snap) const {
    auto* root = snap.findTask(rootId);
    auto* list = root ? snap.findList(root->listId) : nullptr;
    if (!root || root->removed() || !root->isRoot() || !list || !list->active()) return false;
    size_t count = 0;
    for (const auto& t : snap.tasks) {
        if (!inTaskGroup(t, rootId)) continue;
        auto it = std::lower_bound(after.begin(), after.end(), t.id,
                                   [](const TaskRow& row, const std::string& id) { return row.id < id; });
        if (it == after.end() || *it != t) return false;
        ++count;
    }
    return count == after.size();
}

Result<DbSnapshot> Services::setCompleted(std::string_view taskId, bool target, bool confirmed,
                                          int& outImpact, CompletionUndo* undo) {
    outImpact = 0;
    if (undo) *undo = {};
    CompletionUndo record;
    int64_t now = clock_.nowMs();
    auto result = store_.runWrite([&](Store& s) -> Result<void> {
        auto snap = current(s);
        if (!snap.ok()) return snap.error();
        const TaskRow* t = snap->findTask(taskId);
        if (!t) return err(ErrKind::NotFound, "task.missing", "任务不存在");
        if (t->removed()) return err(ErrKind::Validation, "task.deleted", "任务在回收站中");
        const auto* list = snap->findList(t->listId);
        if (!list || !list->active()) return err(ErrKind::Validation, "list.inactive", "归档清单不能修改任务");
        // 旧版同态请求仍会写入；重开已待办的父项会误清已完成步骤。
        if (t->done() == target) return okResult();
        // 与写入共用事务内快照；需要确认时依然不写入任何行。
        if (t->isRoot()) {
            int steps = target ? pendingStepsForRoot(*snap, taskId) : doneStepsForRoot(*snap, taskId);
            if (steps > 0 && !confirmed)
                return err(ErrKind::Validation, kNeedConfirm, std::to_string(steps));
            outImpact = steps;
        }
        if (undo) {
            record.rootId = t->isRoot() ? t->id : *t->parentId;
            record.before = taskGroup(*snap, record.rootId);
        }
        std::string e;
        if (!t->isRoot()) {
            // 步骤勾选/重开
            Stmt st = s.prepare("UPDATE tasks SET completed_at=?, updated_at=? WHERE id=?");
            if (target) st.bindInt64(1, now); else st.bindNull(1);
            st.bindInt64(2, now); st.bindText(3, std::string(taskId));
            if (!st.exec(e)) return err(ErrKind::Io, "task.step", "更新步骤失败: " + e);
            // 父项联动: 全完成 -> 写父完成; 任一步重开 -> 清父完成
            const TaskRow* p = snap->findTask(*t->parentId);
            if (!p) return err(ErrKind::Corrupt, "task.orphan", "步骤的父任务不存在");
            int pend = 0, tot = 0;
            for (auto& x : snap->tasks) {
                if (x.parentId && *x.parentId == p->id && !x.removed()) {
                    tot++;
                    bool willDone = x.done() || x.id == std::string(taskId);
                    if (x.id == std::string(taskId)) willDone = target;
                    if (!willDone) pend++;
                }
            }
            Stmt pu = s.prepare("UPDATE tasks SET completed_at=?, updated_at=? WHERE id=?");
            if (target && tot > 0 && pend == 0) pu.bindInt64(1, now); else pu.bindNull(1);
            pu.bindInt64(2, now); pu.bindText(3, p->id);
            if (!pu.exec(e)) return err(ErrKind::Io, "task.parentLink", "更新父任务状态失败");
            return okResult();
        }
        // 根任务
        if (target) {
            // 批量: 未完成步骤设同一完成时刻, 保留既有步骤原始完成时刻
            for (auto& x : snap->tasks) {
                if (x.parentId && *x.parentId == t->id && !x.removed() && !x.done()) {
                    Stmt st = s.prepare("UPDATE tasks SET completed_at=?, updated_at=? WHERE id=?");
                    st.bindInt64(1, now); st.bindInt64(2, now); st.bindText(3, x.id);
                    if (!st.exec(e)) return err(ErrKind::Io, "task.bulk", "批量完成步骤失败");
                }
            }
            Stmt st = s.prepare("UPDATE tasks SET completed_at=?, updated_at=? WHERE id=?");
            st.bindInt64(1, now); st.bindInt64(2, now); st.bindText(3, t->id);
            if (!st.exec(e)) return err(ErrKind::Io, "task.done", "完成任务失败");
        } else {
            for (auto& x : snap->tasks) {
                if (x.parentId && *x.parentId == t->id && !x.removed() && x.done()) {
                    Stmt st = s.prepare("UPDATE tasks SET completed_at=NULL, updated_at=? WHERE id=?");
                    st.bindInt64(1, now); st.bindText(2, x.id);
                    if (!st.exec(e)) return err(ErrKind::Io, "task.bulk", "重开步骤失败");
                }
            }
            Stmt st = s.prepare("UPDATE tasks SET completed_at=NULL, updated_at=? WHERE id=?");
            st.bindInt64(1, now); st.bindText(2, t->id);
            if (!st.exec(e)) return err(ErrKind::Io, "task.reopen", "重开任务失败");
        }
        return okResult();
    });
    if (result.ok() && undo && !record.before.empty()) {
        record.after = taskGroup(*result, record.rootId);
        *undo = std::move(record);
    }
    return finish(std::move(result));
}

Result<DbSnapshot> Services::setPrefNow(std::string_view key, std::string_view value) {
    if (key == kTrashRetentionPref)
        return err(ErrKind::Validation, "trash.retention", "请通过回收站设置保留期限");
    std::string k(key), v(value);
    return finish(store_.runWrite([&](Store& s) -> Result<void> {
        return s.setPref(k, v);
    }));
}


// ---------- M2: 组织任务 ----------

Result<DbSnapshot> Services::setSortMode(std::string_view listId, SortMode mode) {
    return finish(store_.runWrite([&](Store& s) -> Result<void> {
        auto snap = current(s);
        if (!snap.ok()) return snap.error();
        const ListRow* l = snap->findList(listId);
        if (!l) return err(ErrKind::NotFound, "list.missing", "清单不存在");
        if (l->removed()) return listDeleted();
        std::string e;
        Stmt st = s.prepare("UPDATE lists SET sort_mode=? WHERE id=?");
        st.bindText(1, sortModeName(mode)); st.bindText(2, std::string(listId));
        if (!st.exec(e)) return err(ErrKind::Io, "list.sortMode", "切换排序失败");
        return okResult();
    }));
}

// 组删除标记: 取 now, 若与该根既有已删步骤的 deletedAt 冲突则递增 1ms 避让
static int64_t pickDeleteMark(const DbSnapshot& snap, const std::string& rootId, int64_t now) {
    int64_t mark = now;
    for (int bump = 0; bump < 1000; bump++) {
        bool clash = false;
        for (auto& t : snap.tasks) {
            if (t.parentId && *t.parentId == rootId && t.deletedAt && *t.deletedAt == mark) clash = true;
            if (t.id == rootId && t.deletedAt && *t.deletedAt == mark) clash = true;
        }
        if (!clash) return mark;
        mark++;
    }
    return mark;
}

Result<DbSnapshot> Services::deleteTask(std::string_view taskId, bool confirmed, int& outImpact) {
    outImpact = 0;
    int64_t now = clock_.nowMs();
    {
        auto snapR = store_.loadSnapshot();
        if (!snapR.ok()) return snapR.error();
        const TaskRow* t = snapR->findTask(taskId);
        if (!t) return err(ErrKind::NotFound, "task.missing", "任务不存在");
        if (inRemovedList(*snapR, *t)) return listDeleted();
        if (t->removed()) return err(ErrKind::Validation, "task.deleted", "任务已在回收站");
        if (t->isRoot()) {
            int steps = 0;
            for (auto& x : snapR->tasks)
                if (x.parentId && *x.parentId == std::string(taskId) && !x.removed()) steps++;
            outImpact = steps;
            if (steps > 0 && !confirmed)
                return err(ErrKind::Validation, kNeedConfirm, std::to_string(steps));
        }
    }
    return finish(store_.runWrite([&](Store& s) -> Result<void> {
        auto snap = current(s);
        if (!snap.ok()) return snap.error();
        const TaskRow* t = snap->findTask(taskId);
        if (!t) return err(ErrKind::NotFound, "task.missing", "任务不存在");
        if (inRemovedList(*snap, *t)) return listDeleted();
        if (t->removed()) return err(ErrKind::Validation, "task.deleted", "任务已在回收站");
        std::string rid(t->id), rootId = t->isRoot() ? rid : *t->parentId;
        int64_t mark = pickDeleteMark(*snap, rootId, now);
        std::string e;
        if (t->isRoot()) {
            // 根 + 当前未删步骤 同一 deletedAt
            Stmt st = s.prepare("UPDATE tasks SET deleted_at=?, updated_at=? "
                                "WHERE (id=? OR (parent_id=? AND deleted_at IS NULL))");
            st.bindInt64(1, mark); st.bindInt64(2, mark);
            st.bindText(3, rid); st.bindText(4, rid);
            if (!st.exec(e)) return err(ErrKind::Io, "task.delete", "删除失败");
        } else {
            Stmt st = s.prepare("UPDATE tasks SET deleted_at=?, updated_at=? WHERE id=?");
            st.bindInt64(1, mark); st.bindInt64(2, mark); st.bindText(3, rid);
            if (!st.exec(e)) return err(ErrKind::Io, "task.deleteStep", "删除步骤失败");
            // 单删子项: 重算父进度; 删空时保留父原完成状态 (不改父)
            const TaskRow* p = snap->findTask(rootId);
            if (p) {
                int tot = 0, dn = 0;
                for (auto& x : snap->tasks) {
                    if (x.parentId && *x.parentId == rootId && !(x.id == rid) && !x.removed()) {
                        tot++; if (x.done()) dn++;
                    }
                }
                if (tot > 0) {   // 还有有效子项 -> 父完成态须等于全部有效子项完成
                    bool allDone = (dn == tot);
                    if (allDone != p->done()) {
                        Stmt pu = s.prepare("UPDATE tasks SET completed_at=?, updated_at=? WHERE id=?");
                        if (allDone) pu.bindInt64(1, mark); else pu.bindNull(1);
                        pu.bindInt64(2, now); pu.bindText(3, rootId);
                        if (!pu.exec(e)) return err(ErrKind::Io, "task.parentLink", "更新父状态失败");
                    }
                }
            }
        }
        return okResult();
    }));
}

Result<DbSnapshot> Services::restoreTask(std::string_view taskId) {
    int64_t now = clock_.nowMs();
    return finish(store_.runWrite([&](Store& s) -> Result<void> {
        auto snap = current(s);
        if (!snap.ok()) return snap.error();
        const TaskRow* t = snap->findTask(taskId);
        if (!t) return err(ErrKind::NotFound, "task.missing", "任务不存在");
        if (inRemovedList(*snap, *t)) return listDeleted();
        if (!t->removed()) return err(ErrKind::Validation, "task.notDeleted", "任务不在回收站");
        std::string e;
        if (t->isRoot()) {
            // 只还原同批步骤 (deletedAt 相同)
            Stmt st = s.prepare("UPDATE tasks SET deleted_at=NULL, updated_at=? "
                                "WHERE id=? OR (parent_id=? AND deleted_at=?)");
            st.bindInt64(1, now); st.bindText(2, std::string(taskId));
            st.bindText(3, std::string(taskId)); st.bindInt64(4, *t->deletedAt);
            if (!st.exec(e)) return err(ErrKind::Io, "task.restore", "恢复失败");
        } else {
            const TaskRow* p = snap->findTask(*t->parentId);
            if (!p || p->removed())
                return err(ErrKind::Validation, "task.parentDeleted", "父任务仍在回收站，不能单独恢复步骤");
            Stmt st = s.prepare("UPDATE tasks SET deleted_at=NULL, updated_at=? WHERE id=?");
            st.bindInt64(1, now); st.bindText(2, std::string(taskId));
            if (!st.exec(e)) return err(ErrKind::Io, "task.restoreStep", "恢复步骤失败");
            // 原先只在恢复未完成步骤时重开父项；恢复后也可能全组完成。
            bool allDone = t->done() && pendingStepsForRoot(*snap, p->id) == 0;
            if (allDone != p->done()) {
                Stmt pu = s.prepare("UPDATE tasks SET completed_at=?, updated_at=? WHERE id=?");
                if (allDone) pu.bindInt64(1, now); else pu.bindNull(1);
                pu.bindInt64(2, now); pu.bindText(3, p->id);
                if (!pu.exec(e)) return err(ErrKind::Io, "task.parentLink", "更新父状态失败");
            }
        }
        return okResult();
    }));
}

Result<DbSnapshot> Services::purgeTask(std::string_view taskId) {
    return finish(store_.runWrite([&](Store& s) -> Result<void> {
        auto snap = current(s);
        if (!snap.ok()) return snap.error();
        const TaskRow* t = snap->findTask(taskId);
        if (!t) return err(ErrKind::NotFound, "task.missing", "任务不存在");
        // 即使 UI 先前显示在回收站，任务也可能已被前一条命令恢复。
        if (!t->removed()) return err(ErrKind::Validation, "task.notDeleted", "任务不在回收站");
        if (inRemovedList(*snap, *t)) return listDeleted();
        std::string e;
        if (t->isRoot()) {
            Stmt d1 = s.prepare("DELETE FROM tasks WHERE parent_id=?");
            d1.bindText(1, std::string(taskId));
            if (!d1.exec(e)) return err(ErrKind::Io, "task.purgeSteps", "清理步骤失败");
        }
        Stmt d2 = s.prepare("DELETE FROM tasks WHERE id=?");
        d2.bindText(1, std::string(taskId));
        if (!d2.exec(e)) return err(ErrKind::Io, "task.purge", "彻底删除失败");
        return okResult();
    }));
}

Result<DbSnapshot> Services::moveTask(std::string_view taskId, std::string_view targetListId) {
    int64_t now = clock_.nowMs();
    return finish(store_.runWrite([&](Store& s) -> Result<void> {
        auto snap = current(s);
        if (!snap.ok()) return snap.error();
        const TaskRow* t = snap->findTask(taskId);
        if (!t) return err(ErrKind::NotFound, "task.missing", "任务不存在");
        if (inRemovedList(*snap, *t)) return listDeleted();
        if (!t->isRoot()) return err(ErrKind::Validation, "task.stepMove", "子任务不能单独跨清单移动");
        if (t->removed()) return err(ErrKind::Validation, "task.deleted", "回收站中的任务不能移动");
        const ListRow* tl = snap->findList(targetListId);
        if (!tl) return err(ErrKind::NotFound, "list.missing", "目标清单不存在");
        if (!tl->active()) return err(ErrKind::Validation, "list.inactive", "归档清单不能作为移动目标");
        auto pos = appendTaskPosition(s, *snap, targetListId, std::nullopt);
        if (!pos.ok()) return pos.error();
        std::string e;
        Stmt st = s.prepare("UPDATE tasks SET list_id=?, position=?, updated_at=? WHERE id=?");
        st.bindText(1, std::string(targetListId)); st.bindInt(2, *pos); st.bindInt64(3, now);
        st.bindText(4, std::string(taskId));
        if (!st.exec(e)) return err(ErrKind::Io, "task.move", "移动失败");
        // 子项随行: 只改 list_id, 保留各自序号 (规格 7.4)
        Stmt st2 = s.prepare("UPDATE tasks SET list_id=?, updated_at=? WHERE parent_id=?");
        st2.bindText(1, std::string(targetListId)); st2.bindInt64(2, now);
        st2.bindText(3, std::string(taskId));
        if (!st2.exec(e)) return err(ErrKind::Io, "task.moveSteps", "移动步骤失败");
        return okResult();
    }));
}

Result<DbSnapshot> Services::nudgeTask(std::string_view taskId, int dir) {
    int64_t now = clock_.nowMs();
    return finish(store_.runWrite([&](Store& s) -> Result<void> {
        auto snap = current(s);
        if (!snap.ok()) return snap.error();
        const TaskRow* t = snap->findTask(taskId);
        if (!t || !t->isRoot() || t->removed()) return err(ErrKind::NotFound, "task.missing", "任务不存在");
        const ListRow* l = snap->findList(t->listId);
        if (l && l->removed()) return listDeleted();
        if (!l || l->sortMode != SortMode::Manual)
            return err(ErrKind::Validation, "sort.auto", "自动排序模式下不能手动调整顺序");
        // 可见未完成根序列 (与 UI 相同口径)
        std::vector<const TaskRow*> all;
        for (auto& x : snap->tasks) all.push_back(&x);
        auto ordered = orderedPendingRoots(*l, std::span<const TaskRow* const>(all));
        int idx = -1;
        for (int i = 0; i < (int)ordered.size(); i++) if (ordered[i]->id == std::string(taskId)) idx = i;
        if (idx < 0) return err(ErrKind::Validation, "task.notPending", "已完成任务不在排序范围内");
        int j = idx + (dir < 0 ? -1 : 1);
        if (j < 0 || j >= (int)ordered.size()) return okResult();   // 到头: 无操作
        const TaskRow* o = ordered[(size_t)j];
        std::string e;
        Stmt a = s.prepare("UPDATE tasks SET position=?, updated_at=? WHERE id=?");
        a.bindInt64(1, o->position); a.bindInt64(2, now); a.bindText(3, t->id);
        if (!a.exec(e)) return err(ErrKind::Io, "task.nudge", "调整顺序失败");
        Stmt b = s.prepare("UPDATE tasks SET position=?, updated_at=? WHERE id=?");
        b.bindInt64(1, t->position); b.bindInt64(2, now); b.bindText(3, o->id);
        if (!b.exec(e)) return err(ErrKind::Io, "task.nudge2", "调整顺序失败");
        return okResult();
    }));
}

static Result<void> switchActiveListAfterRemoval(Store& s, const DbSnapshot& before,
                                                 std::string_view removedId) {
    if (before.pref("activeListId") != removedId) return okResult();
    // 旧版以 INT32_MAX 为哨兵并忽略 setPref 的结果；该序号合法，偏好写入必须原子提交。
    const ListRow* first = nullptr;
    for (const auto& l : before.lists)
        if (l.active() && l.id != removedId && (!first || l.position < first->position)) first = &l;
    if (!first) return err(ErrKind::Validation, "list.lastActive", "至少保留一个活动清单");
    return s.setPref("activeListId", first->id);
}

Result<DbSnapshot> Services::archiveList(std::string_view listId, bool archive) {
    int64_t now = clock_.nowMs();
    return finish(store_.runWrite([&](Store& s) -> Result<void> {
        auto snap = current(s);
        if (!snap.ok()) return snap.error();
        const ListRow* l = snap->findList(listId);
        if (!l) return err(ErrKind::NotFound, "list.missing", "清单不存在");
        if (l->removed()) return listDeleted();
        int activeCnt = 0;
        for (auto& x : snap->lists) if (x.active()) activeCnt++;
        if (archive && l->active() && activeCnt <= 1)
            return err(ErrKind::Validation, "list.lastActive", "至少保留一个活动清单");
        std::string e;
        Stmt st = s.prepare("UPDATE lists SET archived_at=? WHERE id=?");
        if (archive) st.bindInt64(1, now); else st.bindNull(1);
        st.bindText(2, std::string(listId));
        if (!st.exec(e)) return err(ErrKind::Io, "list.archive", "归档操作失败");
        // 当前活动清单被归档 -> 切到排序第一的活动清单并持久化
        if (archive) return switchActiveListAfterRemoval(s, *snap, listId);
        return okResult();
    }));
}

Result<DbSnapshot> Services::deleteList(std::string_view listId, bool confirmed, int& outImpact,
                                       std::optional<int> confirmedImpact) {
    outImpact = 0;
    const auto check = [&](const DbSnapshot& snap) -> Result<void> {
        const ListRow* l = snap.findList(listId);
        if (!l) return err(ErrKind::NotFound, "list.missing", "清单不存在");
        if (l->removed()) return listDeleted();
        for (const auto& t : snap.tasks) if (t.listId == listId) ++outImpact;
        if (l->active() && std::none_of(snap.lists.begin(), snap.lists.end(), [&](const ListRow& other) {
                return other.id != listId && other.active();
            }))
            return err(ErrKind::Validation, "list.lastActive", "至少保留一个活动清单");
        return okResult();
    };
    if (!confirmed) {
        // 未确认只读，不开启写事务。
        auto snap = current(store_);
        if (!snap.ok()) return snap.error();
        auto checked = check(*snap);
        if (!checked.ok()) return checked.error();
        return err(ErrKind::Validation, kNeedConfirm, std::to_string(outImpact));
    }
    return finish(store_.runWrite([&](Store& s) -> Result<void> {
        auto snap = current(s);
        if (!snap.ok()) return snap.error();
        auto checked = check(*snap);
        if (!checked.ok()) return checked;
        if (confirmedImpact && *confirmedImpact != outImpact)
            return err(ErrKind::Validation, "list.confirmChanged", "清单内容已变更，请重新确认删除");
        std::string e;
        const std::string id(listId);
        // 旧版直接删除清单和任务行；现在保留内容，只有清理时才永久删除。
        Stmt del = s.prepare("UPDATE lists SET deleted_at=? WHERE id=?");
        if (!del.bindInt64(1, clock_.nowMs()) || !del.bindText(2, id) || !del.exec(e))
            return err(ErrKind::Io, "list.delete", "移入回收站失败");
        return switchActiveListAfterRemoval(s, *snap, listId);
    }));
}

Result<DbSnapshot> Services::restoreList(std::string_view listId) {
    return finish(store_.runWrite([&](Store& s) -> Result<void> {
        auto snap = current(s);
        if (!snap.ok()) return snap.error();
        const auto* list = snap->findList(listId);
        if (!list || !list->removed())
            return err(ErrKind::Validation, "list.notDeleted", "清单不在回收站");
        std::string e;
        auto st = s.prepare("UPDATE lists SET deleted_at=NULL WHERE id=?");
        if (!st.bindText(1, std::string(listId)) || !st.exec(e))
            return err(ErrKind::Io, "list.restore", "恢复清单失败");
        return okResult();
    }));
}

static Result<void> purgeListRows(Store& s, const std::string& listId) {
    std::string e;
    // 父子外键可延迟检查；提醒记录由任务外键级联清理。
    auto tasks = s.prepare("DELETE FROM tasks WHERE list_id=?");
    if (!tasks.bindText(1, listId) || !tasks.exec(e))
        return err(ErrKind::Io, "list.purgeTasks", "清理清单任务失败");
    auto list = s.prepare("DELETE FROM lists WHERE id=? AND deleted_at IS NOT NULL");
    if (!list.bindText(1, listId) || !list.exec(e))
        return err(ErrKind::Io, "list.purge", "永久删除清单失败");
    return okResult();
}

Result<DbSnapshot> Services::purgeList(std::string_view listId) {
    return finish(store_.runWrite([&](Store& s) -> Result<void> {
        auto snap = current(s);
        if (!snap.ok()) return snap.error();
        const auto* list = snap->findList(listId);
        if (!list || !list->removed())
            return err(ErrKind::Validation, "list.notDeleted", "清单不在回收站");
        return purgeListRows(s, list->id);
    }));
}

struct TrashCleanup {
    std::vector<std::string> lists, steps, roots;
    bool empty() const { return lists.empty() && steps.empty() && roots.empty(); }
};

static TrashCleanup planTrashCleanup(const DbSnapshot& snap, int days, int64_t now) {
    TrashCleanup plan;
    const auto age = static_cast<int64_t>(days) * 86400000;
    if (!days || !isValidTime(now) || now < age) return plan;
    const auto cutoff = now - age;
    auto expired = [cutoff](const std::optional<int64_t>& when) {
        return when && isValidTime(*when) && *when <= cutoff;
    };
    std::unordered_set<std::string_view> removedLists, blockedRoots;
    for (const auto& l : snap.lists) {
        if (l.removed()) removedLists.insert(l.id);
        if (expired(l.deletedAt)) plan.lists.push_back(l.id);
    }
    for (const auto& t : snap.tasks) {
        if (t.isRoot() || removedLists.contains(t.listId)) continue;
        if (expired(t.deletedAt)) plan.steps.push_back(t.id);
        else blockedRoots.insert(*t.parentId);
    }
    for (const auto& t : snap.tasks)
        if (t.isRoot() && expired(t.deletedAt) && !removedLists.contains(t.listId) && !blockedRoots.contains(t.id))
            plan.roots.push_back(t.id);
    return plan;
}

static Result<void> applyTrashCleanup(Store& s, const TrashCleanup& plan) {
    if (plan.empty()) return okResult();
    auto backup = s.backupBeforeCleanup();
    if (!backup.ok()) return backup;
    for (const auto& id : plan.lists) {
        auto removed = purgeListRows(s, id);
        if (!removed.ok()) return removed;
    }
    auto task = s.prepare("DELETE FROM tasks WHERE id=? AND deleted_at IS NOT NULL");
    for (const auto* group : {&plan.steps, &plan.roots}) {
        for (const auto& id : *group) {
            std::string e;
            if (!task.bindText(1, id) || !task.exec(e))
                return err(ErrKind::Io, "trash.cleanup", "自动清理任务失败");
            task.reset();
        }
    }
    return okResult();
}

Result<DbSnapshot> Services::setTrashRetentionDays(int days) {
    if (days < 0 || days > kMaxTrashRetentionDays)
        return err(ErrKind::Validation, "trash.retention", "保留天数须为 0 至 36500，其中 0 为永久保留");
    return finish(store_.runWrite([&](Store& s) -> Result<void> {
        auto snap = current(s);
        if (!snap.ok()) return snap.error();
        auto cleaned = applyTrashCleanup(s, planTrashCleanup(*snap, days, clock_.nowMs()));
        if (!cleaned.ok()) return cleaned;
        return s.setPref(kTrashRetentionPref, std::to_string(days));
    }));
}

Result<std::optional<DbSnapshot>> Services::cleanupTrash() {
    auto initial = current(store_);
    if (!initial.ok()) return initial.error();
    const auto now = clock_.nowMs();
    if (planTrashCleanup(*initial, trashRetentionDays(*initial), now).empty()) return std::optional<DbSnapshot>{};
    auto result = finish(store_.runWrite([&](Store& s) -> Result<void> {
        auto snap = current(s);
        if (!snap.ok()) return snap.error();
        auto plan = planTrashCleanup(*snap, trashRetentionDays(*snap), now);
        if (plan.empty()) return err(ErrKind::Validation, "trash.cleanupEmpty", {});
        return applyTrashCleanup(s, plan);
    }));
    if (result.ok()) return std::optional<DbSnapshot>{std::move(*result)};
    if (result.error().code == "trash.cleanupEmpty") return std::optional<DbSnapshot>{};
    return result.error();
}

Result<DbSnapshot> Services::reorderList(std::string_view listId, int dir) {
    return finish(store_.runWrite([&](Store& s) -> Result<void> {
        auto snap = current(s);
        if (!snap.ok()) return snap.error();
        std::vector<const ListRow*> all;
        for (auto& l : snap->lists) if (!l.removed()) all.push_back(&l);
        std::stable_sort(all.begin(), all.end(), [](const ListRow* a, const ListRow* b) {
            return a->position < b->position; });
        int idx = -1;
        for (int i = 0; i < (int)all.size(); i++) if (all[(size_t)i]->id == std::string(listId)) idx = i;
        if (idx < 0) return err(ErrKind::NotFound, "list.missing", "清单不存在");
        int j = idx + (dir < 0 ? -1 : 1);
        if (j < 0 || j >= (int)all.size()) return okResult();
        std::string e;
        Stmt a = s.prepare("UPDATE lists SET position=? WHERE id=?");
        a.bindInt64(1, all[(size_t)j]->position); a.bindText(2, all[(size_t)idx]->id);
        if (!a.exec(e)) return err(ErrKind::Io, "list.reorder", "重排失败");
        Stmt b = s.prepare("UPDATE lists SET position=? WHERE id=?");
        b.bindInt64(1, all[(size_t)idx]->position); b.bindText(2, all[(size_t)j]->id);
        if (!b.exec(e)) return err(ErrKind::Io, "list.reorder2", "重排失败");
        return okResult();
    }));
}

Result<DbSnapshot> Services::undoToggle(const CompletionUndo& undo) {
    if (undo.before.empty()) return err(ErrKind::Validation, "undo.empty", "没有可撤销的操作");
    int64_t now = clock_.nowMs();
    return finish(store_.runWrite([&](Store& s) -> Result<void> {
        auto snap = current(s);
        if (!snap.ok()) return snap.error();
        std::string e;
        // 旧版只检查行存在且未删除；同毫秒的编辑也必须拒绝。
        if (undo.before.size() != undo.after.size() || !undo.matches(*snap))
            return err(ErrKind::Validation, "undo.changed", "任务组已变更，无法撤销");
        for (size_t i = 0; i < undo.before.size(); ++i) {
            if (undo.before[i].id != undo.after[i].id)
                return err(ErrKind::Validation, "undo.changed", "任务组已变更，无法撤销");
        }
        for (size_t i = 0; i < undo.before.size(); ++i) {
            const auto& g = undo.before[i];
            if (g.completedAt == undo.after[i].completedAt) continue;
            Stmt st = s.prepare("UPDATE tasks SET completed_at=?, updated_at=? WHERE id=?");
            if (g.completedAt) st.bindInt64(1, *g.completedAt); else st.bindNull(1);
            st.bindInt64(2, now); st.bindText(3, g.id);
            if (!st.exec(e)) return err(ErrKind::Io, "undo.apply", "撤销写入失败");
        }
        return okResult();
    }));
}

}  // namespace et
