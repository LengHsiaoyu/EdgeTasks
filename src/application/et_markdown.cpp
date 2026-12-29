#include "et_markdown.hpp"
#include "et_services.hpp"
#include "../domain/et_rules.hpp"
#include <algorithm>
#include <chrono>

namespace et {
namespace {

Error atLine(Error error, std::size_t line) {
    if (line) error.message = "第 " + std::to_string(line) + " 行：" + error.message;
    return error;
}

Error markdownError(std::size_t line, const char* code, const char* message,
                    const char* field = "") {
    return atLine(Error{ErrKind::Validation, code, message, field}, line);
}

int decimal(std::string_view digits) {
    int value = 0;
    for (char c : digits) {
        if (c < '0' || c > '9') return -1;
        value = 10 * value + c - '0';
    }
    return value;
}

bool validLocalDue(std::string_view due) {
    if ((due.size() != 10 && due.size() != 16) || due[4] != '-' || due[7] != '-') return false;
    const int year = decimal(due.substr(0, 4));
    const int month = decimal(due.substr(5, 2));
    const int day = decimal(due.substr(8, 2));
    if (year <= 0 || month <= 0 || day <= 0) return false;
    const auto date = std::chrono::year{year} / static_cast<unsigned>(month) / static_cast<unsigned>(day);
    if (!date.ok()) return false;
    if (due.size() == 10) return true;
    const int hour = decimal(due.substr(11, 2));
    const int minute = decimal(due.substr(14, 2));
    return due[10] == ' ' && due[13] == ':' && hour >= 0 && hour < 24 && minute >= 0 && minute < 60;
}

constexpr auto kPositionCapacity = static_cast<std::size_t>(kPosMax) + 1;

Result<int64_t> firstRootPosition(Store& store, const DbSnapshot& snap,
                                  std::string_view listId, std::size_t count) {
    std::vector<const TaskRow*> roots;
    int64_t next = 0;
    for (const auto& task : snap.tasks) {
        if (task.listId != listId || !task.isRoot()) continue;
        roots.push_back(&task);
        next = std::max(next, static_cast<int64_t>(task.position) + 1);
    }
    if (count <= kPositionCapacity - static_cast<std::size_t>(next)) return next;
    if (count > kPositionCapacity - roots.size())
        return markdownError(0, "pos.full", "没有可用的排序序号", "position");

    // 压紧同一清单所有主任务（含回收站/完成区），不改变原有相对顺序。
    std::sort(roots.begin(), roots.end(), [](const TaskRow* a, const TaskRow* b) {
        return a->position < b->position;
    });
    Stmt update = store.prepare("UPDATE tasks SET position=? WHERE id=?");
    next = 0;
    for (const auto* root : roots) {
        if (root->position != next) {
            std::string e;
            if (!update.bindInt64(1, next) || !update.bindText(2, root->id) || !update.exec(e))
                return Error{ErrKind::Io, "pos.compact", "整理排序序号失败: " + e, "position"};
            update.reset();
        }
        ++next;
    }
    return next;
}

}  // namespace

std::string_view markdownTemplate() {
    // 旧示例以“准备项目报告”开头；现在使用 AI 提示词中的示例。
    return "- [ ] 任务1\n"
           "  - 日期: 2026-12-31 18:00\n"
           "  - 优先级: 高\n"
           "  - [ ] 子任务1\n"
           "    - 日期: 2026-12-30\n"
           "    - 优先级: 中\n"
           "  - [ ] 子任务2\n"
           "    - 日期: 2026-12-30\n"
           "    - 优先级: 中\n"
           "- [ ] 任务2\n"
           "  - 日期: 2026-12-30\n"
           "  - 优先级: 低\n";
}

std::string markdownPrompt() {
    return std::string("根据xx生成一个任务清单以markdown格式输出。具体格式要求如下：\n"
        "1.主任务顶格，子任务在行首加两个空格；\n"
        "2.子任务归属上方最近的主任务；\n"
        "3.日期和优先级比对应的任务多缩进两格；\n"
        "4.markdown文件内无需添加大标题。\n"
        "模板如下，请严格按要求执行：\n") + std::string(markdownTemplate());
}

Result<std::vector<MarkdownTask>> parseMarkdownTasks(std::string_view text) {
    if (text.starts_with("\xef\xbb\xbf")) text.remove_prefix(3);
    std::vector<MarkdownTask> tasks;
    std::optional<std::size_t> root;
    std::size_t fieldIndent = 0;
    bool hasPriority = false;
    for (std::size_t lineNumber = 1; !text.empty(); ++lineNumber) {
        auto end = text.find('\n');
        auto line = text.substr(0, end);
        text = end == text.npos ? std::string_view{} : text.substr(end + 1);
        if (end != line.npos && line.ends_with('\r')) line.remove_suffix(1);
        if (line.find_first_not_of(" \t") == line.npos) continue;

        const auto indent = line.find_first_not_of(' ');
        line.remove_prefix(indent);
        constexpr std::string_view marker = "- [ ] ";
        constexpr std::string_view duePrefix = "- 日期: ";
        constexpr std::string_view priorityPrefix = "- 优先级: ";
        if (!tasks.empty() && indent == fieldIndent) {
            if (line.starts_with(duePrefix)) {
                if (!tasks.back().due.empty())
                    return markdownError(lineNumber, "markdown.duplicate", "日期不能重复", "due");
                const auto due = line.substr(duePrefix.size());
                if (!validLocalDue(due))
                    return markdownError(lineNumber, "markdown.due", "日期应为有效的 YYYY-MM-DD 或 YYYY-MM-DD HH:MM", "due");
                tasks.back().due = due;
                continue;
            }
            if (line.starts_with(priorityPrefix)) {
                if (hasPriority)
                    return markdownError(lineNumber, "markdown.duplicate", "优先级不能重复", "priority");
                auto value = line.substr(priorityPrefix.size());
                if (value == "高") tasks.back().priority = 2;
                // 旧模板写“普通”；保留为导入别名。
                else if (value == "中" || value == "普通") tasks.back().priority = 1;
                else if (value == "低") tasks.back().priority = 0;
                else return markdownError(lineNumber, "markdown.priority", "优先级应为高、中或低", "priority");
                hasPriority = true;
                continue;
            }
        }
        if ((indent != 0 && indent != 2) || (!line.starts_with(marker) && line != "- [ ]"))
            return markdownError(lineNumber, "markdown.syntax", "应为任务行，主任务不缩进，子任务缩进两个空格");
        if (indent == 2 && !root)
            return markdownError(lineNumber, "markdown.parent", "子任务前缺少主任务", "parent");
        auto title = validateTaskTitle(line.size() < marker.size() ? std::string_view{} : line.substr(marker.size()));
        if (!title.ok()) return atLine(title.error(), lineNumber);
        const auto parent = indent == 2 ? root : std::nullopt;
        if (indent == 0) root = tasks.size();
        tasks.push_back({std::move(*title), parent, {}, 1, lineNumber, std::nullopt});
        fieldIndent = indent + 2;
        hasPriority = false;
    }
    if (tasks.empty()) return markdownError(0, "markdown.empty", "未找到可导入的任务");
    return tasks;
}

Result<DbSnapshot> Services::importMarkdownTasks(std::string_view listId, const std::vector<MarkdownTask>& tasks) {
    if (tasks.empty()) return markdownError(0, "markdown.empty", "未找到可导入的任务");
    std::vector<std::string> titles;
    titles.reserve(tasks.size());
    std::optional<std::size_t> lastRoot;
    std::size_t rootCount = 0, children = 0;
    for (const auto& task : tasks) {
        if (!task.parent) {
            lastRoot = titles.size();
            ++rootCount;
            children = 0;
        } else {
            if (task.parent != lastRoot)
                return markdownError(task.line, "markdown.parent", "子任务必须属于最近的主任务", "parent");
            if (++children > kPositionCapacity)
                return markdownError(task.line, "pos.full", "没有可用的排序序号", "position");
        }
        auto title = validateTaskTitle(task.title);
        if (!title.ok()) return atLine(title.error(), task.line);
        if (task.priority < 0 || task.priority > 2)
            return markdownError(task.line, "markdown.priority", "优先级应为高、中或低", "priority");
        if (!task.due.empty()) {
            if (!validLocalDue(task.due))
                return markdownError(task.line, "markdown.due", "日期应为有效的 YYYY-MM-DD 或 YYYY-MM-DD HH:MM", "due");
            if (!task.dueAt)
                return markdownError(task.line, "markdown.dueUnresolved", "日期尚未转换为 UTC", "due");
            if (!isValidTime(*task.dueAt))
                return markdownError(task.line, "markdown.dueRange", "期限超出允许范围", "due");
        } else if (task.dueAt) {
            return markdownError(task.line, "markdown.dueUnexpected", "未提供日期却指定了 UTC 时间", "due");
        }
        titles.push_back(std::move(*title));
    }
    const std::string target(listId);
    const int64_t now = clock_.nowMs();
    return finish(store_.runWrite([&](Store& s) -> Result<void> {
        auto snap = s.loadSnapshot();
        if (!snap.ok()) return snap.error();
        const auto* list = snap->findList(target);
        if (!list || !list->active()) return markdownError(0, "list.inactive", "目标清单不存在或已归档");

        auto first = firstRootPosition(s, *snap, target, rootCount);
        if (!first.ok()) return first.error();
        int64_t rootPos = *first;

        Stmt insert = s.prepare("INSERT INTO tasks(id,list_id,parent_id,title,position,priority,"
                                "due_at,created_at,updated_at) VALUES(?,?,?,?,?,?,?,?,?)");
        std::string rootId;
        int64_t childPos = 0;
        for (std::size_t i = 0; i < tasks.size(); ++i) {
            const auto& task = tasks[i];
            const std::string id = ids_.newId();
            const int64_t pos = task.parent ? childPos++ : rootPos++;
            std::string e;
            if (!insert.bindText(1, id) || !insert.bindText(2, target) ||
                !(task.parent ? insert.bindText(3, rootId) : insert.bindNull(3)) ||
                !insert.bindText(4, titles[i]) || !insert.bindInt64(5, pos) ||
                !insert.bindInt(6, task.priority) ||
                !(task.dueAt ? insert.bindInt64(7, *task.dueAt) : insert.bindNull(7)) ||
                !insert.bindInt64(8, now) || !insert.bindInt64(9, now) || !insert.exec(e))
                return atLine(Error{ErrKind::Io, "markdown.insert", "导入任务失败: " + e, {}}, task.line);
            insert.reset();
            if (!task.parent) {
                rootId = id;
                childPos = 0;
            }
        }
        return okResult();
    }));
}

}  // namespace et
