#pragma once
#include "et_model.hpp"
#include "et_error.hpp"
#include <span>
#include <string>
#include <vector>

namespace et {

// ---------- 校验 (规格 4.1) ----------
// 名称: 去首尾 Unicode 空白 + NFC; 1~30 标量; 无换行/控制字符; 唯一性由调用方比较(NFC 后精确、区分大小写)。
Result<std::string> validateListName(std::string_view raw);
// 标题: 同规则, 1~120 标量。
Result<std::string> validateTaskTitle(std::string_view raw);
// 备注: 0~10000 标量, 可换行, NFC。
Result<std::string> validateNotes(std::string_view raw);
// UUID 形式: 8-4-4-4-12 小写十六进制。
bool isValidUuid(std::string_view s);
bool isValidTime(int64_t ms);

// ---------- 进度与首项规则 (规格 7.1 / 7.3) ----------
struct Progress { int done = 0, total = 0; bool valid() const { return total > 0; } };

// steps: 同清单下该根的未删除直属子项
Progress computeProgress(std::span<const TaskRow* const> steps);

// effectiveDue = min(主项期限, 未完成有效步骤期限), 忽略空值
std::optional<int64_t> effectiveDue(const TaskRow& root, std::span<const TaskRow* const> steps);

// 排序键比较 (升序)。返回 a 是否排在 b 前。
bool rootLess(SortMode mode, const TaskRow& a, std::span<const TaskRow* const> aSteps,
              const TaskRow& b, std::span<const TaskRow* const> bSteps);

// 活动清单的可见待办根项(未删除、未完成), 按 sortMode 排序。
std::vector<const TaskRow*> orderedPendingRoots(const ListRow& list, std::span<const TaskRow* const> all);
// 完成区根项(未删除、已完成), 手动序号升序。
std::vector<const TaskRow*> orderedDoneRoots(const ListRow& list, std::span<const TaskRow* const> all);
// 某根项的未删除直属子项, 按 position 升序。
std::vector<const TaskRow*> childrenOf(std::string_view rootId, std::span<const TaskRow* const> all);

// ---------- 小条模型 (规格 7.3) ----------
struct StripModel {
    enum class State { HasTask, ListEmpty, AllDone };
    State state = State::ListEmpty;
    std::string title;                    // HasTask: 业务排序首项标题
    std::optional<int64_t> dueAt;         // 首项有效期限
    bool dueFromStep = false;             // 期限来自步骤 -> "下一步到期"
    Progress progress;                    // 首项进度
    int otherPendingCount = 0;            // 其他活动清单未完成主项总数
    bool privacy = false;                 // 隐私模式: 只显示数量
};
StripModel buildStrip(const DbSnapshot& snap, std::string_view activeListId, bool privacy);

// ---------- 完成/重开计划 (规格 7.1) ----------
// 勾选父项: 若有未完成步骤需先确认影响数。返回需批量完成的步骤数。
int pendingStepsForRoot(const DbSnapshot& snap, std::string_view rootId);
// 重开父项: 返回需清空完成时间的步骤数。
int doneStepsForRoot(const DbSnapshot& snap, std::string_view rootId);

// 应用"设置根项完成状态"后的域校验: 有有效步骤时父完成态必须等于全部步骤完成。
Result<void> checkCompletionConsistency(const DbSnapshot& snap);

// 活动清单至少一个; 无效活动 ID 回退顺序第一的活动清单。
std::string resolveActiveList(const DbSnapshot& snap, std::string_view preferredId);

}  // namespace et
