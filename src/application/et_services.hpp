#pragma once
#include "../storage/et_store.hpp"
#include <string>

namespace et {

// 事务用例层。每个方法 = 一次 runWrite, 返回提交后的新快照。
class Services {
public:
    Services(Store& store, IdGenerator& ids, const IClock& clock)
        : store_(store), ids_(ids), clock_(clock) {}

    // ---- ListService (规格 5) ----
    Result<DbSnapshot> createList(std::string_view rawName);
    Result<DbSnapshot> renameList(std::string_view listId, std::string_view rawName);
    Result<DbSnapshot> selectList(std::string_view listId);

    // ---- TaskService ----
    struct TaskForm {
        std::string title;
        std::string notes;
        int priority = 1;
        std::optional<int64_t> dueAt;
        std::optional<int> remindBeforeMin;
    };
    // 追加未完成项; parentId 非空则挂到该根下 (两层上限)。返回新 ID 于 message。
    Result<DbSnapshot> addTask(std::string_view listId, std::optional<std::string> parentId,
                               const TaskForm& form, std::string& outNewId);
    Result<DbSnapshot> editTask(std::string_view taskId, const TaskForm& form);

    // 勾选/取消。target=true 勾选。root 且有未完成步骤时需 confirmed=true, 否则返回影响数于 message。
    Result<DbSnapshot> setCompleted(std::string_view taskId, bool target, bool confirmed,
                                    int& outImpact);

    // 把已完成的根任务重开回原手动位置: M1 中重开只是清完成时间, 位置不变 (规格 8 演示)。
    Result<DbSnapshot> reopenDoneRoot(std::string_view taskId);

    // 偏好写入 (窗口位置等)
    Result<DbSnapshot> setPrefNow(std::string_view key, std::string_view value);

    int64_t revision() const { return revision_; }
    void bumpRevision() { revision_++; }

private:
    Result<DbSnapshot> finish(Result<DbSnapshot> r) {
        if (r.ok()) revision_++;
        return r;
    }
    Store& store_;
    IdGenerator& ids_;
    const IClock& clock_;
    int64_t revision_ = 0;
};

// 稳定错误: 用于 UI 提示 "需要确认" 的哨兵 code
inline constexpr const char* kNeedConfirm = "task.needConfirm";

}  // namespace et
