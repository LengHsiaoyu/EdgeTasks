#pragma once
#include <cstdint>
#include <optional>
#include <string>
#include <string_view>
#include <vector>

namespace et {

// 应用数据库标识 (规格 4.2): 'ETG1'
inline constexpr int64_t kAppId = 0x45544731;
inline constexpr int kDbVersion = 2;

inline constexpr int kNameMin = 1, kNameMax = 30;        // 清单名 (Unicode 标量)
inline constexpr int kTitleMin = 1, kTitleMax = 120;     // 任务标题
inline constexpr int kNotesMax = 10000;                  // 备注
inline constexpr int64_t kTimeMax = 253402300799999;     // 9999-12-31 23:59:59.999 UTC
inline constexpr int32_t kPosMax = 2147483647;

enum class SortMode { Manual, Priority, Due };
inline const char* sortModeName(SortMode m) {
    return m == SortMode::Manual ? "manual" : m == SortMode::Priority ? "priority" : "due";
}
inline std::optional<SortMode> parseSortMode(std::string_view s) {
    if (s == "manual") return SortMode::Manual;
    if (s == "priority") return SortMode::Priority;
    if (s == "due") return SortMode::Due;
    return std::nullopt;
}
inline const char* sortModeLabel(SortMode m) {
    return m == SortMode::Manual ? "手动排序" : m == SortMode::Priority ? "按优先级" : "按期限";
}

struct ListRow {
    std::string id;
    std::string name;
    int32_t position = 0;
    SortMode sortMode = SortMode::Manual;
    std::optional<int64_t> archivedAt;
    std::optional<int64_t> deletedAt;
    bool removed() const { return deletedAt.has_value(); }
    bool active() const { return !archivedAt && !removed(); }
};

struct TaskRow {
    std::string id;
    std::string listId;
    std::optional<std::string> parentId;
    std::string title;
    std::string notes;
    int32_t position = 0;
    int priority = 1;   // 2高 1中 0低（旧称普通）
    std::optional<int64_t> dueAt;
    std::optional<int> remindBeforeMin;
    std::optional<int64_t> completedAt;
    std::optional<int64_t> deletedAt;
    int64_t createdAt = 0;
    int64_t updatedAt = 0;
    bool operator==(const TaskRow&) const = default;
    bool isRoot() const { return !parentId.has_value(); }
    bool done() const { return completedAt.has_value(); }
    bool removed() const { return deletedAt.has_value(); }
};

// 已提交数据的一次完整内存快照；UI 只读渲染它。
struct DbSnapshot {
    std::vector<ListRow> lists;
    std::vector<TaskRow> tasks;
    // preferences 原始键值
    std::vector<std::pair<std::string, std::string>> prefs;

    const ListRow* findList(std::string_view id) const {
        for (auto& l : lists) if (l.id == id) return &l;
        return nullptr;
    }
    const TaskRow* findTask(std::string_view id) const {
        for (auto& t : tasks) if (t.id == id) return &t;
        return nullptr;
    }
    std::string pref(std::string_view key, std::string_view dflt = {}) const {
        for (auto& [k, v] : prefs) if (k == key) return std::string(v);
        return std::string(dflt);
    }
};

// 域注入接口 (规格 4.1)
struct IClock { virtual ~IClock() = default; virtual int64_t nowMs() const = 0; };
struct IdGenerator { virtual ~IdGenerator() = default; virtual std::string newId() = 0; };

// 测试用固定时钟 (正式时钟适配器在 platform 层)
struct FixedClock : IClock {
    int64_t ms;
    explicit FixedClock(int64_t m) : ms(m) {}
    int64_t nowMs() const override { return ms; }
};

}  // namespace et
