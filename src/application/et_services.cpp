#include "et_services.hpp"
#include "../domain/et_rules.hpp"
#include <algorithm>
#include <set>

namespace et {

static Error err(ErrKind k, const char* code, std::string msg, std::string field = {}) {
    return Error{k, code, std::move(msg), std::move(field)};
}

// 事务内取当前数据 (简单: 直接走 Store 缓存重读)
static Result<DbSnapshot> current(Store& s) { return s.loadSnapshot(); }

static int32_t nextPosition(const DbSnapshot& snap, const std::string& listId,
                            const std::string* parentId) {
    int32_t mx = -1;
    for (auto& t : snap.tasks) {
        if (t.listId != listId) continue;
        bool same = parentId ? (t.parentId && *t.parentId == *parentId) : !t.parentId;
        if (same && t.position > mx) mx = t.position;
    }
    return mx + 1;   // 允许间隙; 空集合从 0 开始
}

static Result<void> checkForm(const Services::TaskForm& f) {
    if (f.priority < 0 || f.priority > 2)
        return err(ErrKind::Validation, "priority.range", "优先级只能是高/普通/低", "priority");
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
        int32_t pos = 0;
        for (auto& l : snap->lists) pos = std::max(pos, l.position + 1);
        std::string e;
        Stmt st = s.prepare("INSERT INTO lists(id,name,position,sort_mode) VALUES(?,?,?,'manual')");
        st.bindText(1, id); st.bindText(2, name); st.bindInt(3, pos);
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
        int32_t pos = nextPosition(*snap, std::string(listId), parentId ? &parentCheck : nullptr);
        std::string e;
        Stmt st = s.prepare("INSERT INTO tasks(id,list_id,parent_id,title,notes,position,priority,"
                            "due_at,remind_before_min,created_at,updated_at) "
                            "VALUES(?,?,?,?,?,?,?,?,?,?,?)");
        st.bindText(1, id); st.bindText(2, std::string(listId));
        if (parentId) st.bindText(3, parentCheck); else st.bindNull(3);
        st.bindText(4, title); st.bindText(5, notes);
        st.bindInt(6, pos); st.bindInt(7, form.priority);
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

Result<DbSnapshot> Services::setCompleted(std::string_view taskId, bool target, bool confirmed,
                                          int& outImpact) {
    outImpact = 0;
    int64_t now = clock_.nowMs();
    // 先在不写库的情况下计算影响 (规格 5: 需要确认时先返回影响数量, 不写库)
    {
        auto snapR = store_.loadSnapshot();
        if (!snapR.ok()) return snapR.error();
        const DbSnapshot& snap = *snapR;
        const TaskRow* t = snap.findTask(taskId);
        if (!t) return err(ErrKind::NotFound, "task.missing", "任务不存在");
        if (t->removed()) return err(ErrKind::Validation, "task.deleted", "任务在回收站中");
        if (t->isRoot()) {
            if (target && !t->done()) {
                int pend = pendingStepsForRoot(snap, taskId);
                if (pend > 0 && !confirmed)
                    return err(ErrKind::Validation, kNeedConfirm, std::to_string(pend));
                outImpact = pend;
            }
            if (!target && t->done()) {
                int dn = doneStepsForRoot(snap, taskId);
                if (dn > 0 && !confirmed)
                    return err(ErrKind::Validation, kNeedConfirm, std::to_string(dn));
                outImpact = dn;
            }
        }
    }
    return finish(store_.runWrite([&](Store& s) -> Result<void> {
        auto snap = current(s);
        if (!snap.ok()) return snap.error();
        const TaskRow* t = snap->findTask(taskId);
        if (!t) return err(ErrKind::NotFound, "task.missing", "任务不存在");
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
    }));
}

Result<DbSnapshot> Services::setPrefNow(std::string_view key, std::string_view value) {
    std::string k(key), v(value);
    return finish(store_.runWrite([&](Store& s) -> Result<void> {
        return s.setPref(k, v);
    }));
}

}  // namespace et
