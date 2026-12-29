#pragma once
#include "et_markdown.hpp"
#include "../storage/et_store.hpp"
#include <string>

namespace et {

inline constexpr int kDefaultTrashRetentionDays = 30;
inline constexpr int kMaxTrashRetentionDays = 36500;
int trashRetentionDays(const DbSnapshot& snapshot);

struct CompletionUndo {
    std::string rootId;
    std::vector<TaskRow> before, after;  // 按 ID 排序，包含单独放入回收站的步骤

    bool matches(const DbSnapshot& snap) const;
};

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
    // 将解析后的主任务和步骤一次性追加到活动清单；有日期时调用方须先填入 dueAt。
    Result<DbSnapshot> importMarkdownTasks(std::string_view listId, const std::vector<MarkdownTask>& tasks);

    // 勾选/取消。target=true 勾选。root 且有未完成步骤时需 confirmed=true, 否则返回影响数于 message。
    Result<DbSnapshot> setCompleted(std::string_view taskId, bool target, bool confirmed,
                                    int& outImpact, CompletionUndo* undo = nullptr);

    // 把已完成的根任务重开回原手动位置: M1 中重开只是清完成时间, 位置不变 (规格 8 演示)。
    Result<DbSnapshot> reopenDoneRoot(std::string_view taskId);

    // ---- M2: 组织任务 ----
    Result<DbSnapshot> setSortMode(std::string_view listId, SortMode mode);
    // 删除 (回收站): 根项带未完成步骤时需确认, impact=受影响步骤数
    Result<DbSnapshot> deleteTask(std::string_view taskId, bool confirmed, int& outImpact);
    // 恢复: 根项只还原同批 (deletedAt 相同) 步骤; 父仍删除时拒绝单独恢复子项
    Result<DbSnapshot> restoreTask(std::string_view taskId);
    Result<DbSnapshot> purgeTask(std::string_view taskId);   // 彻底删除 (含步骤)
    // 跨清单移动根任务: 全部子项随行, 目标追加 max+1, 非活动目标拒绝
    Result<DbSnapshot> moveTask(std::string_view taskId, std::string_view targetListId);
    // Alt+↑/↓ 同级微调: 手动模式下与相邻可见未完成根互换序号
    Result<DbSnapshot> nudgeTask(std::string_view taskId, int dir);
    // 归档/取消归档; 活动清单数不得变 0; 当前清单消失时切到排序第一活动清单
    Result<DbSnapshot> archiveList(std::string_view listId, bool archive);
    // 确认后将清单整体移入回收站；若提供确认时的行数，事务内重新核对。
    Result<DbSnapshot> deleteList(std::string_view listId, bool confirmed, int& outImpact,
                                  std::optional<int> confirmedImpact = std::nullopt);
    Result<DbSnapshot> restoreList(std::string_view listId);
    Result<DbSnapshot> purgeList(std::string_view listId);
    Result<DbSnapshot> setTrashRetentionDays(int days);  // 0 = 永久保留；保存并清理已到期的数据
    Result<std::optional<DbSnapshot>> cleanupTrash();    // 无到期项不写入、不生成备份
    // 清单重排: 与相邻位置交换
    Result<DbSnapshot> reorderList(std::string_view listId, int dir);
    // undoToggle(group) 旧接口只接收前态，无法识别后续编辑；现需校验完整提交后状态。
    Result<DbSnapshot> undoToggle(const CompletionUndo& undo);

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
